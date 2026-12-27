#pragma once

#include "GlobalSettings.h"
#include "DeviceTopicMap.h"
#include <Arduino.h>

class SettingsManager {
public:
    SettingsManager();

    GlobalSettings *getSettings();
    DeviceTopicMap *deviceMap();
    void readSettings();
    void saveSetting(bool restart);
    void saveMain(bool restart);
    bool saveDeviceSlot(int slotIndex);
    bool saveDevicesJson();
    void loadDeviceFile();
    PsramJsonBuffer devicesJsonFile();
    void applyDefaults();
    void resetWiFi();
    void logSettings();
    void requestRestart();
    void setPreRestartHandler(void (*handler)());
    bool handlePendingRestart(unsigned long delayMs);
    bool mainEqualsCommitted() const;
    uint32_t spiSpeedHz() const;
    void setSpiSpeedHz(uint32_t speedHz);
    uint32_t rfUpdateSpiSpeedHz() const;
    void setRfUpdateSpiSpeedHz(uint32_t speedHz);
    uint8_t blueLedBrightness() const;
    uint8_t greenLedBrightness() const;
    void setLedBrightness(uint8_t bluePercent, uint8_t greenPercent);
    uint8_t historyMaxStoreDays() const;
    void setHistoryMaxStoreDays(uint8_t days);
    uint8_t historySweepIntervalMin() const;
    void setHistorySweepIntervalMin(uint8_t minutes);
    uint16_t historyMaxSizeKiB() const;
    void setHistoryMaxSizeKiB(uint16_t sizeKiB);
    uint16_t historyEntrySize() const;
    void setHistoryEntrySize(uint16_t entrySize);
    uint16_t historySdBackupIntervalMin() const;
    void setHistorySdBackupIntervalMin(uint16_t minutes);
    bool historyPersistFlash() const;
    void setHistoryPersistFlash(bool enabled);
    uint16_t historyFlashBackupIntervalMin() const;
    void setHistoryFlashBackupIntervalMin(uint16_t minutes);
    bool reconcileHistoryFlashPersist();
    uint16_t lowMemoryThresholdKb() const;
    void setLowMemoryThresholdKb(uint16_t thresholdKb);
    int16_t timeZoneUtcOffsetMin() const;
    void setTimeZoneUtcOffsetMin(int16_t offsetMin);
    static int16_t clampTimeZoneUtcOffsetMin(int offsetMin);
    uint16_t wsBroadcastRateLimitMs() const;
    void setWsBroadcastRateLimitMs(uint16_t intervalMs);
    static uint16_t clampWsBroadcastRateLimitMs(uint16_t intervalMs);
    uint16_t statusBroadcastMinIntervalMs() const;
    void setStatusBroadcastMinIntervalMs(uint16_t intervalMs);
    static uint16_t clampStatusBroadcastMinIntervalMs(uint16_t intervalMs);
    static bool isValidHistoryEntrySize(uint16_t entrySize);
    static uint8_t clampHistoryMaxStoreDays(uint8_t days);
    static uint8_t clampHistorySweepIntervalMin(uint8_t minutes);
    static uint16_t clampHistorySdBackupIntervalMin(uint16_t minutes);
    static uint16_t clampHistoryFlashBackupIntervalMin(uint16_t minutes);
    static uint16_t clampLowMemoryThresholdKb(uint16_t thresholdKb);
    uint8_t uiTheme() const;
    void setUiTheme(uint8_t themeId);
    static const char *uiThemeJsonId(uint8_t themeId);
    static uint8_t uiThemeFromJsonId(const char *themeId);
    static uint32_t clampSpiSpeedHz(uint32_t speedHz);
    static uint32_t clampRfUpdateSpiSpeedHz(uint32_t speedHz);
    static uint8_t clampLedBrightnessPercent(uint8_t percent);
    static void clampMqttClientTimeout(int &timeoutMs);
    static void clampZigbeeChannel(uint8_t &channel);
    static void clampEmailPort(int &port);
    static void clampEmailTimeoutMs(int &timeoutMs, int defaultMs);
    static void clampEmailCheckAccountIntervalMin(int &intervalMin);
    static bool isEmailConfigured(const EmailSettings &emailSettings);
    void applyEmailDefaults();

private:
    GlobalSettings settings;
    GlobalSettings committedMain;
    DeviceTopicMap topicMap;
    bool pendingRestart = false;
    unsigned long restartRequestedMs = 0;
    void (*preRestartHandler)() = nullptr;

    void readSettings(GlobalSettings *destination);
    void writeEepromDirty(const uint8_t *nextImage, const uint8_t *previousImage, size_t length);
    void createEmptyDeviceFile();
    void parseDevicesJson(const String &json);
    void upgradeLegacyMainFromEeprom();
    void upgradeMainFromVersion5();
    void upgradeMainFromVersion6();
    void upgradeMainFromVersion7();
};
