#pragma once

#include <stdint.h>

// Per-channel history selection shared by device history, reportable rows,
// and the native history tests.
constexpr uint8_t kHistoryChannelMax = 16;
constexpr uint8_t kHistoryChannelParsingMax = 8;

// Channel count 0 is multichannel-with-parsing (same 8-channel picker as the
// console), 1 is single-channel, 2..16 is explicit multichannel.
inline uint8_t historySupportedChannelCount(uint8_t channelCount) {
    if (channelCount == 0) {
        return kHistoryChannelParsingMax;
    }
    if (channelCount >= 2 && channelCount <= kHistoryChannelMax) {
        return channelCount;
    }
    return 1;
}

inline uint16_t historySupportedChannelMask(uint8_t channelCount) {
    const uint8_t count = historySupportedChannelCount(channelCount);
    if (count >= kHistoryChannelMax) {
        return 0xFFFFu;
    }
    return (uint16_t)((1u << count) - 1u);
}

inline bool historyChannelSupported(uint8_t channelCount, uint8_t channel) {
    if (channel < 1) {
        return false;
    }
    return channel <= historySupportedChannelCount(channelCount);
}

inline bool historyChannelMaskHasChannel(uint16_t mask, uint8_t channel) {
    if (channel < 1 || channel > kHistoryChannelMax) {
        return false;
    }
    return (mask & (uint16_t)(1u << (channel - 1))) != 0;
}

// Single-channel devices keep the legacy epsilon-only rule.
// Mask 0 is legacy/no explicit selection and expands to every supported channel.
inline bool historyChannelEnabled(
    uint16_t mask,
    uint8_t channelCount,
    uint8_t channel,
    bool epsilonEnabled
) {
    if (!epsilonEnabled) {
        return false;
    }
    if (channelCount == 1) {
        // Single-channel devices keep the legacy epsilon-only rule.
        return true;
    }
    if (!historyChannelSupported(channelCount, channel)) {
        return false;
    }
    if (mask == 0) {
        return true;
    }
    return historyChannelMaskHasChannel(mask, channel);
}
