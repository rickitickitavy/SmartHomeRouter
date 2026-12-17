#pragma once

#if defined(BOARD_ROLE_HOST)

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_random.h"

// Random temporary ID generated once per host boot. Never persisted.
inline const char *hostBootIdEnsure() {
    static char s_bootId[33] = {};
    if (s_bootId[0] == '\0') {
        uint8_t raw[16] = {};
        esp_fill_random(raw, sizeof(raw));
        static const char kHex[] = "0123456789abcdef";
        for (size_t i = 0; i < sizeof(raw); i++) {
            s_bootId[i * 2] = kHex[(raw[i] >> 4) & 0x0f];
            s_bootId[i * 2 + 1] = kHex[raw[i] & 0x0f];
        }
        s_bootId[sizeof(raw) * 2] = '\0';
    }
    return s_bootId;
}

inline const char *hostBootId() {
    return hostBootIdEnsure();
}

static constexpr const char *kHostBootIdHeader = "X-Router-Boot-Id";

#endif
