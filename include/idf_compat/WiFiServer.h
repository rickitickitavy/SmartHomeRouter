#pragma once

#include "WiFiClient.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

class WiFiServer {
public:
    explicit WiFiServer(uint16_t port) : listenPort(port), listenFd(-1), noDelayFlag(true) {}

    ~WiFiServer() {
        stop();
    }

    void begin() {
        stop();
        const int fd = ::socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
        if (fd < 0) {
            return;
        }
        int yes = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(listenPort);
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        if (::bind(fd, (sockaddr *)&addr, sizeof(addr)) != 0 || ::listen(fd, 4) != 0) {
            ::close(fd);
            return;
        }
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags >= 0) {
            fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        }
        listenFd = fd;
    }

    void stop() {
        if (listenFd >= 0) {
            ::close(listenFd);
            listenFd = -1;
        }
    }

    void setNoDelay(bool enabled) {
        noDelayFlag = enabled;
    }

    bool hasClient() {
        if (listenFd < 0) {
            return false;
        }
        sockaddr_in client = {};
        socklen_t len = sizeof(client);
        const int fd = ::accept(listenFd, (sockaddr *)&client, &len);
        if (fd < 0) {
            return false;
        }
        // Peek-accept: close and re-listen would lose it — stash for available().
        pendingFd = fd;
        return true;
    }

    WiFiClient available() {
        int fd = pendingFd;
        pendingFd = -1;
        if (fd < 0 && listenFd >= 0) {
            sockaddr_in client = {};
            socklen_t len = sizeof(client);
            fd = ::accept(listenFd, (sockaddr *)&client, &len);
        }
        if (fd < 0) {
            return WiFiClient();
        }
        WiFiClient client(fd);
        client.setNoDelay(noDelayFlag);
        return client;
    }

    operator bool() const {
        return listenFd >= 0;
    }

private:
    uint16_t listenPort;
    int listenFd;
    int pendingFd = -1;
    bool noDelayFlag;
};
