#include "Arduino.h"

#include "driver/ledc.h"

#include <string.h>

namespace {

constexpr int kMaxLedcPins = 8;
constexpr ledc_mode_t kLedcMode = LEDC_LOW_SPEED_MODE;
constexpr ledc_timer_t kLedcTimer = LEDC_TIMER_0;

struct LedcPinMap {
    int pin;
    ledc_channel_t channel;
    uint8_t resolutionBits;
};

LedcPinMap s_maps[kMaxLedcPins];
int s_mapCount = 0;
bool s_timerReady = false;
int s_timerFreqHz = 0;
uint8_t s_timerResolutionBits = 0;
int s_nextChannel = 0;

LedcPinMap *findMap(int pin) {
    for (int i = 0; i < s_mapCount; ++i) {
        if (s_maps[i].pin == pin) {
            return &s_maps[i];
        }
    }
    return nullptr;
}

}  // namespace

bool ledcAttach(int pin, int freq, int resolution) {
    if (pin < 0 || freq <= 0 || resolution <= 0 || resolution > 14) {
        return false;
    }
    if (findMap(pin) != nullptr) {
        return true;
    }
    if (s_mapCount >= kMaxLedcPins || s_nextChannel >= LEDC_CHANNEL_MAX) {
        return false;
    }

    if (!s_timerReady || s_timerFreqHz != freq || s_timerResolutionBits != (uint8_t)resolution) {
        ledc_timer_config_t timerConfig = {};
        timerConfig.speed_mode = kLedcMode;
        timerConfig.duty_resolution = static_cast<ledc_timer_bit_t>(resolution);
        timerConfig.timer_num = kLedcTimer;
        timerConfig.freq_hz = static_cast<uint32_t>(freq);
        timerConfig.clk_cfg = LEDC_AUTO_CLK;
        if (ledc_timer_config(&timerConfig) != ESP_OK) {
            return false;
        }
        s_timerReady = true;
        s_timerFreqHz = freq;
        s_timerResolutionBits = static_cast<uint8_t>(resolution);
    }

    const ledc_channel_t channel = static_cast<ledc_channel_t>(s_nextChannel);
    ledc_channel_config_t channelConfig = {};
    channelConfig.gpio_num = pin;
    channelConfig.speed_mode = kLedcMode;
    channelConfig.channel = channel;
    channelConfig.intr_type = LEDC_INTR_DISABLE;
    channelConfig.timer_sel = kLedcTimer;
    channelConfig.duty = 0;
    channelConfig.hpoint = 0;
    if (ledc_channel_config(&channelConfig) != ESP_OK) {
        return false;
    }

    s_maps[s_mapCount].pin = pin;
    s_maps[s_mapCount].channel = channel;
    s_maps[s_mapCount].resolutionBits = static_cast<uint8_t>(resolution);
    s_mapCount++;
    s_nextChannel++;
    return true;
}

void ledcWrite(int pin, int duty) {
    LedcPinMap *map = findMap(pin);
    if (map == nullptr) {
        return;
    }
    const uint32_t maxDuty = (1UL << map->resolutionBits) - 1UL;
    uint32_t clamped = duty < 0 ? 0u : static_cast<uint32_t>(duty);
    if (clamped > maxDuty) {
        clamped = maxDuty;
    }
    ledc_set_duty(kLedcMode, map->channel, clamped);
    ledc_update_duty(kLedcMode, map->channel);
}
