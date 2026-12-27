#include "SettingsManager.h"
#include "Logger.h"
#include "Defines.h"
#include "JsonField.h"

#include <EEPROM.h>
#include <LittleFS.h>
#include <stdlib.h>
#include <string.h>
#include <WiFi.h>

SettingsManager::SettingsManager() {
    EEPROM.begin(4096);
    LOGGER.info("Load settings...");

    char marker[4];
    for (int i = 0; i < 4; i++) {
        marker[i] = (char)EEPROM.read(i);
    }
    const bool haveMarker = marker[0] == (char)GLOBAL_SETTINGS_MARKER_0
        && marker[1] == (char)GLOBAL_SETTINGS_MARKER_1
        && marker[2] == (char)GLOBAL_SETTINGS_MARKER_2
        && marker[3] == (char)GLOBAL_SETTINGS_MARKER_3;
    if (!haveMarker) {
        LOGGER.warning("Settings uninitialized; writing defaults");
        applyDefaults();
        saveMain(true);
        memcpy(&committedMain, &settings, sizeof(settings));
        logSettings();
        return;
    }

    const unsigned char storedVersion = (unsigned char)EEPROM.read(offsetof(GlobalSettings, version));
    LOGGER.info("Settings loaded. Version " + String(storedVersion));
    if (storedVersion == 4) {
        upgradeLegacyMainFromEeprom();
        saveMain(false);
    } else if (storedVersion == 5) {
        upgradeMainFromVersion5();
        saveMain(false);
    } else if (storedVersion == 6) {
        upgradeMainFromVersion6();
        saveMain(false);
    } else if (storedVersion == 7) {
        upgradeMainFromVersion7();
        saveMain(false);
    } else if (storedVersion == GLOBAL_CURRENT_SETTINGS_VERSION) {
        readSettings();
    } else {
        applyDefaults();
        saveMain(false);
    }

    clampMqttClientTimeout(settings.mqtt.clientTimeoutMs);
    if (settings.mqtt.bornIntervalMin < MQTT_BORN_INTERVAL_MIN
        || settings.mqtt.bornIntervalMin > MQTT_BORN_INTERVAL_MAX) {
        settings.mqtt.bornIntervalMin = DEFAULT_MQTT_BORN_INTERVAL_MIN;
    }
    clampZigbeeChannel(settings.zigbee.channel);
    if (settings.wifi.mode != WifiSettingsModeAp && settings.wifi.mode != WifiSettingsModeSta) {
        settings.wifi.mode = WifiSettingsModeAp;
    }
    {
        uint8_t rawOtg = 0;
        memcpy(&rawOtg, &settings.wifi.otgEnabled, sizeof(rawOtg));
        if (rawOtg > 1) {
            settings.wifi.otgEnabled = false;
        }
    }
    {
        uint8_t rawMqtt = 0;
        memcpy(&rawMqtt, &settings.mqtt.serverType, sizeof(rawMqtt));
        settings.mqtt.serverType = clampMqttServerType(rawMqtt);
    }
    {
        uint8_t rawEncryption = 0;
        memcpy(&rawEncryption, &settings.email.encryption, sizeof(rawEncryption));
        settings.email.encryption = clampEmailEncryptionMode(rawEncryption);
    }
    {
        uint8_t rawAuth = 0;
        memcpy(&rawAuth, &settings.email.authEnabled, sizeof(rawAuth));
        if (rawAuth > 1) {
            settings.email.authEnabled = true;
        }
    }
    clampEmailPort(settings.email.port);
    clampEmailTimeoutMs(settings.email.connectTimeoutMs, DEFAULT_EMAIL_CONNECT_TIMEOUT_MS);
    clampEmailTimeoutMs(settings.email.sendTimeoutMs, DEFAULT_EMAIL_SEND_TIMEOUT_MS);
    clampEmailCheckAccountIntervalMin(settings.email.checkAccountIntervalMin);
    memcpy(&committedMain, &settings, sizeof(settings));
    logSettings();
}

void SettingsManager::applyDefaults() {
    memset(&settings, 0, sizeof(settings));
    topicMap.clearAll();
    settings.initMarker[0] = GLOBAL_SETTINGS_MARKER_0;
    settings.initMarker[1] = GLOBAL_SETTINGS_MARKER_1;
    settings.initMarker[2] = GLOBAL_SETTINGS_MARKER_2;
    settings.initMarker[3] = GLOBAL_SETTINGS_MARKER_3;
    settings.version = GLOBAL_CURRENT_SETTINGS_VERSION;

    resetWiFi();

    strncpy(settings.mqtt.server, DEFAULT_MQTT_SERVER, sizeof(settings.mqtt.server) - 1);
    settings.mqtt.port = DEFAULT_MQTT_PORT;
    settings.mqtt.reconnectIntervalMs = DEFAULT_MQTT_RECONNECT_MS;
    settings.mqtt.clientTimeoutMs = DEFAULT_MQTT_CLIENT_TIMEOUT_MS;
    settings.mqtt.serverType = MqttServerTypeDisable;
    strncpy(settings.mqtt.clientId, DEFAULT_MQTT_CLIENT_ID, sizeof(settings.mqtt.clientId) - 1);
    strncpy(settings.mqtt.baseTopic, DEFAULT_MQTT_BASE_TOPIC, sizeof(settings.mqtt.baseTopic) - 1);
    settings.mqtt.serverBornTopic[0] = '\0';
    settings.mqtt.bornIntervalMin = DEFAULT_MQTT_BORN_INTERVAL_MIN;

    settings.zigbee.channel = DEFAULT_ZIGBEE_CHANNEL;
    settings.zigbee.permitJoinOnBootSec = DEFAULT_PERMIT_JOIN_SEC;
    applyEmailDefaults();
    setSpiSpeedHz(DEFAULT_SPI_SPEED_HZ);
    setRfUpdateSpiSpeedHz(DEFAULT_RF_UPDATE_SPI_SPEED_HZ);
    setLedBrightness(DEFAULT_LED_BRIGHTNESS_PERCENT, DEFAULT_LED_BRIGHTNESS_PERCENT);
    setHistoryMaxStoreDays(DEFAULT_HISTORY_MAX_STORE_DAYS);
    setHistorySweepIntervalMin(DEFAULT_HISTORY_SWEEP_INTERVAL_MIN);
    setHistoryMaxSizeKiB(DEFAULT_HISTORY_MAX_SIZE_KIB);
    setHistoryEntrySize(DEFAULT_HISTORY_ENTRY_SIZE);
    setHistorySdBackupIntervalMin(DEFAULT_HISTORY_SD_BACKUP_INTERVAL_MIN);
    setLowMemoryThresholdKb(DEFAULT_LOW_MEMORY_THRESHOLD_KB);
    setWsBroadcastRateLimitMs(DEFAULT_WS_BROADCAST_RATE_LIMIT_MS);
    setStatusBroadcastMinIntervalMs(DEFAULT_STATUS_BROADCAST_MIN_INTERVAL_MS);
}

void SettingsManager::applyEmailDefaults() {
    memset(&settings.email, 0, sizeof(settings.email));
    settings.email.port = DEFAULT_EMAIL_SMTP_PORT;
    settings.email.encryption = EmailEncryptionStartTls;
    settings.email.authEnabled = true;
    settings.email.connectTimeoutMs = DEFAULT_EMAIL_CONNECT_TIMEOUT_MS;
    settings.email.sendTimeoutMs = DEFAULT_EMAIL_SEND_TIMEOUT_MS;
    settings.email.checkAccountIntervalMin = DEFAULT_EMAIL_CHECK_ACCOUNT_INTERVAL_MIN;
}

void SettingsManager::clampEmailPort(int &port) {
    if (port < EMAIL_SMTP_PORT_MIN || port > EMAIL_SMTP_PORT_MAX) {
        port = DEFAULT_EMAIL_SMTP_PORT;
    }
}

void SettingsManager::clampEmailTimeoutMs(int &timeoutMs, int defaultMs) {
    if (timeoutMs < EMAIL_TIMEOUT_MS_MIN || timeoutMs > EMAIL_TIMEOUT_MS_MAX) {
        timeoutMs = defaultMs;
    }
}

void SettingsManager::clampEmailCheckAccountIntervalMin(int &intervalMin) {
    if (intervalMin < EMAIL_CHECK_ACCOUNT_INTERVAL_MIN
        || intervalMin > EMAIL_CHECK_ACCOUNT_INTERVAL_MAX) {
        intervalMin = DEFAULT_EMAIL_CHECK_ACCOUNT_INTERVAL_MIN;
    }
}

bool SettingsManager::isEmailConfigured(const EmailSettings &emailSettings) {
    if (emailSettings.host[0] == '\0' || emailSettings.fromAddress[0] == '\0') {
        return false;
    }
    if (emailSettings.port < EMAIL_SMTP_PORT_MIN || emailSettings.port > EMAIL_SMTP_PORT_MAX) {
        return false;
    }
    if (emailSettings.authEnabled
        && (emailSettings.username[0] == '\0' || emailSettings.password[0] == '\0')) {
        return false;
    }
    return true;
}

void SettingsManager::upgradeLegacyMainFromEeprom() {
    memset(&settings, 0, sizeof(settings));
    uint8_t *mainBytes = (uint8_t *)&settings;
    for (size_t i = 0; i < kSettingsMainUsed; i++) {
        mainBytes[i] = EEPROM.read(i);
    }
    settings.version = GLOBAL_CURRENT_SETTINGS_VERSION;
    settings.mqtt.serverBornTopic[0] = '\0';
    settings.mqtt.bornIntervalMin = DEFAULT_MQTT_BORN_INTERVAL_MIN;
    applyEmailDefaults();
    memset(settings.alignPad, 0, sizeof(settings.alignPad));
    memset(settings.reserved, 0, sizeof(settings.reserved));
    topicMap.clearAll();
    LOGGER.info("Legacy EEPROM main upgraded; devices stay on the slave");
}

void SettingsManager::upgradeMainFromVersion5() {
    struct MqttSettingsV5 {
        char server[64];
        int port;
        long reconnectIntervalMs;
        int clientTimeoutMs;
        MqttServerType serverType;
        char username[32];
        char password[64];
        char clientId[32];
        char baseTopic[32];
    };
    struct SettingsMainCoreV5 {
        char initMarker[4];
        unsigned char version;
        WifiSettings wifi;
        MqttSettingsV5 mqtt;
        ZigbeeSettings zigbee;
    };
    constexpr size_t kSettingsMainUsedV5 =
        offsetof(SettingsMainCoreV5, zigbee) + sizeof(ZigbeeSettings);
    constexpr size_t kSettingsAlignPadV5 = (128u - (kSettingsMainUsedV5 % 128u)) % 128u;
    struct GlobalSettingsV5 {
        char initMarker[4];
        unsigned char version;
        WifiSettings wifi;
        MqttSettingsV5 mqtt;
        ZigbeeSettings zigbee;
        uint8_t alignPad[kSettingsAlignPadV5];
        uint8_t reserved[256];
    };

    GlobalSettingsV5 legacySettings;
    memset(&legacySettings, 0, sizeof(legacySettings));
    uint8_t *legacyBytes = (uint8_t *)&legacySettings;
    for (size_t i = 0; i < sizeof(GlobalSettingsV5); i++) {
        legacyBytes[i] = EEPROM.read(i);
    }

    memset(&settings, 0, sizeof(settings));
    memcpy(settings.initMarker, legacySettings.initMarker, sizeof(settings.initMarker));
    settings.version = GLOBAL_CURRENT_SETTINGS_VERSION;
    settings.wifi = legacySettings.wifi;
    strncpy(settings.mqtt.server, legacySettings.mqtt.server, sizeof(settings.mqtt.server) - 1);
    settings.mqtt.port = legacySettings.mqtt.port;
    settings.mqtt.reconnectIntervalMs = legacySettings.mqtt.reconnectIntervalMs;
    settings.mqtt.clientTimeoutMs = legacySettings.mqtt.clientTimeoutMs;
    settings.mqtt.serverType = legacySettings.mqtt.serverType;
    strncpy(settings.mqtt.username, legacySettings.mqtt.username, sizeof(settings.mqtt.username) - 1);
    strncpy(settings.mqtt.password, legacySettings.mqtt.password, sizeof(settings.mqtt.password) - 1);
    strncpy(settings.mqtt.clientId, legacySettings.mqtt.clientId, sizeof(settings.mqtt.clientId) - 1);
    strncpy(settings.mqtt.baseTopic, legacySettings.mqtt.baseTopic, sizeof(settings.mqtt.baseTopic) - 1);
    settings.mqtt.serverBornTopic[0] = '\0';
    settings.mqtt.bornIntervalMin = DEFAULT_MQTT_BORN_INTERVAL_MIN;
    settings.zigbee = legacySettings.zigbee;
    applyEmailDefaults();
    memset(settings.alignPad, 0, sizeof(settings.alignPad));
    memcpy(settings.reserved, legacySettings.reserved, sizeof(settings.reserved));
    LOGGER.info("Settings upgraded from version 5; born topic defaults applied");
}

void SettingsManager::upgradeMainFromVersion6() {
    struct SettingsMainCoreV6 {
        char initMarker[4];
        unsigned char version;
        WifiSettings wifi;
        MqttSettings mqtt;
        ZigbeeSettings zigbee;
    };
    constexpr size_t kSettingsMainUsedV6 =
        offsetof(SettingsMainCoreV6, zigbee) + sizeof(ZigbeeSettings);
    constexpr size_t kSettingsAlignPadV6 = (128u - (kSettingsMainUsedV6 % 128u)) % 128u;
    struct GlobalSettingsV6 {
        char initMarker[4];
        unsigned char version;
        WifiSettings wifi;
        MqttSettings mqtt;
        ZigbeeSettings zigbee;
        uint8_t alignPad[kSettingsAlignPadV6];
        uint8_t reserved[256];
    };

    GlobalSettingsV6 legacySettings;
    memset(&legacySettings, 0, sizeof(legacySettings));
    uint8_t *legacyBytes = (uint8_t *)&legacySettings;
    for (size_t i = 0; i < sizeof(GlobalSettingsV6); i++) {
        legacyBytes[i] = EEPROM.read(i);
    }

    memset(&settings, 0, sizeof(settings));
    memcpy(settings.initMarker, legacySettings.initMarker, sizeof(settings.initMarker));
    settings.version = GLOBAL_CURRENT_SETTINGS_VERSION;
    settings.wifi = legacySettings.wifi;
    settings.mqtt = legacySettings.mqtt;
    settings.zigbee = legacySettings.zigbee;
    applyEmailDefaults();
    memset(settings.alignPad, 0, sizeof(settings.alignPad));
    memcpy(settings.reserved, legacySettings.reserved, sizeof(settings.reserved));
    LOGGER.info("Settings upgraded from version 6; email defaults applied");
}

void SettingsManager::upgradeMainFromVersion7() {
    struct EmailSettingsV7 {
        char host[64];
        int port;
        EmailEncryptionMode encryption;
        bool authEnabled;
        char username[64];
        char password[64];
        char fromAddress[64];
        char fromName[64];
        char replyTo[64];
        char ehloHostname[64];
        int connectTimeoutMs;
        int sendTimeoutMs;
    };
    struct SettingsMainCoreV7 {
        char initMarker[4];
        unsigned char version;
        WifiSettings wifi;
        MqttSettings mqtt;
        ZigbeeSettings zigbee;
        EmailSettingsV7 email;
    };
    constexpr size_t kSettingsMainUsedV7 =
        offsetof(SettingsMainCoreV7, email) + sizeof(EmailSettingsV7);
    constexpr size_t kSettingsAlignPadV7 = (128u - (kSettingsMainUsedV7 % 128u)) % 128u;
    struct GlobalSettingsV7 {
        char initMarker[4];
        unsigned char version;
        WifiSettings wifi;
        MqttSettings mqtt;
        ZigbeeSettings zigbee;
        EmailSettingsV7 email;
        uint8_t alignPad[kSettingsAlignPadV7];
        uint8_t reserved[256];
    };

    GlobalSettingsV7 legacySettings;
    memset(&legacySettings, 0, sizeof(legacySettings));
    uint8_t *legacyBytes = (uint8_t *)&legacySettings;
    for (size_t i = 0; i < sizeof(GlobalSettingsV7); i++) {
        legacyBytes[i] = EEPROM.read(i);
    }

    memset(&settings, 0, sizeof(settings));
    memcpy(settings.initMarker, legacySettings.initMarker, sizeof(settings.initMarker));
    settings.version = GLOBAL_CURRENT_SETTINGS_VERSION;
    settings.wifi = legacySettings.wifi;
    settings.mqtt = legacySettings.mqtt;
    settings.zigbee = legacySettings.zigbee;
    memset(&settings.email, 0, sizeof(settings.email));
    strncpy(settings.email.host, legacySettings.email.host, sizeof(settings.email.host) - 1);
    settings.email.port = legacySettings.email.port;
    settings.email.encryption = legacySettings.email.encryption;
    settings.email.authEnabled = legacySettings.email.authEnabled;
    strncpy(settings.email.username, legacySettings.email.username, sizeof(settings.email.username) - 1);
    strncpy(settings.email.password, legacySettings.email.password, sizeof(settings.email.password) - 1);
    strncpy(
        settings.email.fromAddress,
        legacySettings.email.fromAddress,
        sizeof(settings.email.fromAddress) - 1
    );
    strncpy(settings.email.fromName, legacySettings.email.fromName, sizeof(settings.email.fromName) - 1);
    strncpy(settings.email.replyTo, legacySettings.email.replyTo, sizeof(settings.email.replyTo) - 1);
    strncpy(
        settings.email.ehloHostname,
        legacySettings.email.ehloHostname,
        sizeof(settings.email.ehloHostname) - 1
    );
    settings.email.connectTimeoutMs = legacySettings.email.connectTimeoutMs;
    settings.email.sendTimeoutMs = legacySettings.email.sendTimeoutMs;
    settings.email.checkAccountIntervalMin = DEFAULT_EMAIL_CHECK_ACCOUNT_INTERVAL_MIN;
    memset(settings.alignPad, 0, sizeof(settings.alignPad));
    memcpy(settings.reserved, legacySettings.reserved, sizeof(settings.reserved));
    LOGGER.info("Settings upgraded from version 7; email check interval default applied");
}

bool SettingsManager::mainEqualsCommitted() const {
    return memcmp(&settings, &committedMain, sizeof(settings)) == 0;
}

void SettingsManager::resetWiFi() {
    strncpy(settings.wifi.bssid, WIFI_DEFAULT_BSSID, sizeof(settings.wifi.bssid) - 1);
    strncpy(settings.wifi.password, WIFI_DEFAULT_PASSWORD, sizeof(settings.wifi.password) - 1);
    strncpy(settings.wifi.deviceName, WIFI_DEFAULT_DEVICE_NAME, sizeof(settings.wifi.deviceName) - 1);
    strncpy(settings.wifi.apIp, WIFI_DEFAULT_AP_IP, sizeof(settings.wifi.apIp) - 1);
    settings.wifi.mode = WifiSettingsModeAp;
    settings.wifi.otgEnabled = false;
}

void SettingsManager::clampMqttClientTimeout(int &timeoutMs) {
    if (timeoutMs < MQTT_CLIENT_TIMEOUT_MS_MIN || timeoutMs > MQTT_CLIENT_TIMEOUT_MS_MAX) {
        timeoutMs = DEFAULT_MQTT_CLIENT_TIMEOUT_MS;
    }
}

uint32_t SettingsManager::clampSpiSpeedHz(uint32_t speedHz) {
    if (speedHz < SPI_SPEED_HZ_MIN || speedHz > SPI_SPEED_HZ_MAX) {
        return DEFAULT_SPI_SPEED_HZ;
    }
    return speedHz;
}

uint32_t SettingsManager::clampRfUpdateSpiSpeedHz(uint32_t speedHz) {
    if (speedHz == SPI_SPEED_HZ_100K
        || speedHz == SPI_SPEED_HZ_200K
        || speedHz == SPI_SPEED_HZ_500K
        || speedHz == SPI_SPEED_HZ_1M
        || speedHz == SPI_SPEED_HZ_2M) {
        return speedHz;
    }
    return DEFAULT_RF_UPDATE_SPI_SPEED_HZ;
}

uint8_t SettingsManager::clampLedBrightnessPercent(uint8_t percent) {
    if (percent < LED_BRIGHTNESS_PERCENT_MIN || percent > LED_BRIGHTNESS_PERCENT_MAX) {
        return DEFAULT_LED_BRIGHTNESS_PERCENT;
    }
    return percent;
}

uint32_t SettingsManager::spiSpeedHz() const {
    uint32_t speedHz = 0;
    memcpy(&speedHz, settings.reserved, sizeof(speedHz));
    return clampSpiSpeedHz(speedHz);
}

void SettingsManager::setSpiSpeedHz(uint32_t speedHz) {
    const uint32_t clamped = clampSpiSpeedHz(speedHz);
    memcpy(settings.reserved, &clamped, sizeof(clamped));
}

uint32_t SettingsManager::rfUpdateSpiSpeedHz() const {
    uint32_t speedHz = 0;
    memcpy(
        &speedHz,
        settings.reserved + RF_UPDATE_SPI_SPEED_HZ_RESERVED_OFFSET,
        sizeof(speedHz)
    );
    if (speedHz == 0) {
        return DEFAULT_RF_UPDATE_SPI_SPEED_HZ;
    }
    return clampRfUpdateSpiSpeedHz(speedHz);
}

void SettingsManager::setRfUpdateSpiSpeedHz(uint32_t speedHz) {
    const uint32_t clamped = clampRfUpdateSpiSpeedHz(speedHz);
    memcpy(
        settings.reserved + RF_UPDATE_SPI_SPEED_HZ_RESERVED_OFFSET,
        &clamped,
        sizeof(clamped)
    );
}

uint8_t SettingsManager::clampHistoryMaxStoreDays(uint8_t days) {
    if (days < HISTORY_MAX_STORE_DAYS_MIN) {
        return HISTORY_MAX_STORE_DAYS_MIN;
    }
    if (days > HISTORY_MAX_STORE_DAYS_MAX) {
        return HISTORY_MAX_STORE_DAYS_MAX;
    }
    return days;
}

uint8_t SettingsManager::clampHistorySweepIntervalMin(uint8_t minutes) {
    if (minutes < HISTORY_SWEEP_INTERVAL_MIN_MIN) {
        return HISTORY_SWEEP_INTERVAL_MIN_MIN;
    }
    if (minutes > HISTORY_SWEEP_INTERVAL_MIN_MAX) {
        return HISTORY_SWEEP_INTERVAL_MIN_MAX;
    }
    return minutes;
}

bool SettingsManager::isValidHistoryEntrySize(uint16_t entrySize) {
    return entrySize == 128 || entrySize == 256 || entrySize == 384 || entrySize == 512
        || entrySize == 768 || entrySize == 1024 || entrySize == 1536 || entrySize == 2048;
}

uint8_t SettingsManager::historyMaxStoreDays() const {
    const uint8_t stored = settings.reserved[HISTORY_MAX_STORE_DAYS_RESERVED_OFFSET];
    if (stored == 0) {
        return DEFAULT_HISTORY_MAX_STORE_DAYS;
    }
    return clampHistoryMaxStoreDays(stored);
}

void SettingsManager::setHistoryMaxStoreDays(uint8_t days) {
    settings.reserved[HISTORY_MAX_STORE_DAYS_RESERVED_OFFSET] = clampHistoryMaxStoreDays(days);
}

uint8_t SettingsManager::historySweepIntervalMin() const {
    const uint8_t stored = settings.reserved[HISTORY_SWEEP_INTERVAL_MIN_RESERVED_OFFSET];
    if (stored == 0) {
        return DEFAULT_HISTORY_SWEEP_INTERVAL_MIN;
    }
    return clampHistorySweepIntervalMin(stored);
}

void SettingsManager::setHistorySweepIntervalMin(uint8_t minutes) {
    settings.reserved[HISTORY_SWEEP_INTERVAL_MIN_RESERVED_OFFSET] =
        clampHistorySweepIntervalMin(minutes);
}

uint16_t SettingsManager::historyMaxSizeKiB() const {
    uint16_t sizeKiB = 0;
    memcpy(&sizeKiB, settings.reserved + HISTORY_MAX_SIZE_KIB_RESERVED_OFFSET, sizeof(sizeKiB));
    // 0 and erased-EEPROM 0xFFFF both mean unset.
    if (sizeKiB == 0 || sizeKiB == 0xFFFF) {
        return DEFAULT_HISTORY_MAX_SIZE_KIB;
    }
    if (sizeKiB < HISTORY_MAX_SIZE_KIB_MIN) {
        return HISTORY_MAX_SIZE_KIB_MIN;
    }
    if (sizeKiB > HISTORY_MAX_SIZE_KIB_MAX) {
        return HISTORY_MAX_SIZE_KIB_MAX;
    }
    return sizeKiB;
}

void SettingsManager::setHistoryMaxSizeKiB(uint16_t sizeKiB) {
    if (sizeKiB == 0) {
        sizeKiB = DEFAULT_HISTORY_MAX_SIZE_KIB;
    }
    if (sizeKiB < HISTORY_MAX_SIZE_KIB_MIN) {
        sizeKiB = HISTORY_MAX_SIZE_KIB_MIN;
    }
    if (sizeKiB > HISTORY_MAX_SIZE_KIB_MAX) {
        sizeKiB = HISTORY_MAX_SIZE_KIB_MAX;
    }
    memcpy(settings.reserved + HISTORY_MAX_SIZE_KIB_RESERVED_OFFSET, &sizeKiB, sizeof(sizeKiB));
#if !defined(BOARD_HOST_P4)
    if (sizeKiB > HISTORY_FLASH_PERSIST_MAX_KIB) {
        settings.reserved[HISTORY_FLASH_PERSIST_RESERVED_OFFSET] = HISTORY_FLASH_PERSIST_OFF;
    }
#endif
}

uint16_t SettingsManager::historyEntrySize() const {
    uint16_t entrySize = 0;
    memcpy(&entrySize, settings.reserved + HISTORY_ENTRY_SIZE_RESERVED_OFFSET, sizeof(entrySize));
    if (!isValidHistoryEntrySize(entrySize)) {
        return DEFAULT_HISTORY_ENTRY_SIZE;
    }
    return entrySize;
}

void SettingsManager::setHistoryEntrySize(uint16_t entrySize) {
    if (!isValidHistoryEntrySize(entrySize)) {
        entrySize = DEFAULT_HISTORY_ENTRY_SIZE;
    }
    memcpy(settings.reserved + HISTORY_ENTRY_SIZE_RESERVED_OFFSET, &entrySize, sizeof(entrySize));
}

uint16_t SettingsManager::clampHistorySdBackupIntervalMin(uint16_t minutes) {
    if (minutes < HISTORY_SD_BACKUP_INTERVAL_MIN_MIN) {
        return HISTORY_SD_BACKUP_INTERVAL_MIN_MIN;
    }
    if (minutes > HISTORY_SD_BACKUP_INTERVAL_MIN_MAX) {
        return HISTORY_SD_BACKUP_INTERVAL_MIN_MAX;
    }
    return minutes;
}

uint16_t SettingsManager::historySdBackupIntervalMin() const {
    uint16_t minutes = 0;
    memcpy(&minutes, settings.reserved + HISTORY_SD_BACKUP_INTERVAL_MIN_RESERVED_OFFSET, sizeof(minutes));
    if (minutes == 0 || minutes == 0xFFFFu) {
        return DEFAULT_HISTORY_SD_BACKUP_INTERVAL_MIN;
    }
    return clampHistorySdBackupIntervalMin(minutes);
}

void SettingsManager::setHistorySdBackupIntervalMin(uint16_t minutes) {
    minutes = clampHistorySdBackupIntervalMin(minutes);
    memcpy(
        settings.reserved + HISTORY_SD_BACKUP_INTERVAL_MIN_RESERVED_OFFSET,
        &minutes,
        sizeof(minutes)
    );
}

bool SettingsManager::historyPersistFlash() const {
    if (historyMaxSizeKiB() > HISTORY_FLASH_PERSIST_MAX_KIB) {
        return false;
    }
    const uint8_t stored = settings.reserved[HISTORY_FLASH_PERSIST_RESERVED_OFFSET];
    if (stored == HISTORY_FLASH_PERSIST_OFF) {
        return false;
    }
    if (stored == HISTORY_FLASH_PERSIST_ON) {
        return true;
    }
    return true;
}

void SettingsManager::setHistoryPersistFlash(bool enabled) {
    if (historyMaxSizeKiB() > HISTORY_FLASH_PERSIST_MAX_KIB) {
        settings.reserved[HISTORY_FLASH_PERSIST_RESERVED_OFFSET] = HISTORY_FLASH_PERSIST_OFF;
        return;
    }
    settings.reserved[HISTORY_FLASH_PERSIST_RESERVED_OFFSET] =
        enabled ? HISTORY_FLASH_PERSIST_ON : HISTORY_FLASH_PERSIST_OFF;
}

uint16_t SettingsManager::clampHistoryFlashBackupIntervalMin(uint16_t minutes) {
    if (minutes < HISTORY_FLASH_BACKUP_INTERVAL_MIN_MIN) {
        return HISTORY_FLASH_BACKUP_INTERVAL_MIN_MIN;
    }
    if (minutes > HISTORY_FLASH_BACKUP_INTERVAL_MIN_MAX) {
        return HISTORY_FLASH_BACKUP_INTERVAL_MIN_MAX;
    }
    return minutes;
}

uint16_t SettingsManager::historyFlashBackupIntervalMin() const {
    uint16_t minutes = 0;
    memcpy(
        &minutes,
        settings.reserved + HISTORY_FLASH_BACKUP_INTERVAL_MIN_RESERVED_OFFSET,
        sizeof(minutes)
    );
    if (minutes == 0 || minutes == 0xFFFFu) {
        return DEFAULT_HISTORY_FLASH_BACKUP_INTERVAL_MIN;
    }
    return clampHistoryFlashBackupIntervalMin(minutes);
}

void SettingsManager::setHistoryFlashBackupIntervalMin(uint16_t minutes) {
    minutes = clampHistoryFlashBackupIntervalMin(minutes);
    memcpy(
        settings.reserved + HISTORY_FLASH_BACKUP_INTERVAL_MIN_RESERVED_OFFSET,
        &minutes,
        sizeof(minutes)
    );
}

bool SettingsManager::reconcileHistoryFlashPersist() {
#if defined(BOARD_HOST_P4)
    return false;
#else
    if (historyMaxSizeKiB() <= HISTORY_FLASH_PERSIST_MAX_KIB) {
        return false;
    }
    if (settings.reserved[HISTORY_FLASH_PERSIST_RESERVED_OFFSET] == HISTORY_FLASH_PERSIST_OFF) {
        return false;
    }
    settings.reserved[HISTORY_FLASH_PERSIST_RESERVED_OFFSET] = HISTORY_FLASH_PERSIST_OFF;
    return true;
#endif
}

uint16_t SettingsManager::clampLowMemoryThresholdKb(uint16_t thresholdKb) {
    if (thresholdKb < LOW_MEMORY_THRESHOLD_KB_MIN) {
        return LOW_MEMORY_THRESHOLD_KB_MIN;
    }
    if (thresholdKb > LOW_MEMORY_THRESHOLD_KB_MAX) {
        return LOW_MEMORY_THRESHOLD_KB_MAX;
    }
    return thresholdKb;
}

uint16_t SettingsManager::lowMemoryThresholdKb() const {
    uint16_t thresholdKb = 0;
    memcpy(
        &thresholdKb,
        settings.reserved + LOW_MEMORY_THRESHOLD_KB_RESERVED_OFFSET,
        sizeof(thresholdKb)
    );
    if (thresholdKb == 0 || thresholdKb == 0xFFFFu) {
        return DEFAULT_LOW_MEMORY_THRESHOLD_KB;
    }
    return clampLowMemoryThresholdKb(thresholdKb);
}

void SettingsManager::setLowMemoryThresholdKb(uint16_t thresholdKb) {
    thresholdKb = clampLowMemoryThresholdKb(thresholdKb);
    memcpy(
        settings.reserved + LOW_MEMORY_THRESHOLD_KB_RESERVED_OFFSET,
        &thresholdKb,
        sizeof(thresholdKb)
    );
}

int16_t SettingsManager::clampTimeZoneUtcOffsetMin(int offsetMin) {
    if (offsetMin < TIME_ZONE_UTC_OFFSET_MIN_MIN) {
        offsetMin = TIME_ZONE_UTC_OFFSET_MIN_MIN;
    }
    if (offsetMin > TIME_ZONE_UTC_OFFSET_MIN_MAX) {
        offsetMin = TIME_ZONE_UTC_OFFSET_MIN_MAX;
    }
    const int halfStep = TIME_ZONE_UTC_OFFSET_STEP_MIN / 2;
    const int rounded = offsetMin >= 0
        ? ((offsetMin + halfStep) / TIME_ZONE_UTC_OFFSET_STEP_MIN) * TIME_ZONE_UTC_OFFSET_STEP_MIN
        : ((offsetMin - halfStep) / TIME_ZONE_UTC_OFFSET_STEP_MIN) * TIME_ZONE_UTC_OFFSET_STEP_MIN;
    if (rounded < TIME_ZONE_UTC_OFFSET_MIN_MIN) {
        return (int16_t)TIME_ZONE_UTC_OFFSET_MIN_MIN;
    }
    if (rounded > TIME_ZONE_UTC_OFFSET_MIN_MAX) {
        return (int16_t)TIME_ZONE_UTC_OFFSET_MIN_MAX;
    }
    return (int16_t)rounded;
}

int16_t SettingsManager::timeZoneUtcOffsetMin() const {
    int16_t offsetMin = 0;
    memcpy(
        &offsetMin,
        settings.reserved + TIME_ZONE_UTC_OFFSET_MIN_RESERVED_OFFSET,
        sizeof(offsetMin)
    );
    return clampTimeZoneUtcOffsetMin(offsetMin);
}

void SettingsManager::setTimeZoneUtcOffsetMin(int16_t offsetMin) {
    offsetMin = clampTimeZoneUtcOffsetMin(offsetMin);
    memcpy(
        settings.reserved + TIME_ZONE_UTC_OFFSET_MIN_RESERVED_OFFSET,
        &offsetMin,
        sizeof(offsetMin)
    );
}

uint16_t SettingsManager::clampWsBroadcastRateLimitMs(uint16_t intervalMs) {
    if (intervalMs < WS_BROADCAST_RATE_LIMIT_MS_MIN || intervalMs > WS_BROADCAST_RATE_LIMIT_MS_MAX) {
        return DEFAULT_WS_BROADCAST_RATE_LIMIT_MS;
    }
    return intervalMs;
}

uint16_t SettingsManager::wsBroadcastRateLimitMs() const {
    uint16_t intervalMs = 0;
    memcpy(
        &intervalMs,
        settings.reserved + WS_BROADCAST_RATE_LIMIT_MS_RESERVED_OFFSET,
        sizeof(intervalMs)
    );
    if (intervalMs == 0 || intervalMs == 0xFFFFu) {
        return DEFAULT_WS_BROADCAST_RATE_LIMIT_MS;
    }
    return clampWsBroadcastRateLimitMs(intervalMs);
}

void SettingsManager::setWsBroadcastRateLimitMs(uint16_t intervalMs) {
    intervalMs = clampWsBroadcastRateLimitMs(intervalMs);
    memcpy(
        settings.reserved + WS_BROADCAST_RATE_LIMIT_MS_RESERVED_OFFSET,
        &intervalMs,
        sizeof(intervalMs)
    );
}

uint16_t SettingsManager::clampStatusBroadcastMinIntervalMs(uint16_t intervalMs) {
    if (intervalMs < STATUS_BROADCAST_MIN_INTERVAL_MS_MIN
        || intervalMs > STATUS_BROADCAST_MIN_INTERVAL_MS_MAX) {
        return DEFAULT_STATUS_BROADCAST_MIN_INTERVAL_MS;
    }
    return intervalMs;
}

uint16_t SettingsManager::statusBroadcastMinIntervalMs() const {
    uint16_t intervalMs = 0;
    memcpy(
        &intervalMs,
        settings.reserved + STATUS_BROADCAST_MIN_INTERVAL_MS_RESERVED_OFFSET,
        sizeof(intervalMs)
    );
    if (intervalMs == 0 || intervalMs == 0xFFFFu) {
        return DEFAULT_STATUS_BROADCAST_MIN_INTERVAL_MS;
    }
    return clampStatusBroadcastMinIntervalMs(intervalMs);
}

void SettingsManager::setStatusBroadcastMinIntervalMs(uint16_t intervalMs) {
    intervalMs = clampStatusBroadcastMinIntervalMs(intervalMs);
    memcpy(
        settings.reserved + STATUS_BROADCAST_MIN_INTERVAL_MS_RESERVED_OFFSET,
        &intervalMs,
        sizeof(intervalMs)
    );
}

uint8_t SettingsManager::blueLedBrightness() const {
    const uint8_t stored = settings.reserved[LED_BLUE_BRIGHTNESS_RESERVED_OFFSET];
    if (stored == 0) {
        return DEFAULT_LED_BRIGHTNESS_PERCENT;
    }
    return clampLedBrightnessPercent(stored);
}

uint8_t SettingsManager::greenLedBrightness() const {
    const uint8_t stored = settings.reserved[LED_GREEN_BRIGHTNESS_RESERVED_OFFSET];
    if (stored == 0) {
        return DEFAULT_LED_BRIGHTNESS_PERCENT;
    }
    return clampLedBrightnessPercent(stored);
}

void SettingsManager::setLedBrightness(uint8_t bluePercent, uint8_t greenPercent) {
    settings.reserved[LED_BLUE_BRIGHTNESS_RESERVED_OFFSET] = clampLedBrightnessPercent(bluePercent);
    settings.reserved[LED_GREEN_BRIGHTNESS_RESERVED_OFFSET] = clampLedBrightnessPercent(greenPercent);
}

uint8_t SettingsManager::uiTheme() const {
    const uint8_t themeId = settings.reserved[UI_THEME_RESERVED_OFFSET];
    if (themeId != UI_THEME_DARK) {
        return UI_THEME_LIGHT;
    }
    return UI_THEME_DARK;
}

void SettingsManager::setUiTheme(uint8_t themeId) {
    settings.reserved[UI_THEME_RESERVED_OFFSET] = themeId == UI_THEME_DARK ? UI_THEME_DARK : UI_THEME_LIGHT;
}

const char *SettingsManager::uiThemeJsonId(uint8_t themeId) {
    return themeId == UI_THEME_DARK ? "dark" : "light";
}

uint8_t SettingsManager::uiThemeFromJsonId(const char *themeId) {
    if (themeId != nullptr && strcmp(themeId, "dark") == 0) {
        return UI_THEME_DARK;
    }
    return UI_THEME_LIGHT;
}

void SettingsManager::clampZigbeeChannel(uint8_t &channel) {
    if (channel < 11 || channel > 26) {
        channel = DEFAULT_ZIGBEE_CHANNEL;
    }
}

void SettingsManager::readSettings(GlobalSettings *destination) {
    uint8_t *buffer = (uint8_t *)destination;
    LOGGER.info("Loading " + String((int)sizeof(GlobalSettings)) + " main bytes");
    for (size_t i = 0; i < sizeof(GlobalSettings); i++) {
        buffer[i] = EEPROM.read(i);
    }
}

void SettingsManager::readSettings() {
    readSettings(&settings);
}

void SettingsManager::createEmptyDeviceFile() {
}

void SettingsManager::parseDevicesJson(const String &json) {
    topicMap.replaceFromJson(json);
}

void SettingsManager::loadDeviceFile() {
    topicMap.clearAll();
    if (!topicMap.loadFromFile(DEVICES_STORE_PATH)) {
        LOGGER.info("Host device list file missing; waiting for slave pull");
        return;
    }
    LOGGER.info("Host device list loaded " + String(topicMap.usedCount()) + " device(s)");
}

PsramJsonBuffer SettingsManager::devicesJsonFile() {
    return topicMap.listJson();
}

bool SettingsManager::saveDevicesJson() {
    if (!topicMap.saveToFile(DEVICES_STORE_PATH)) {
        LOGGER.error("Host device list write failed");
        return false;
    }
    LOGGER.info("Host device list saved " + String(topicMap.usedCount()) + " device(s)");
    return true;
}

void SettingsManager::writeEepromDirty(
    const uint8_t *nextImage,
    const uint8_t *previousImage,
    size_t length
) {
    for (size_t addr = 0; addr < length; addr++) {
        if (nextImage[addr] != previousImage[addr]) {
            EEPROM.write(addr, nextImage[addr]);
        }
    }
}

void SettingsManager::requestRestart() {
    pendingRestart = true;
    restartRequestedMs = millis();
    LOGGER.warning("Restart scheduled");
}

void SettingsManager::setPreRestartHandler(void (*handler)()) {
    preRestartHandler = handler;
}

void SettingsManager::saveMain(bool restart) {
    LOGGER.info("Saving main settings...");
    writeEepromDirty((const uint8_t *)&settings, (const uint8_t *)&committedMain, sizeof(settings));
    EEPROM.commit();
    memcpy(&committedMain, &settings, sizeof(settings));
    if (restart) {
        requestRestart();
    }
}

void SettingsManager::saveSetting(bool restart) {
    saveMain(restart);
}

bool SettingsManager::saveDeviceSlot(int slotIndex) {
    if (slotIndex < 0 || slotIndex >= DEVICE_MAP_SLOTS) {
        return false;
    }
    return saveDevicesJson();
}

bool SettingsManager::handlePendingRestart(unsigned long delayMs) {
    if (!pendingRestart) {
        return false;
    }
    if ((millis() - restartRequestedMs) < delayMs) {
        return false;
    }
    LOGGER.warning("RESTARTING...");
    if (preRestartHandler != nullptr) {
        preRestartHandler();
    }
    WiFi.persistent(false);
    WiFi.disconnect(false, false, 2000);
    delay(150);
    WiFi.mode(WIFI_OFF);
    delay(400);
    ESP.restart();
    return true;
}

GlobalSettings *SettingsManager::getSettings() {
    return &settings;
}

DeviceTopicMap *SettingsManager::deviceMap() {
    return &topicMap;
}

void SettingsManager::logSettings() {
    LOGGER.info("----- SETTINGS ----");
    LOGGER.info("  wifi bssid: " + String(settings.wifi.bssid));
    LOGGER.info("  deviceName: " + String(settings.wifi.deviceName));
    LOGGER.info(
        String("  MODE ") + (settings.wifi.mode == WifiSettingsModeSta ? "STA" : "AP")
    );
    LOGGER.info("  OTG_ENABLED: " + String(settings.wifi.otgEnabled ? "true" : "false"));
    LOGGER.info("  AP IP: " + String(settings.wifi.apIp));
    LOGGER.info("  mqtt serverType: " + String(mqttServerTypeName(settings.mqtt.serverType)));
    LOGGER.info("  mqtt server: " + String(settings.mqtt.server) + ":" + String(settings.mqtt.port));
    LOGGER.info("  mqtt base: " + String(settings.mqtt.baseTopic));
    LOGGER.info("  mqtt born topic: " + String(settings.mqtt.serverBornTopic));
    LOGGER.info("  mqtt born interval min: " + String(settings.mqtt.bornIntervalMin));
    LOGGER.info("  zigbee channel: " + String(settings.zigbee.channel));
    LOGGER.info("  zigbee permitJoinOnBootSec: " + String(settings.zigbee.permitJoinOnBootSec));
    LOGGER.info(
        "  email host: " + String(settings.email.host) + ":" + String(settings.email.port)
        + " configured=" + String(isEmailConfigured(settings.email) ? "yes" : "no")
    );
    LOGGER.info("  devices used: " + String(topicMap.usedCount()) + "/" + String(DEVICE_MAP_SLOTS));
    LOGGER.info("  spi speed Hz: " + String((unsigned long)spiSpeedHz()));
    LOGGER.info("  rf update spi speed Hz: " + String((unsigned long)rfUpdateSpiSpeedHz()));
    LOGGER.info(
        "  led brightness blue/green: " + String(blueLedBrightness()) + "/" + String(greenLedBrightness())
    );
}
