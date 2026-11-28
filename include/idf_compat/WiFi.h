#pragma once

#include "Arduino.h"

#if defined(BOARD_ROLE_HOST)
#include "HostWifi.h"
#endif

enum WifiShimMode {
    WIFI_OFF = 0,
    WIFI_STA = 1,
    WIFI_AP = 2,
    WIFI_AP_STA = 3
};

// esp_wifi.h owns wifi_mode_t when included first (see RouterInterconnect.cpp).
#ifndef WIFI_MODE_T_DEFINED_BY_ESP_WIFI
using wifi_mode_t = WifiShimMode;
#endif

enum wl_status_t {
    WL_IDLE_STATUS = 0,
    WL_NO_SSID_AVAIL = 1,
    WL_SCAN_COMPLETED = 2,
    WL_CONNECTED = 3,
    WL_CONNECT_FAILED = 4,
    WL_CONNECTION_LOST = 5,
    WL_DISCONNECTED = 6
};

class IPAddress {
public:
    IPAddress() {
        memset(octets, 0, sizeof(octets));
    }

    IPAddress(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
        octets[0] = a;
        octets[1] = b;
        octets[2] = c;
        octets[3] = d;
    }

    explicit IPAddress(uint32_t address) {
        octets[0] = (uint8_t)(address & 0xFF);
        octets[1] = (uint8_t)((address >> 8) & 0xFF);
        octets[2] = (uint8_t)((address >> 16) & 0xFF);
        octets[3] = (uint8_t)((address >> 24) & 0xFF);
    }

    uint8_t operator[](int index) const {
        if (index < 0 || index > 3) {
            return 0;
        }
        return octets[index];
    }

    uint8_t &operator[](int index) {
        static uint8_t sink = 0;
        if (index < 0 || index > 3) {
            return sink;
        }
        return octets[index];
    }

    bool fromString(const char *text) {
        if (text == nullptr) {
            return false;
        }
        unsigned a = 0;
        unsigned b = 0;
        unsigned c = 0;
        unsigned d = 0;
        if (sscanf(text, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) {
            return false;
        }
        if (a > 255 || b > 255 || c > 255 || d > 255) {
            return false;
        }
        octets[0] = (uint8_t)a;
        octets[1] = (uint8_t)b;
        octets[2] = (uint8_t)c;
        octets[3] = (uint8_t)d;
        return true;
    }

    String toString() const {
        char tmp[16];
        snprintf(tmp, sizeof(tmp), "%u.%u.%u.%u", octets[0], octets[1], octets[2], octets[3]);
        return String(tmp);
    }

    operator uint32_t() const {
        return (uint32_t)octets[0]
            | ((uint32_t)octets[1] << 8)
            | ((uint32_t)octets[2] << 16)
            | ((uint32_t)octets[3] << 24);
    }

    uint8_t octets[4];
};

class WiFiClass {
public:
    wifi_mode_t getMode() {
#if defined(BOARD_ROLE_HOST)
        return (wifi_mode_t)hostWifiGetModeInt();
#else
        return (wifi_mode_t)WIFI_OFF;
#endif
    }
    bool mode(wifi_mode_t nextMode) {
#if defined(BOARD_ROLE_HOST)
        return hostWifiSetModeInt((int)nextMode);
#else
        (void)nextMode;
        return false;
#endif
    }
    void persistent(bool) {}
    wl_status_t status() {
#if defined(BOARD_HOST_P4)
        return hostWifiIsStaConnectedP4() ? WL_CONNECTED : WL_DISCONNECTED;
#elif defined(BOARD_HOST_S3)
        return hostWifiIsStaConnectedS3() ? WL_CONNECTED : WL_DISCONNECTED;
#else
        return WL_DISCONNECTED;
#endif
    }
    IPAddress localIP() {
        uint8_t octets[4] = {};
#if defined(BOARD_HOST_P4)
        if (hostWifiCopyLocalIpP4(octets)) {
            return IPAddress(octets[0], octets[1], octets[2], octets[3]);
        }
#elif defined(BOARD_HOST_S3)
        if (hostWifiCopyLocalIpS3(octets)) {
            return IPAddress(octets[0], octets[1], octets[2], octets[3]);
        }
#endif
        return IPAddress();
    }
    IPAddress softAPIP() {
        uint8_t octets[4] = {};
#if defined(BOARD_ROLE_HOST)
        if (hostWifiCopySoftApIp(octets)) {
            return IPAddress(octets[0], octets[1], octets[2], octets[3]);
        }
#endif
        return localIP();
    }
    int RSSI() {
        int8_t rssi = 0;
#if defined(BOARD_HOST_P4)
        if (hostWifiStaRssiDbmP4(&rssi)) {
            return rssi;
        }
#elif defined(BOARD_HOST_S3)
        if (hostWifiStaRssiDbmS3(&rssi)) {
            return rssi;
        }
#endif
        return 0;
    }
    bool disconnect(bool = true) {
#if defined(BOARD_ROLE_HOST)
        return hostWifiDisconnect();
#else
        return false;
#endif
    }
    bool disconnect(bool, bool, int) {
#if defined(BOARD_ROLE_HOST)
        return hostWifiDisconnect();
#else
        return false;
#endif
    }
    void macAddress(uint8_t macOut[6]) {
        if (macOut == nullptr) {
            return;
        }
        memset(macOut, 0, 6);
#if defined(BOARD_HOST_P4)
        hostWifiCopyStaMacP4(macOut);
#elif defined(BOARD_HOST_S3)
        hostWifiCopyStaMacS3(macOut);
#endif
    }
    String macAddress() {
        uint8_t mac[6] = {};
        macAddress(mac);
        char text[18];
        snprintf(
            text,
            sizeof(text),
            "%02X:%02X:%02X:%02X:%02X:%02X",
            mac[0],
            mac[1],
            mac[2],
            mac[3],
            mac[4],
            mac[5]
        );
        return String(text);
    }
};

inline WiFiClass WiFi;
