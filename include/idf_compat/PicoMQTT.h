#pragma once

// IDF transport shim for MqttBroker.cpp (PicoMQTT::Server API).
// Single-threaded accept/poll like Arduino PicoMQTT::Server::loop() — no per-client
// FreeRTOS tasks (those leaked sockets/tasks when external clients disconnected).

#include "Arduino.h"
#include "Defines.h"
#include "HostCrashForensics.h"
#include "WiFiClient.h"

#include <errno.h>
#include <fcntl.h>
#include <functional>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vector>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/sockets.h"

namespace PicoMQTT {

enum ConnectReturnCode {
    CRC_ACCEPTED = 0,
    CRC_UNACCEPTABLE_PROTOCOL_VERSION = 1,
    CRC_IDENTIFIER_REJECTED = 2,
    CRC_SERVER_UNAVAILABLE = 3,
    CRC_BAD_USERNAME_OR_PASSWORD = 4,
    CRC_NOT_AUTHORIZED = 5
};

class Server {
public:
    using MessageCallback = std::function<void(char *topic, char *payload)>;

    explicit Server(uint16_t port) : listenPort(port) {
        mux = xSemaphoreCreateMutex();
    }

    virtual ~Server() {
        stopListen();
        if (mux != nullptr) {
            vSemaphoreDelete(mux);
            mux = nullptr;
        }
    }

    void begin() {
        stopListen();
        listenFd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (listenFd < 0) {
            return;
        }
        int yes = 1;
        setsockopt(listenFd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(listenPort);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (::bind(listenFd, (sockaddr *)&addr, sizeof(addr)) != 0 || ::listen(listenFd, 4) != 0) {
            ::close(listenFd);
            listenFd = -1;
            return;
        }
        setNonBlocking(listenFd);
        running = true;
    }

    // Called from hostMqttProductTick / MqttBroker::dispatch — same cadence as Arduino loop().
    void loop() {
        HostForensicsScope forensics(
            HOST_FORENSICS_BROKER_PUMP_START,
            HOST_FORENSICS_BROKER_PUMP_END
        );
        if (!running || listenFd < 0) {
            return;
        }
        acceptNewClients();
        pollClients();
    }

    bool publish(const char *topic, const char *payload, uint8_t /*qos*/, bool retained) {
        (void)retained;
        if (topic == nullptr || topic[0] == '\0') {
            return false;
        }
        const char *data = payload != nullptr ? payload : "";
        const size_t topicLen = strlen(topic);
        const size_t dataLen = strlen(data);
        const size_t remaining = 2 + topicLen + dataLen;
        if (remaining + 5 > kPacketMax) {
            return false;
        }
        uint8_t packet[kPacketMax];
        size_t idx = 0;
        packet[idx++] = 0x30;
        if (remaining < 128) {
            packet[idx++] = (uint8_t)remaining;
        } else {
            packet[idx++] = (uint8_t)(0x80 | (remaining & 0x7f));
            packet[idx++] = (uint8_t)(remaining >> 7);
        }
        packet[idx++] = (uint8_t)((topicLen >> 8) & 0xff);
        packet[idx++] = (uint8_t)(topicLen & 0xff);
        memcpy(packet + idx, topic, topicLen);
        idx += topicLen;
        memcpy(packet + idx, data, dataLen);
        idx += dataLen;

        lock();
        for (size_t i = 0; i < slots.size();) {
            ClientSlot &slot = slots[i];
            if (!slot.authed) {
                i++;
                continue;
            }
            if (!slotMatchesTopic(slot, topic)) {
                i++;
                continue;
            }
            if (!sendAll(slot.fd, packet, idx)) {
                closeSlotLocked(i);
                continue;
            }
            i++;
        }
        unlock();

        if (localHandler) {
            char *topicCopy = strdup(topic);
            char *payloadCopy = strdup(data);
            if (topicCopy != nullptr && payloadCopy != nullptr) {
                localHandler(topicCopy, payloadCopy);
            }
            free(topicCopy);
            free(payloadCopy);
        }
        return true;
    }

    void subscribe(const char * /*filter*/, MessageCallback handler) {
        localHandler = handler;
    }

protected:
    virtual ConnectReturnCode auth(
        const char * /*clientId*/,
        const char * /*username*/,
        const char * /*password*/
    ) {
        return CRC_ACCEPTED;
    }

    // MqttBroker::AuthServer::auth and connectedClientCount read this.
    // Only MQTT-authed sockets are counted (matches inbound Status).
    std::vector<int> clients;

private:
    // Product MQTT packet cap is 386 bytes → ~4 KiB/connection with lwIP TCP PCB.
    static constexpr size_t kPacketMax = 386;
    static constexpr size_t kRxMax = 386;
    static constexpr uint32_t kConnectTimeoutMs = 10000;
    static constexpr uint32_t kKeepAliveToleranceMs = 10000;
    static constexpr uint32_t kDefaultIdleMs = 90000;

    struct ClientSlot {
        int fd = -1;
        bool authed = false;
        uint32_t lastActivityMs = 0;
        uint32_t createdMs = 0;
        uint32_t keepAliveMs = 0;
        uint8_t *rx = nullptr;
        size_t rxLen = 0;
        std::vector<char *> subscriptions;
    };

    // Parallel slot storage; `clients` (fd list) stays in sync for AuthServer::auth.
    std::vector<ClientSlot> slots;

    struct PendingLocal {
        char *topic = nullptr;
        char *payload = nullptr;
    };
    std::vector<PendingLocal> pendingLocals;

    void flushPendingLocals() {
        for (PendingLocal &item : pendingLocals) {
            if (localHandler && item.topic != nullptr) {
                localHandler(item.topic, item.payload != nullptr ? item.payload : (char *)"");
            }
            free(item.topic);
            free(item.payload);
        }
        pendingLocals.clear();
    }

    void lock() {
        if (mux != nullptr) {
            xSemaphoreTake(mux, portMAX_DELAY);
        }
    }

    void unlock() {
        if (mux != nullptr) {
            xSemaphoreGive(mux);
        }
    }

    void rebuildFdListLocked() {
        clients.clear();
        clients.reserve(slots.size());
        for (const ClientSlot &slot : slots) {
            if (slot.authed && slot.fd >= 0) {
                clients.push_back(slot.fd);
            }
        }
    }

    static bool setNonBlocking(int fd) {
        const int flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0) {
            return false;
        }
        return fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
    }

    static bool sendAll(int fd, const uint8_t *data, size_t length) {
        size_t sent = 0;
        const uint32_t startMs = millis();
        while (sent < length) {
            const int n = ::send(fd, data + sent, length - sent, 0);
            if (n > 0) {
                sent += (size_t)n;
                continue;
            }
            if (n == 0) {
                return false;
            }
            if (errno != EAGAIN && errno != EWOULDBLOCK) {
                return false;
            }
            if ((millis() - startMs) >= 200) {
                return false;
            }
            fd_set writeSet;
            FD_ZERO(&writeSet);
            FD_SET(fd, &writeSet);
            timeval timeout = {};
            timeout.tv_usec = 50000;
            if (::select(fd + 1, nullptr, &writeSet, nullptr, &timeout) <= 0) {
                return false;
            }
        }
        return true;
    }

    void stopListen() {
        running = false;
        if (listenFd >= 0) {
            ::close(listenFd);
            listenFd = -1;
        }
        lock();
        for (ClientSlot &slot : slots) {
            freeSlotBuffers(slot);
            if (slot.fd >= 0) {
                ::shutdown(slot.fd, SHUT_RDWR);
                ::close(slot.fd);
                slot.fd = -1;
            }
        }
        slots.clear();
        clients.clear();
        unlock();
    }

    static void freeSlotBuffers(ClientSlot &slot) {
        free(slot.rx);
        slot.rx = nullptr;
        slot.rxLen = 0;
        for (char *subscription : slot.subscriptions) {
            free(subscription);
        }
        slot.subscriptions.clear();
    }

    void closeSlotLocked(size_t index) {
        if (index >= slots.size()) {
            return;
        }
        ClientSlot &slot = slots[index];
        freeSlotBuffers(slot);
        if (slot.fd >= 0) {
            ::shutdown(slot.fd, SHUT_RDWR);
            ::close(slot.fd);
            slot.fd = -1;
        }
        slots.erase(slots.begin() + (std::ptrdiff_t)index);
        rebuildFdListLocked();
    }

    void acceptNewClients() {
        while (true) {
            sockaddr_in client = {};
            socklen_t len = sizeof(client);
            const int fd = ::accept(listenFd, (sockaddr *)&client, &len);
            if (fd < 0) {
                break;
            }
            if (!setNonBlocking(fd)) {
                ::close(fd);
                continue;
            }
            lock();
            if (slots.size() >= (size_t)MQTT_BROKER_CLIENT_MAX) {
                unlock();
                ::close(fd);
                continue;
            }
            ClientSlot slot;
            slot.fd = fd;
            slot.authed = false;
            slot.createdMs = millis();
            slot.lastActivityMs = slot.createdMs;
            slot.rx = (uint8_t *)malloc(kRxMax);
            if (slot.rx == nullptr) {
                unlock();
                ::close(fd);
                continue;
            }
            slots.push_back(slot);
            unlock();
        }
    }

    bool socketReadable(int fd) const {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(fd, &readSet);
        timeval timeout = {};
        return ::select(fd + 1, &readSet, nullptr, nullptr, &timeout) > 0 && FD_ISSET(fd, &readSet);
    }

    // Returns false if the client must be dropped.
    bool fillRx(ClientSlot &slot) {
        while (slot.rxLen < kRxMax) {
            const int n = ::recv(slot.fd, slot.rx + slot.rxLen, kRxMax - slot.rxLen, 0);
            if (n > 0) {
                slot.rxLen += (size_t)n;
                slot.lastActivityMs = millis();
                continue;
            }
            if (n == 0) {
                return false;
            }
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return true;
            }
            return false;
        }
        return true;
    }

    static bool decodeRemainingLength(
        const uint8_t *data,
        size_t dataLen,
        size_t *consumed,
        uint32_t *remaining
    ) {
        *consumed = 0;
        *remaining = 0;
        uint32_t multiplier = 1;
        for (int i = 0; i < 4; i++) {
            if (*consumed >= dataLen) {
                return false;
            }
            const uint8_t encoded = data[(*consumed)++];
            *remaining += (uint32_t)(encoded & 0x7f) * multiplier;
            multiplier *= 128;
            if ((encoded & 0x80) == 0) {
                return true;
            }
        }
        return false;
    }

    static bool topicMatchesFilter(const char *filter, const char *topic) {
        if (filter == nullptr || topic == nullptr) {
            return false;
        }
        size_t filterIndex = 0;
        size_t topicIndex = 0;
        while (true) {
            const char filterChar = filter[filterIndex];
            const char topicChar = topic[topicIndex];
            if (filterChar == '\0') {
                return topicChar == '\0';
            }
            if (filterChar == '#') {
                return filter[filterIndex + 1] == '\0';
            }
            if (filterChar == '+') {
                while (topic[topicIndex] != '\0' && topic[topicIndex] != '/') {
                    topicIndex++;
                }
                filterIndex++;
                continue;
            }
            if (topicChar == '\0' || filterChar != topicChar) {
                return false;
            }
            filterIndex++;
            topicIndex++;
        }
    }

    static bool slotMatchesTopic(const ClientSlot &slot, const char *topic) {
        for (char *subscription : slot.subscriptions) {
            if (subscription != nullptr && topicMatchesFilter(subscription, topic)) {
                return true;
            }
        }
        return false;
    }

    // Returns: 1 = processed one packet, 0 = need more data, -1 = drop client.
    int processOnePacket(ClientSlot &slot) {
        if (slot.rxLen < 2) {
            return 0;
        }
        size_t lengthBytes = 0;
        uint32_t remaining = 0;
        if (!decodeRemainingLength(slot.rx + 1, slot.rxLen - 1, &lengthBytes, &remaining)) {
            if (slot.rxLen >= 5) {
                return -1;
            }
            return 0;
        }
        const size_t packetLen = 1 + lengthBytes + remaining;
        if (packetLen > kRxMax) {
            return -1;
        }
        if (slot.rxLen < packetLen) {
            return 0;
        }

        const uint8_t *packet = slot.rx;
        const uint8_t type = (uint8_t)((packet[0] >> 4) & 0x0f);
        bool drop = false;

        if (!slot.authed) {
            if (type != 1) {
                drop = true;
            } else if (!handleConnect(slot, packet, packetLen)) {
                drop = true;
            }
        } else if (type == 12) {
            const uint8_t pingresp[2] = {0xD0, 0x00};
            if (!sendAll(slot.fd, pingresp, sizeof(pingresp))) {
                drop = true;
            }
        } else if (type == 14) {
            drop = true;
        } else if (type == 3) {
            deliverPublish(packet, packetLen, slot.fd);
        } else if (type == 8) {
            if (!handleSubscribe(slot, packet, packetLen)) {
                drop = true;
            }
        }

        memmove(slot.rx, slot.rx + packetLen, slot.rxLen - packetLen);
        slot.rxLen -= packetLen;
        return drop ? -1 : 1;
    }

    bool handleSubscribe(ClientSlot &slot, const uint8_t *packet, size_t packetLen) {
        if (packet == nullptr || packetLen < 7) {
            return false;
        }
        size_t idx = 1;
        while (idx < packetLen && (packet[idx] & 0x80) != 0) {
            idx++;
        }
        if (idx >= packetLen) {
            return false;
        }
        idx++;
        if (idx + 2 > packetLen) {
            return false;
        }
        const uint8_t packetIdMsb = packet[idx++];
        const uint8_t packetIdLsb = packet[idx++];
        size_t filterCount = 0;
        while (idx + 3 <= packetLen) {
            const uint16_t filterLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
            idx += 2;
            if (filterLen == 0 || idx + filterLen + 1 > packetLen) {
                return false;
            }
            char *filter = (char *)malloc((size_t)filterLen + 1);
            if (filter == nullptr) {
                return false;
            }
            memcpy(filter, packet + idx, filterLen);
            filter[filterLen] = '\0';
            idx += filterLen;
            idx++;  // requested qos
            bool exists = false;
            for (char *subscription : slot.subscriptions) {
                if (subscription != nullptr && strcmp(subscription, filter) == 0) {
                    exists = true;
                    break;
                }
            }
            if (!exists) {
                slot.subscriptions.push_back(filter);
            } else {
                free(filter);
            }
            filterCount++;
        }
        if (filterCount == 0 || filterCount > MQTT_BROKER_CLIENT_MAX) {
            return false;
        }
        uint8_t suback[4 + MQTT_BROKER_CLIENT_MAX];
        suback[0] = 0x90;
        suback[1] = (uint8_t)(2 + filterCount);
        suback[2] = packetIdMsb;
        suback[3] = packetIdLsb;
        for (size_t i = 0; i < filterCount; i++) {
            suback[4 + i] = 0x00;
        }
        return sendAll(slot.fd, suback, 4 + filterCount);
    }

    bool handleConnect(ClientSlot &slot, const uint8_t *packet, size_t packetLen) {
        char clientId[64] = {};
        char username[65] = {};
        char password[65] = {};
        uint16_t keepAliveSec = 0;
        parseConnectCredentials(packet, packetLen, clientId, username, password, &keepAliveSec);

        const ConnectReturnCode rc = auth(
            clientId[0] != '\0' ? clientId : nullptr,
            username[0] != '\0' ? username : nullptr,
            password[0] != '\0' ? password : nullptr
        );
        uint8_t connack[4] = {0x20, 0x02, 0x00, (uint8_t)rc};
        if (!sendAll(slot.fd, connack, sizeof(connack))) {
            return false;
        }
        if (rc != CRC_ACCEPTED) {
            return false;
        }
        slot.authed = true;
        slot.keepAliveMs = keepAliveSec > 0
            ? (uint32_t)keepAliveSec * 1000UL + kKeepAliveToleranceMs
            : kDefaultIdleMs;
        rebuildFdListLocked();
        return true;
    }

    void pollClients() {
        const uint32_t now = millis();
        lock();
        for (size_t i = 0; i < slots.size();) {
            ClientSlot &slot = slots[i];
            bool drop = false;

            if (!slot.authed && (now - slot.createdMs) >= kConnectTimeoutMs) {
                drop = true;
            } else if (slot.authed && slot.keepAliveMs > 0
                       && (now - slot.lastActivityMs) >= slot.keepAliveMs) {
                drop = true;
            } else if (socketReadable(slot.fd) || slot.rxLen > 0) {
                if (!fillRx(slot)) {
                    drop = true;
                } else {
                    while (!drop) {
                        const int step = processOnePacket(slot);
                        if (step == 0) {
                            break;
                        }
                        if (step < 0) {
                            drop = true;
                        }
                    }
                }
            }

            if (drop) {
                closeSlotLocked(i);
                continue;
            }
            i++;
        }
        unlock();
        flushPendingLocals();
    }

    void deliverPublish(const uint8_t *packet, size_t packetLen, int exceptFd) {
        if (packet == nullptr || packetLen < 4) {
            return;
        }
        size_t idx = 1;
        while (idx < packetLen && (packet[idx] & 0x80) != 0) {
            idx++;
        }
        if (idx >= packetLen) {
            return;
        }
        idx++;
        if (idx + 2 > packetLen) {
            return;
        }
        const uint16_t topicLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
        idx += 2;
        if (idx + topicLen > packetLen) {
            return;
        }
        char *topic = (char *)malloc(topicLen + 1);
        if (topic == nullptr) {
            return;
        }
        memcpy(topic, packet + idx, topicLen);
        topic[topicLen] = '\0';
        idx += topicLen;
        const size_t payloadLen = packetLen > idx ? packetLen - idx : 0;
        char *payload = (char *)malloc(payloadLen + 1);
        if (payload == nullptr) {
            free(topic);
            return;
        }
        if (payloadLen > 0) {
            memcpy(payload, packet + idx, payloadLen);
        }
        payload[payloadLen] = '\0';

        // Caller (pollClients) already holds mux. Fan-out only; defer localHandler
        // so it can publishFromHost without recursive mutex take.
        for (size_t i = 0; i < slots.size();) {
            ClientSlot &other = slots[i];
            if (!other.authed || other.fd == exceptFd || other.fd < 0) {
                i++;
                continue;
            }
            if (!slotMatchesTopic(other, topic)) {
                i++;
                continue;
            }
            if (!sendAll(other.fd, packet, packetLen)) {
                closeSlotLocked(i);
                continue;
            }
            i++;
        }

        PendingLocal pending;
        pending.topic = topic;
        pending.payload = payload;
        pendingLocals.push_back(pending);
    }

    static void parseConnectCredentials(
        const uint8_t *packet,
        size_t packetLen,
        char *clientIdOut,
        char *userOut,
        char *passOut,
        uint16_t *keepAliveSecOut
    ) {
        clientIdOut[0] = '\0';
        userOut[0] = '\0';
        passOut[0] = '\0';
        if (keepAliveSecOut != nullptr) {
            *keepAliveSecOut = 0;
        }
        if (packet == nullptr || packetLen < 12) {
            return;
        }
        size_t idx = 1;
        while (idx < packetLen && (packet[idx] & 0x80) != 0) {
            idx++;
        }
        if (idx >= packetLen) {
            return;
        }
        idx++;
        if (idx + 2 > packetLen) {
            return;
        }
        const uint16_t protoLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
        idx += 2 + protoLen + 1;  // proto + level
        if (idx + 1 + 2 > packetLen) {
            return;
        }
        const uint8_t connectFlags = packet[idx++];
        const uint16_t keepAliveSec = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
        idx += 2;
        if (keepAliveSecOut != nullptr) {
            *keepAliveSecOut = keepAliveSec;
        }
        if (idx + 2 > packetLen) {
            return;
        }
        const uint16_t idLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
        idx += 2;
        if (idx + idLen > packetLen) {
            return;
        }
        size_t copy = idLen < 63 ? idLen : 63;
        memcpy(clientIdOut, packet + idx, copy);
        clientIdOut[copy] = '\0';
        idx += idLen;
        if ((connectFlags & 0x04) != 0) {
            if (idx + 2 > packetLen) {
                return;
            }
            const uint16_t willTopicLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
            idx += 2 + willTopicLen;
            if (idx + 2 > packetLen) {
                return;
            }
            const uint16_t willMsgLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
            idx += 2 + willMsgLen;
        }
        if ((connectFlags & 0x80) != 0) {
            if (idx + 2 > packetLen) {
                return;
            }
            const uint16_t uLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
            idx += 2;
            if (idx + uLen > packetLen) {
                return;
            }
            copy = uLen < 64 ? uLen : 64;
            memcpy(userOut, packet + idx, copy);
            userOut[copy] = '\0';
            idx += uLen;
        }
        if ((connectFlags & 0x40) != 0) {
            if (idx + 2 > packetLen) {
                return;
            }
            const uint16_t pLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
            idx += 2;
            if (idx + pLen > packetLen) {
                return;
            }
            copy = pLen < 64 ? pLen : 64;
            memcpy(passOut, packet + idx, copy);
            passOut[copy] = '\0';
        }
        (void)packetLen;
    }

    uint16_t listenPort = 1883;
    int listenFd = -1;
    bool running = false;
    SemaphoreHandle_t mux = nullptr;
    MessageCallback localHandler;
};

}  // namespace PicoMQTT
