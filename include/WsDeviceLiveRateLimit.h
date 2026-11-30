#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Coalesce per-IEEE live upserts and emit at most once per minIntervalMs.
//
// Required timing (example minIntervalMs=500):
//   t=0     event A  → send immediately
//   t=70..280 events B,C,D,E → collect only (coalesce per IEEE)
//   t=500   flush B..E automatically — must NOT wait for a later event
//
// Callers must deadline-flush via timer/pump when ready(); never rely on the next note().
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

    // 0 = flush now; UINT32_MAX = nothing pending.
    uint32_t msUntilReady(uint32_t nowMs, uint16_t minIntervalMs) const {
        if (!anyPending()) {
            return UINT32_MAX;
        }
        if (!everBroadcast) {
            return 0;
        }
        const uint32_t elapsed = (uint32_t)(nowMs - lastBroadcastMs);
        if (elapsed >= (uint32_t)minIntervalMs) {
            return 0;
        }
        return (uint32_t)minIntervalMs - elapsed;
    }

    // If due: copy pending IEEEs into out[], clear pending, stamp lastBroadcastMs.
    // Returns number harvested (0 if not due / empty).
    int harvestDue(uint32_t nowMs, uint16_t minIntervalMs, uint8_t out[][8], int outMax) {
        if (out == nullptr || outMax <= 0 || !ready(nowMs, minIntervalMs)) {
            return 0;
        }
        int count = 0;
        for (int i = 0; i < kMaxPending; i++) {
            if (!pending[i].used) {
                continue;
            }
            if (count < outMax) {
                memcpy(out[count], pending[i].ieee, 8);
                count++;
            }
            pending[i].used = false;
        }
        lastBroadcastMs = nowMs;
        everBroadcast = true;
        return count;
    }
};
