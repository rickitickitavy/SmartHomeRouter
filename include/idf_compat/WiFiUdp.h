#pragma once

#include "WiFi.h"

#include "lwip/sockets.h"
#include "lwip/igmp.h"
#include "lwip/ip4_addr.h"

#include <string.h>
#include <unistd.h>

class WiFiUDP {
public:
    bool begin(uint16_t port) {
        stop();
        sockFd = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
        if (sockFd < 0) {
            return false;
        }
        int yes = 1;
        setsockopt(sockFd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (bind(sockFd, (sockaddr *)&addr, sizeof(addr)) != 0) {
            stop();
            return false;
        }
        localPort = port;
        return true;
    }

    bool beginMulticast(IPAddress address, uint16_t port) {
        if (!begin(port)) {
            return false;
        }
        ip4_addr_t multi = {};
        IP4_ADDR(&multi, address[0], address[1], address[2], address[3]);
        ip4_addr_t ifAddr = {};
        IPAddress local = WiFi.localIP();
        IP4_ADDR(&ifAddr, local[0], local[1], local[2], local[3]);
        if (igmp_joingroup(&ifAddr, &multi) != ERR_OK) {
            // Still allow send/receive on the bound UDP socket.
        }
        memcpy(multicastOctets, address.octets, 4);
        multicastPort = port;
        return true;
    }

    bool beginMulticast(IPAddress /*local*/, IPAddress multicast, uint16_t port) {
        return beginMulticast(multicast, port);
    }

    bool beginMulticast(IPAddress local, IPAddress multicast, int port) {
        return beginMulticast(local, multicast, (uint16_t)port);
    }

    void stop() {
        if (sockFd >= 0) {
            close(sockFd);
            sockFd = -1;
        }
        localPort = 0;
        multicastPort = 0;
        rxLen = 0;
        rxPos = 0;
    }

    int beginPacket(const char *host, uint16_t port) {
        if (host == nullptr || sockFd < 0) {
            return 0;
        }
        memset(&txAddr, 0, sizeof(txAddr));
        txAddr.sin_family = AF_INET;
        txAddr.sin_port = htons(port);
        if (inet_aton(host, &txAddr.sin_addr) == 0) {
            return 0;
        }
        txLen = 0;
        return 1;
    }

    int beginPacket(IPAddress ip, uint16_t port) {
        char host[16];
        snprintf(host, sizeof(host), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
        return beginPacket(host, port);
    }

    int endPacket() {
        if (sockFd < 0) {
            return 0;
        }
        const int sent = sendto(sockFd, txBuf, txLen, 0, (sockaddr *)&txAddr, sizeof(txAddr));
        return sent == (int)txLen ? 1 : 0;
    }

    size_t write(const uint8_t *buffer, size_t size) {
        if (buffer == nullptr || size == 0) {
            return 0;
        }
        const size_t room = sizeof(txBuf) - txLen;
        const size_t copy = size < room ? size : room;
        memcpy(txBuf + txLen, buffer, copy);
        txLen += copy;
        return copy;
    }

    size_t write(uint8_t value) {
        return write(&value, 1);
    }

    int parsePacket() {
        if (sockFd < 0) {
            return 0;
        }
        sockaddr_in from = {};
        socklen_t fromLen = sizeof(from);
        const int n = recvfrom(sockFd, rxBuf, sizeof(rxBuf), MSG_DONTWAIT, (sockaddr *)&from, &fromLen);
        if (n <= 0) {
            rxLen = 0;
            rxPos = 0;
            return 0;
        }
        rxLen = (size_t)n;
        rxPos = 0;
        remoteAddr = from;
        return n;
    }

    int available() {
        return (int)(rxLen > rxPos ? (rxLen - rxPos) : 0);
    }

    int read(char *buffer, size_t len) {
        if (buffer == nullptr || len == 0 || rxPos >= rxLen) {
            return 0;
        }
        const size_t copy = len < (rxLen - rxPos) ? len : (rxLen - rxPos);
        memcpy(buffer, rxBuf + rxPos, copy);
        rxPos += copy;
        return (int)copy;
    }

    int read(uint8_t *buffer, size_t len) {
        return read(reinterpret_cast<char *>(buffer), len);
    }

    IPAddress remoteIP() {
        const uint32_t addr = remoteAddr.sin_addr.s_addr;
        return IPAddress(
            (uint8_t)(addr & 0xFF),
            (uint8_t)((addr >> 8) & 0xFF),
            (uint8_t)((addr >> 16) & 0xFF),
            (uint8_t)((addr >> 24) & 0xFF)
        );
    }

    uint16_t remotePort() {
        return ntohs(remoteAddr.sin_port);
    }

private:
    int sockFd = -1;
    uint16_t localPort = 0;
    uint16_t multicastPort = 0;
    uint8_t multicastOctets[4] = {};
    uint8_t txBuf[1472] = {};
    size_t txLen = 0;
    sockaddr_in txAddr = {};
    uint8_t rxBuf[1472] = {};
    size_t rxLen = 0;
    size_t rxPos = 0;
    sockaddr_in remoteAddr = {};
};
