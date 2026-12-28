#pragma once

#include "Arduino.h"
#include "WiFi.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Real BSD-socket WiFiClient for IDF host (RouterInterconnect / HTTP streaming).
class WiFiClient : public Stream {
public:
    WiFiClient() : sockFd(-1), timeoutMs(3000) {}

    explicit WiFiClient(int fd) : sockFd(fd), timeoutMs(3000) {
        applyTimeout();
    }

    WiFiClient(const WiFiClient &) = delete;
    WiFiClient &operator=(const WiFiClient &) = delete;

    WiFiClient(WiFiClient &&other) noexcept : sockFd(other.sockFd), timeoutMs(other.timeoutMs) {
        other.sockFd = -1;
    }

    WiFiClient &operator=(WiFiClient &&other) noexcept {
        if (this != &other) {
            stop();
            sockFd = other.sockFd;
            timeoutMs = other.timeoutMs;
            other.sockFd = -1;
        }
        return *this;
    }

    ~WiFiClient() {
        stop();
    }

    bool connect(const char *host, uint16_t port, int32_t timeout = 0) {
        if (host == nullptr || host[0] == '\0' || port == 0) {
            return false;
        }
        stop();
        const int fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (fd < 0) {
            return false;
        }
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        if (inet_aton(host, &addr.sin_addr) == 0) {
            addrinfo hints = {};
            hints.ai_family = AF_INET;
            hints.ai_socktype = SOCK_STREAM;
            addrinfo *result = nullptr;
            char portText[8];
            snprintf(portText, sizeof(portText), "%u", (unsigned)port);
            if (getaddrinfo(host, portText, &hints, &result) != 0 || result == nullptr) {
                ::close(fd);
                return false;
            }
            memcpy(&addr, result->ai_addr, sizeof(addr));
            freeaddrinfo(result);
            addr.sin_port = htons(port);
        }
        const uint32_t waitMs = timeout > 0 ? (uint32_t)timeout : timeoutMs;
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0) {
            fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        }
        const int rc = ::connect(fd, (sockaddr *)&addr, sizeof(addr));
        if (rc < 0 && errno != EINPROGRESS) {
            ::close(fd);
            return false;
        }
        fd_set wset;
        FD_ZERO(&wset);
        FD_SET(fd, &wset);
        timeval tv = {};
        tv.tv_sec = (time_t)(waitMs / 1000);
        tv.tv_usec = (suseconds_t)((waitMs % 1000) * 1000);
        if (select(fd + 1, nullptr, &wset, nullptr, &tv) <= 0) {
            ::close(fd);
            return false;
        }
        int soErr = 0;
        socklen_t soLen = sizeof(soErr);
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soErr, &soLen) != 0 || soErr != 0) {
            ::close(fd);
            return false;
        }
        if (flags >= 0) {
            fcntl(fd, F_SETFL, flags);
        }
        sockFd = fd;
        applyTimeout();
        return true;
    }

    bool connect(IPAddress ip, uint16_t port, int32_t timeout = 0) {
        char host[16];
        snprintf(
            host,
            sizeof(host),
            "%u.%u.%u.%u",
            (unsigned)ip[0],
            (unsigned)ip[1],
            (unsigned)ip[2],
            (unsigned)ip[3]
        );
        return connect(host, port, timeout);
    }

    void stop() {
        if (sockFd >= 0) {
            // Arduino NetworkClient::stop() closes the fd directly. Do not call
            // shutdown(SHUT_RDWR) first: the immediate close can discard/RST the
            // trailing OK/FIN bytes in lwIP before the peer reads them.
            ::close(sockFd);
            sockFd = -1;
        }
    }

    void setTimeout(uint32_t timeoutMilliseconds) {
        // Match Arduino Stream::setTimeout (milliseconds).
        timeoutMs = timeoutMilliseconds;
        applyTimeout();
    }

    void setNoDelay(bool enabled) {
        if (sockFd < 0) {
            return;
        }
        int flag = enabled ? 1 : 0;
        setsockopt(sockFd, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));
    }

    virtual bool connected() {
        if (sockFd < 0) {
            return false;
        }
        char probe = 0;
        const int n = ::recv(sockFd, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
        if (n == 0) {
            // Orderly peer close; keep the fd until stop/destructor like Arduino.
            return false;
        }
        if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
            return false;
        }
        return true;
    }

    int available() override {
        if (sockFd < 0) {
            return 0;
        }
        int count = 0;
#if defined(FIONREAD)
        if (ioctl(sockFd, FIONREAD, &count) == 0 && count > 0) {
            return count;
        }
#endif
        char probe = 0;
        const int n = ::recv(sockFd, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
        return n > 0 ? 1 : 0;
    }

    int read() override {
        uint8_t byte = 0;
        const int n = read(&byte, 1);
        return n == 1 ? (int)byte : -1;
    }

    int read(uint8_t *buffer, size_t length) {
        if (sockFd < 0 || buffer == nullptr || length == 0) {
            return -1;
        }
        // Non-blocking read: return only bytes already available, like Arduino
        // NetworkClient::read(buf, size). Callers (readExact) own the timeout loop.
        const int n = ::recv(sockFd, buffer, length, MSG_DONTWAIT);
        if (n > 0) {
            return n;
        }
        if (n == 0) {
            return 0;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 0;
        }
        return -1;
    }

    IPAddress remoteIP() {
        if (sockFd < 0) {
            return IPAddress();
        }
        sockaddr_in addr = {};
        socklen_t len = sizeof(addr);
        if (getpeername(sockFd, (sockaddr *)&addr, &len) != 0) {
            return IPAddress();
        }
        const uint32_t ip = ntohl(addr.sin_addr.s_addr);
        return IPAddress(
            (uint8_t)((ip >> 24) & 0xff),
            (uint8_t)((ip >> 16) & 0xff),
            (uint8_t)((ip >> 8) & 0xff),
            (uint8_t)(ip & 0xff)
        );
    }

    int peek() override {
        if (sockFd < 0) {
            return -1;
        }
        uint8_t byte = 0;
        const int n = ::recv(sockFd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
        return n == 1 ? (int)byte : -1;
    }

    virtual size_t readBytes(char *buffer, size_t length) {
        if (sockFd < 0 || buffer == nullptr || length == 0) {
            return 0;
        }
        size_t got = 0;
        const uint32_t start = millis();
        while (got < length) {
            const int n = read(reinterpret_cast<uint8_t *>(buffer) + got, length - got);
            if (n > 0) {
                got += (size_t)n;
                continue;
            }
            if (n < 0 || !connected()) {
                break;
            }
            if ((millis() - start) >= timeoutMs) {
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(2));
        }
        return got;
    }

    size_t readBytes(uint8_t *buffer, size_t length) {
        return readBytes(reinterpret_cast<char *>(buffer), length);
    }

    size_t write(uint8_t byte) override {
        return write(&byte, 1);
    }

    size_t write(const uint8_t *buffer, size_t size) override {
        if (sockFd < 0 || buffer == nullptr || size == 0) {
            return 0;
        }
        size_t sent = 0;
        while (sent < size) {
            const int n = ::send(sockFd, buffer + sent, size - sent, 0);
            if (n <= 0) {
                break;
            }
            sent += (size_t)n;
        }
        return sent;
    }

    int fd() const {
        return sockFd;
    }

    operator bool() {
        return connected();
    }

private:
    int sockFd;
    uint32_t timeoutMs;

    void applyTimeout() {
        if (sockFd < 0) {
            return;
        }
        timeval tv = {};
        tv.tv_sec = (time_t)(timeoutMs / 1000);
        tv.tv_usec = (suseconds_t)((timeoutMs % 1000) * 1000);
        setsockopt(sockFd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(sockFd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }
};
