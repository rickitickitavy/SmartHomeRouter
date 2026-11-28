#pragma once

// IDF transport shim for the existing MqttBroker.cpp algorithm (PicoMQTT::Server API).
// Preserves AuthServer::auth / subscribe("#") / publishFromHost call patterns.

#include "Arduino.h"
#include "WiFiClient.h"

#include <fcntl.h>
#include <functional>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <vector>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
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
        int flags = fcntl(listenFd, F_GETFL, 0);
        if (flags >= 0) {
            fcntl(listenFd, F_SETFL, flags | O_NONBLOCK);
        }
        running = true;
        xTaskCreate(&Server::acceptTaskThunk, "picoMqtt", 4096, this, 4, &acceptTask);
    }

    void loop() {
        // Accept/serve run on acceptTask; host local handler invoked from client tasks.
    }

    bool publish(const char *topic, const char *payload, uint8_t /*qos*/, bool retained) {
        (void)retained;
        if (topic == nullptr || topic[0] == '\0') {
            return false;
        }
        const char *data = payload != nullptr ? payload : "";
        // Build MQTT PUBLISH packet and fan out.
        const size_t topicLen = strlen(topic);
        const size_t dataLen = strlen(data);
        const size_t remaining = 2 + topicLen + dataLen;
        if (remaining + 5 > 2048) {
            return false;
        }
        uint8_t packet[2048];
        size_t idx = 0;
        packet[idx++] = 0x30;  // PUBLISH qos0
        // remaining length (simple <128 or two-byte)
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

        if (mux != nullptr) {
            xSemaphoreTake(mux, portMAX_DELAY);
        }
        for (int fd : clients) {
            if (fd >= 0) {
                send(fd, packet, idx, 0);
            }
        }
        if (mux != nullptr) {
            xSemaphoreGive(mux);
        }
        // Deliver to local host subscriptions (MqttBroker bindHostSubscriptions "#").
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

    // MqttBroker::AuthServer::auth reads clients.size().
    std::vector<int> clients;

private:
    static void acceptTaskThunk(void *arg) {
        static_cast<Server *>(arg)->acceptLoop();
        vTaskDelete(nullptr);
    }

    void stopListen() {
        running = false;
        if (listenFd >= 0) {
            ::close(listenFd);
            listenFd = -1;
        }
        if (mux != nullptr) {
            xSemaphoreTake(mux, portMAX_DELAY);
        }
        for (int fd : clients) {
            if (fd >= 0) {
                ::close(fd);
            }
        }
        clients.clear();
        if (mux != nullptr) {
            xSemaphoreGive(mux);
        }
        acceptTask = nullptr;
    }

    void acceptLoop() {
        while (running && listenFd >= 0) {
            sockaddr_in client = {};
            socklen_t len = sizeof(client);
            const int fd = ::accept(listenFd, (sockaddr *)&client, &len);
            if (fd < 0) {
                vTaskDelay(pdMS_TO_TICKS(20));
                continue;
            }
            xTaskCreate(&Server::clientTaskThunk, "picoCli", 4096, new ClientArgs{this, fd}, 3, nullptr);
        }
    }

    struct ClientArgs {
        Server *server;
        int fd;
    };

    static void clientTaskThunk(void *arg) {
        ClientArgs *args = static_cast<ClientArgs *>(arg);
        if (args != nullptr && args->server != nullptr) {
            args->server->serveClient(args->fd);
        }
        delete args;
        vTaskDelete(nullptr);
    }

    static bool readExact(int fd, uint8_t *data, size_t length, uint32_t timeoutMs) {
        size_t got = 0;
        const uint32_t start = millis();
        while (got < length) {
            const int n = recv(fd, data + got, length - got, 0);
            if (n > 0) {
                got += (size_t)n;
                continue;
            }
            if (n == 0) {
                return false;
            }
            if ((millis() - start) >= timeoutMs) {
                return false;
            }
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        return true;
    }

    static bool readPacket(int fd, uint8_t *out, size_t outMax, size_t *outLen) {
        uint8_t header = 0;
        if (!readExact(fd, &header, 1, 60000)) {
            return false;
        }
        uint32_t remaining = 0;
        uint32_t multiplier = 1;
        for (int i = 0; i < 4; i++) {
            uint8_t encoded = 0;
            if (!readExact(fd, &encoded, 1, 60000)) {
                return false;
            }
            remaining += (uint32_t)(encoded & 0x7f) * multiplier;
            multiplier *= 128;
            if ((encoded & 0x80) == 0) {
                break;
            }
        }
        if (remaining + 1 > outMax) {
            return false;
        }
        out[0] = header;
        if (remaining > 0 && !readExact(fd, out + 1, remaining, 60000)) {
            return false;
        }
        *outLen = remaining + 1;
        return true;
    }

    void serveClient(int fd) {
        timeval receiveTimeout = {};
        receiveTimeout.tv_sec = 90;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &receiveTimeout, sizeof(receiveTimeout));

        uint8_t *packet = (uint8_t *)malloc(2048);
        if (packet == nullptr) {
            ::close(fd);
            return;
        }
        size_t packetLen = 0;
        if (!readPacket(fd, packet, 2048, &packetLen) || ((packet[0] >> 4) & 0x0f) != 1) {
            free(packet);
            ::close(fd);
            return;
        }

        // Parse CONNECT username/password (minimal MQTT 3.1.1).
        char clientId[64] = {};
        char username[65] = {};
        char password[65] = {};
        parseConnectCredentials(packet, packetLen, clientId, username, password);

        const ConnectReturnCode rc = auth(
            clientId[0] != '\0' ? clientId : nullptr,
            username[0] != '\0' ? username : nullptr,
            password[0] != '\0' ? password : nullptr
        );
        uint8_t connack[4] = {0x20, 0x02, 0x00, (uint8_t)rc};
        send(fd, connack, sizeof(connack), 0);
        if (rc != CRC_ACCEPTED) {
            free(packet);
            ::close(fd);
            return;
        }

        if (mux != nullptr) {
            xSemaphoreTake(mux, portMAX_DELAY);
        }
        clients.push_back(fd);
        if (mux != nullptr) {
            xSemaphoreGive(mux);
        }

        while (running) {
            if (!readPacket(fd, packet, 2048, &packetLen)) {
                break;
            }
            const uint8_t type = (uint8_t)((packet[0] >> 4) & 0x0f);
            if (type == 12) {
                const uint8_t pingresp[2] = {0xD0, 0x00};
                send(fd, pingresp, sizeof(pingresp), 0);
            } else if (type == 14) {
                break;
            } else if (type == 3) {
                // Fan-out PUBLISH to other clients + local handler.
                deliverPublish(packet, packetLen, fd);
            } else if (type == 8 && packetLen >= 5) {
                const uint8_t suback[5] = {0x90, 0x03, packet[1], packet[2], 0x00};
                send(fd, suback, sizeof(suback), 0);
            }
        }

        if (mux != nullptr) {
            xSemaphoreTake(mux, portMAX_DELAY);
        }
        {
            std::vector<int> kept;
            kept.reserve(clients.size());
            for (int clientFd : clients) {
                if (clientFd != fd) {
                    kept.push_back(clientFd);
                }
            }
            clients.swap(kept);
        }
        if (mux != nullptr) {
            xSemaphoreGive(mux);
        }
        free(packet);
        ::close(fd);
    }

    void deliverPublish(const uint8_t *packet, size_t packetLen, int exceptFd) {
        if (packet == nullptr || packetLen < 4) {
            return;
        }
        size_t idx = 1;
        // skip remaining length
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

        if (mux != nullptr) {
            xSemaphoreTake(mux, portMAX_DELAY);
        }
        for (int fd : clients) {
            if (fd != exceptFd && fd >= 0) {
                send(fd, packet, packetLen, 0);
            }
        }
        if (mux != nullptr) {
            xSemaphoreGive(mux);
        }
        if (localHandler) {
            localHandler(topic, payload);
        }
        free(topic);
        free(payload);
    }

    static void parseConnectCredentials(
        const uint8_t *packet,
        size_t packetLen,
        char *clientIdOut,
        char *userOut,
        char *passOut
    ) {
        // Best-effort parse; auth still runs with empty strings when layout is odd.
        clientIdOut[0] = '\0';
        userOut[0] = '\0';
        passOut[0] = '\0';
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
        idx++;  // end of remaining length
        if (idx + 2 > packetLen) {
            return;
        }
        const uint16_t protoLen = (uint16_t)((packet[idx] << 8) | packet[idx + 1]);
        idx += 2 + protoLen + 1 + 1 + 2;  // proto + level + flags + keepalive
        if (idx + 2 > packetLen) {
            return;
        }
        const uint8_t connectFlags = packet[idx - 3];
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
            // will skip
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
    TaskHandle_t acceptTask = nullptr;
    SemaphoreHandle_t mux = nullptr;
    MessageCallback localHandler;
};

}  // namespace PicoMQTT
