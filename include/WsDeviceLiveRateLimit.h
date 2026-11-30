#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Coalesce per-IEEE live upserts and emit at most once per minIntervalMs.
// First pending change after idle flushes immediately; further changes wait
// until the interval elapses, then flush all accumulated IEEEs together.
struct WsDeviceLiveRateLimit {
    static constexpr int kMaxPending = 128;

    struct Slot {
        bool used;
        uint8_t ieee[8];
    };

    Slot pending[kMaxPending]{};
    uint32_t lastBroadcastMs = 0;
    bool everBroadcast = false;

    bool anyPending() const {
        for (int i = 0; i < kMaxPending; i++) {
            if (pending[i].used) {
                return true;
            }
        }
        return false;
    }

    void note(const uint8_t ieee[8]) {
        if (ieee == nullptr) {
            return;
        }
        for (int i = 0; i < kMaxPending; i++) {
            if (pending[i].used && memcmp(pending[i].ieee, ieee, 8) == 0) {
                return;
            }
        }
        for (int i = 0; i < kMaxPending; i++) {
            if (!pending[i].used) {
                pending[i].used = true;
                memcpy(pending[i].ieee, ieee, 8);
                return;
            }
        }
        // Table full under extreme load: replace slot 0 so newest pressure still moves.
        pending[0].used = true;
        memcpy(pending[0].ieee, ieee, 8);
    }

    void clearIeee(const uint8_t ieee[8]) {
        if (ieee == nullptr) {
            return;
        }
        for (int i = 0; i < kMaxPending; i++) {
            if (pending[i].used && memcmp(pending[i].ieee, ieee, 8) == 0) {
                pending[i].used = false;
            }
        }
    }

    void clearAll() {
        for (int i = 0; i < kMaxPending; i++) {
            pending[i].used = false;
        }
    }

    bool ready(uint32_t nowMs, uint16_t minIntervalMs) const {
        if (!anyPending()) {
            return false;
        }
        if (!everBroadcast) {
            return true;
        }
        return (uint32_t)(nowMs - lastBroadcastMs) >= (uint32_t)minIntervalMs;
    }

    template <typename SendFn>
    void flush(uint32_t nowMs, SendFn &&sendUpsert) {
        for (int i = 0; i < kMaxPending; i++) {
            if (!pending[i].used) {
                continue;
            }
            sendUpsert(pending[i].ieee);
            pending[i].used = false;
        }
        lastBroadcastMs = nowMs;
        everBroadcast = true;
    }
};
