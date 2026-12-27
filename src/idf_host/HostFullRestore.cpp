#include "HostProductApi.h"

#if defined(BOARD_ROLE_HOST)

#include "AutomationStore.h"
#include "CameraStore.h"
#include "ConsoleStore.h"
#include "Defines.h"
#include "GlobalSettings.h"
#include "DeviceTopicMap.h"
#include "FullBackup.h"
#include "HistoryStore.h"
#include "HostAuth.h"
#include "HostDeviceCommand.h"
#include "HostInterconnectMain.h"
#include "HostMqttProduct.h"
#include "HostHttpServer.h"
#include "HostServices.h"
#include "InterconnectStore.h"
#include "EmailSender.h"
#include "JsonField.h"
#include "Logger.h"
#include "PsramJsonBuffer.h"
#include "RouterInterconnect.h"
#include "SceneStore.h"
#include "SettingsManager.h"
#include "StoreZip.h"
#include "UserStore.h"
#include "WiFi.h"
#include "ZigbeeSpiProxy.h"

#include "esp_heap_caps.h"
#include "esp_http_server.h"

#include <stdlib.h>
#include <string.h>

static void configTime(long gmtOffset_sec, int daylightOffset_sec, const char *server1, const char *server2 = nullptr) {
    (void)daylightOffset_sec;
    (void)server1;
    (void)server2;
    // SNTP bring-up matches Arduino configTime; IDF host already starts SNTP from Wi-Fi path.
    setenv("TZ", "UTC", 1);
    char tz[32];
    const long hours = gmtOffset_sec / 3600L;
    const long mins = (gmtOffset_sec % 3600L) / 60L;
    if (mins == 0) {
        snprintf(tz, sizeof(tz), "UTC%+ld", -hours);
    } else {
        snprintf(tz, sizeof(tz), "UTC%+ld:%02ld", -hours, labs(mins));
    }
    setenv("TZ", tz, 1);
    tzset();
}


static esp_err_t sendText(httpd_req_t *request, const char *status, const char *type, const char *body) {
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, type);
    return httpd_resp_send(request, body, HTTPD_RESP_USE_STRLEN);
}

static bool readBodyPsram(httpd_req_t *request, PsramJsonBuffer *out) {
    out->clear();
    out->requireExternalMemory();
    const size_t total = request->content_len;
    if (total == 0) {
        return true;
    }
    if (!out->reserve(total + 1)) {
        sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
        return false;
    }
    size_t received = 0;
    uint8_t *chunk = (uint8_t *)heap_caps_malloc(16 * 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (chunk == nullptr) {
        chunk = (uint8_t *)malloc(16 * 1024);
    }
    if (chunk == nullptr) {
        sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
        return false;
    }
    constexpr size_t kChunkCap = 16 * 1024;
    while (received < total) {
        const size_t want = (total - received) < kChunkCap ? (total - received) : kChunkCap;
        const int got = httpd_req_recv(request, (char *)chunk, want);
        if (got <= 0) {
            free(chunk);
            sendText(request, "400 Bad Request", "text/plain", "Bad body");
            return false;
        }
        if (!out->appendBytes(chunk, (size_t)got)) {
            free(chunk);
            sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
            return false;
        }
        received += (size_t)got;
    }
    free(chunk);
    return true;
}

static bool queryParam(httpd_req_t *request, const char *key, String &out) {
    out = "";
    char value[256];
    if (!hostHttpQueryParam(request, key, value, sizeof(value))) {
        return false;
    }
    out = value;
    return true;
}

static bool queryFlagTrue(httpd_req_t *request, const char *name, bool defaultValue) {
    String value;
    if (!queryParam(request, name, value)) {
        return defaultValue;
    }
    if (value == "0" || value.equalsIgnoreCase("false") || value.equalsIgnoreCase("off")) {
        return false;
    }
    if (value == "1" || value.equalsIgnoreCase("true") || value.equalsIgnoreCase("on")) {
        return true;
    }
    return defaultValue;
}

static bool requireAdminUser(httpd_req_t *request, const UserRecord **outActor) {
    const size_t cookieLen = httpd_req_get_hdr_value_len(request, "Cookie") + 1;
    if (cookieLen <= 1) {
        sendText(request, "401 Unauthorized", "text/plain", "Unauthorized");
        return false;
    }
    char *cookieHeader = (char *)malloc(cookieLen);
    if (cookieHeader == nullptr) {
        sendText(request, "500 Internal Server Error", "text/plain", "Out of memory");
        return false;
    }
    if (httpd_req_get_hdr_value_str(request, "Cookie", cookieHeader, cookieLen) != ESP_OK) {
        free(cookieHeader);
        sendText(request, "401 Unauthorized", "text/plain", "Unauthorized");
        return false;
    }
    char userName[USER_NAME_MAX] = {};
    bool isAdmin = false;
    const bool ok = hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin);
    free(cookieHeader);
    if (!ok) {
        sendText(request, "401 Unauthorized", "text/plain", "Unauthorized");
        return false;
    }
    UserStore *users = hostProductUserStore();
    const UserRecord *actor = users != nullptr ? users->findByName(userName) : nullptr;
    if (actor == nullptr && isAdmin && users != nullptr) {
        actor = users->findByName("admin");
    }
    if (!(isAdmin || (actor != nullptr && actor->isAdmin))) {
        sendText(request, "403 Forbidden", "text/plain", "Forbidden");
        return false;
    }
    if (outActor != nullptr) {
        *outActor = actor;
    }
    return true;
}

static int clampSignedToRange(int value, int minValue, int maxValue) {
    if (value < minValue) {
        return minValue;
    }
    if (value > maxValue) {
        return maxValue;
    }
    return value;
}

static int nearestHistoryEntrySize(int value) {
    static const int kSizes[] = {256, 512, 1024, 2048, 4096};
    int best = kSizes[0];
    int bestDelta = value > best ? value - best : best - value;
    for (size_t i = 1; i < sizeof(kSizes) / sizeof(kSizes[0]); i++) {
        const int delta = value > kSizes[i] ? value - kSizes[i] : kSizes[i] - value;
        if (delta < bestDelta) {
            best = kSizes[i];
            bestDelta = delta;
        }
    }
    return best;
}

static void logHardwareFieldClamp(const char *field, int requested, int clamped) {
    if (requested != clamped) {
        LOGGER.info(
            String("Hardware clamp ") + field + " " + String(requested) + " -> " + String(clamped)
        );
    }
}



static bool jsonObjectHasKey(const char *json, const char *key) {
    if (json == nullptr || key == nullptr || *key == '\0') {
        return false;
    }
    const size_t keyLen = strlen(key);
    const char *cursor = json;
    while ((cursor = strstr(cursor, key)) != nullptr) {
        if (cursor > json) {
            const char prev = *(cursor - 1);
            if ((prev >= 'a' && prev <= 'z') || (prev >= 'A' && prev <= 'Z')
                || (prev >= '0' && prev <= '9') || prev == '_') {
                cursor += keyLen;
                continue;
            }
        }
        const char *after = cursor + keyLen;
        while (*after == ' ' || *after == '\t') {
            after++;
        }
        // "key"
        if (cursor > json && *(cursor - 1) == '"' && *after == '"') {
            after++;
            while (*after == ' ' || *after == '\t') {
                after++;
            }
            if (*after == ':') {
                return true;
            }
        }
        cursor += keyLen;
    }
    return false;
}

static bool isMainRoleForFullBackup() {
    InterconnectStore *store = hostProductInterconnectStore();
    if (store == nullptr) {
        return true;
    }
    return store->settings().role != InterconnectRoleExtender;
}

static bool applyZigbeeJson(const char *json, String *errorText) {
    SettingsManager *settingsManager = hostProductSettingsManager();
    if (settingsManager == nullptr) {
        if (errorText != nullptr) {
            *errorText = "Settings unavailable";
        }
        return false;
    }
    int channel = DEFAULT_ZIGBEE_CHANNEL;
    int permitJoinOnBootSec = DEFAULT_PERMIT_JOIN_SEC;
    if (!extractJsonInt(json, "channel", channel)
        || !extractJsonInt(json, "permitJoinOnBootSec", permitJoinOnBootSec)) {
        if (errorText != nullptr) {
            *errorText = "Need zigbee channel, permitJoinOnBootSec";
        }
        return false;
    }
    if (channel < 11 || channel > 26) {
        if (errorText != nullptr) {
            *errorText = "channel must be 11-26";
        }
        return false;
    }
    if (permitJoinOnBootSec < 0 || permitJoinOnBootSec > 254) {
        if (errorText != nullptr) {
            *errorText = "permitJoinOnBootSec must be 0-254";
        }
        return false;
    }
    GlobalSettings *settings = settingsManager->getSettings();
    settings->zigbee.channel = (uint8_t)channel;
    settings->zigbee.permitJoinOnBootSec = (uint8_t)permitJoinOnBootSec;
    return true;
}

static bool applyHardwareJson(const char *json, String *errorText) {
    SettingsManager *settingsManager = hostProductSettingsManager();
    if (settingsManager == nullptr) {
        if (errorText != nullptr) {
            *errorText = "Settings unavailable";
        }
        return false;
    }
    HistoryStore *historyStore = hostProductHistoryStore();
    RouterInterconnect *routerInterconnect = hostInterconnectMainRouter();

    (void)errorText;
    int spiSpeedHz = (int)settingsManager->spiSpeedHz();
    if (extractJsonInt(json, "spiSpeedHz", spiSpeedHz)) {
        const uint32_t clamped = SettingsManager::clampSpiSpeedHz((uint32_t)spiSpeedHz);
        logHardwareFieldClamp("spiSpeedHz", spiSpeedHz, (int)clamped);
        settingsManager->setSpiSpeedHz(clamped);
    }
    const uint32_t clamped = settingsManager->spiSpeedHz();
    int rfUpdateSpiSpeedHz = (int)settingsManager->rfUpdateSpiSpeedHz();
    if (extractJsonInt(json, "rfUpdateSpiSpeedHz", rfUpdateSpiSpeedHz)) {
        const uint32_t rfUpdateClamped =
            SettingsManager::clampRfUpdateSpiSpeedHz((uint32_t)rfUpdateSpiSpeedHz);
        logHardwareFieldClamp("rfUpdateSpiSpeedHz", rfUpdateSpiSpeedHz, (int)rfUpdateClamped);
        settingsManager->setRfUpdateSpiSpeedHz(rfUpdateClamped);
    }
    uint8_t bluePercent = settingsManager->blueLedBrightness();
    uint8_t greenPercent = settingsManager->greenLedBrightness();
    int blueLedBrightness = bluePercent;
    int greenLedBrightness = greenPercent;
    if (extractJsonInt(json, "blueLedBrightness", blueLedBrightness)) {
        int clampedBlue = blueLedBrightness;
        if (clampedBlue < LED_BRIGHTNESS_PERCENT_MIN || clampedBlue > LED_BRIGHTNESS_PERCENT_MAX) {
            clampedBlue = DEFAULT_LED_BRIGHTNESS_PERCENT;
        }
        logHardwareFieldClamp("blueLedBrightness", blueLedBrightness, clampedBlue);
        bluePercent = (uint8_t)clampedBlue;
    }
    if (extractJsonInt(json, "greenLedBrightness", greenLedBrightness)) {
        int clampedGreen = greenLedBrightness;
        if (clampedGreen < LED_BRIGHTNESS_PERCENT_MIN || clampedGreen > LED_BRIGHTNESS_PERCENT_MAX) {
            clampedGreen = DEFAULT_LED_BRIGHTNESS_PERCENT;
        }
        logHardwareFieldClamp("greenLedBrightness", greenLedBrightness, clampedGreen);
        greenPercent = (uint8_t)clampedGreen;
    }
    int historyMaxStoreDays = settingsManager->historyMaxStoreDays();
    int historySweepIntervalMin = settingsManager->historySweepIntervalMin();
    int historyMaxSizeKiB = settingsManager->historyMaxSizeKiB();
    int historyEntrySize = settingsManager->historyEntrySize();
    if (extractJsonInt(json, "historyMaxStoreDays", historyMaxStoreDays)) {
        const int clampedDays = clampSignedToRange(
            historyMaxStoreDays,
            HISTORY_MAX_STORE_DAYS_MIN,
            HISTORY_MAX_STORE_DAYS_MAX
        );
        logHardwareFieldClamp("historyMaxStoreDays", historyMaxStoreDays, clampedDays);
        settingsManager->setHistoryMaxStoreDays((uint8_t)clampedDays);
    }
    if (extractJsonInt(json, "historySweepIntervalMin", historySweepIntervalMin)) {
        const int clampedSweep = clampSignedToRange(
            historySweepIntervalMin,
            HISTORY_SWEEP_INTERVAL_MIN_MIN,
            HISTORY_SWEEP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp("historySweepIntervalMin", historySweepIntervalMin, clampedSweep);
        settingsManager->setHistorySweepIntervalMin((uint8_t)clampedSweep);
    }
    if (extractJsonInt(json, "historyMaxSizeKiB", historyMaxSizeKiB)) {
        const int clampedSize = clampSignedToRange(
            historyMaxSizeKiB,
            (int)HISTORY_MAX_SIZE_KIB_MIN,
            (int)HISTORY_MAX_SIZE_KIB_MAX
        );
        logHardwareFieldClamp("historyMaxSizeKiB", historyMaxSizeKiB, clampedSize);
        historyMaxSizeKiB = clampedSize;
        settingsManager->setHistoryMaxSizeKiB((uint16_t)clampedSize);
    }
    if (extractJsonInt(json, "historyEntrySize", historyEntrySize)) {
        const int snappedEntry = nearestHistoryEntrySize(historyEntrySize);
        logHardwareFieldClamp("historyEntrySize", historyEntrySize, snappedEntry);
        settingsManager->setHistoryEntrySize((uint16_t)snappedEntry);
    } else if (jsonObjectHasKey(json, "historyEntrySize")) {
        LOGGER.info("Hardware clamp historyEntrySize non-numeric -> 1024");
        settingsManager->setHistoryEntrySize(DEFAULT_HISTORY_ENTRY_SIZE);
    }
    int historySdBackupIntervalMin = settingsManager->historySdBackupIntervalMin();
    if (extractJsonInt(json, "historySdBackupIntervalMin", historySdBackupIntervalMin)) {
        const int clampedSd = clampSignedToRange(
            historySdBackupIntervalMin,
            HISTORY_SD_BACKUP_INTERVAL_MIN_MIN,
            HISTORY_SD_BACKUP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp(
            "historySdBackupIntervalMin",
            historySdBackupIntervalMin,
            clampedSd
        );
        settingsManager->setHistorySdBackupIntervalMin((uint16_t)clampedSd);
    }
#if !defined(BOARD_HOST_P4)
    bool historyPersistFlash = settingsManager->historyPersistFlash();
    if (extractJsonBool(json, "historyPersistFlash", historyPersistFlash)
        || historyMaxSizeKiB > (int)HISTORY_FLASH_PERSIST_MAX_KIB) {
        if (historyMaxSizeKiB > (int)HISTORY_FLASH_PERSIST_MAX_KIB) {
            historyPersistFlash = false;
        }
        settingsManager->setHistoryPersistFlash(historyPersistFlash);
    }
    int historyFlashBackupIntervalMin = settingsManager->historyFlashBackupIntervalMin();
    if (extractJsonInt(json, "historyFlashBackupIntervalMin", historyFlashBackupIntervalMin)) {
        const int clampedFlash = clampSignedToRange(
            historyFlashBackupIntervalMin,
            HISTORY_FLASH_BACKUP_INTERVAL_MIN_MIN,
            HISTORY_FLASH_BACKUP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp(
            "historyFlashBackupIntervalMin",
            historyFlashBackupIntervalMin,
            clampedFlash
        );
        settingsManager->setHistoryFlashBackupIntervalMin((uint16_t)clampedFlash);
    }
#endif
    int lowMemoryThresholdKb = settingsManager->lowMemoryThresholdKb();
    if (extractJsonInt(json, "lowMemoryThresholdKb", lowMemoryThresholdKb)) {
        const int clampedLowMemory = clampSignedToRange(
            lowMemoryThresholdKb,
            LOW_MEMORY_THRESHOLD_KB_MIN,
            LOW_MEMORY_THRESHOLD_KB_MAX
        );
        logHardwareFieldClamp("lowMemoryThresholdKb", lowMemoryThresholdKb, clampedLowMemory);
        settingsManager->setLowMemoryThresholdKb((uint16_t)clampedLowMemory);
    }
    int statusBroadcastMinIntervalMs = settingsManager->statusBroadcastMinIntervalMs();
    if (extractJsonInt(json, "statusBroadcastMinIntervalMs", statusBroadcastMinIntervalMs)) {
        const int clampedStatusInterval = clampSignedToRange(
            statusBroadcastMinIntervalMs,
            STATUS_BROADCAST_MIN_INTERVAL_MS_MIN,
            STATUS_BROADCAST_MIN_INTERVAL_MS_MAX
        );
        logHardwareFieldClamp(
            "statusBroadcastMinIntervalMs",
            statusBroadcastMinIntervalMs,
            clampedStatusInterval
        );
        settingsManager->setStatusBroadcastMinIntervalMs((uint16_t)clampedStatusInterval);
    }
    int timeZoneUtcOffsetMin = settingsManager->timeZoneUtcOffsetMin();
    if (extractJsonInt(json, "timeZoneUtcOffsetMin", timeZoneUtcOffsetMin)) {
        const int16_t clampedTimeZone =
            SettingsManager::clampTimeZoneUtcOffsetMin(timeZoneUtcOffsetMin);
        logHardwareFieldClamp("timeZoneUtcOffsetMin", timeZoneUtcOffsetMin, (int)clampedTimeZone);
        settingsManager->setTimeZoneUtcOffsetMin(clampedTimeZone);
        configTime((long)clampedTimeZone * 60L, 0, "pool.ntp.org", "time.nist.gov");
#if defined(BOARD_ROLE_HOST)
        if (routerInterconnect != nullptr
            && routerInterconnect->store() != nullptr
            && routerInterconnect->store()->settings().role == InterconnectRoleMain) {
            routerInterconnect->pushSharedVariablesToAllPeers();
        }
#endif
    }
    settingsManager->setSpiSpeedHz(clamped);
    settingsManager->setLedBrightness(bluePercent, greenPercent);
    (void)clamped;
#if defined(BOARD_ROLE_HOST)
    if (historyStore != nullptr) {
        historyStore->setRetention(
            settingsManager->historyMaxStoreDays(),
            settingsManager->historySweepIntervalMin()
        );
        historyStore->setSdBackupIntervalMin(settingsManager->historySdBackupIntervalMin());
        historyStore->setFlashPersist(
            settingsManager->historyPersistFlash(),
            settingsManager->historyFlashBackupIntervalMin()
        );
    }
#endif
    return true;
}


static bool applyMqttJson(const char *json, String *errorText) {
    SettingsManager *s_settings = hostProductSettingsManager();
    if (s_settings == nullptr) {
        if (errorText != nullptr) {
            *errorText = "Settings unavailable";
        }
        return false;
    }

    String server;
    String username;
    String password;
    String baseTopic;
    String serverBornTopic;
    String serverTypeText;
    int port = DEFAULT_MQTT_PORT;
    int reconnectIntervalMs = DEFAULT_MQTT_RECONNECT_MS;
    int clientTimeoutMs = DEFAULT_MQTT_CLIENT_TIMEOUT_MS;
    int bornIntervalMin = DEFAULT_MQTT_BORN_INTERVAL_MIN;
    bool enabledLegacy = false;
    MqttServerType serverType = MqttServerTypeDisable;
    const bool haveServerType = extractJsonString(json, "serverType", serverTypeText);
    const bool haveEnabled = extractJsonBool(json, "enabled", enabledLegacy);
    const bool haveServer = extractJsonString(json, "server", server);
    const bool haveBaseTopic = extractJsonString(json, "baseTopic", baseTopic);
    extractJsonString(json, "username", username);
    extractJsonString(json, "password", password);
    extractJsonString(json, "serverBornTopic", serverBornTopic);
    extractJsonInt(json, "port", port);
    extractJsonInt(json, "reconnectIntervalMs", reconnectIntervalMs);
    extractJsonInt(json, "clientTimeoutMs", clientTimeoutMs);
    if (!extractJsonInt(json, "bornIntervalMin", bornIntervalMin)) {
        bornIntervalMin = s_settings->getSettings()->mqtt.bornIntervalMin;
    }
    if (haveServerType) {
        if (!parseMqttServerType(serverTypeText.c_str(), serverType)) {
            if (errorText != nullptr) {
                *errorText = "serverType must be disable, remote, or local";
            }
            return false;
        }
    } else if (haveEnabled) {
        serverType = enabledLegacy ? MqttServerTypeRemote : MqttServerTypeDisable;
    } else {
        if (errorText != nullptr) {
            *errorText = "Need mqtt serverType";
        }
        return false;
    }
    if (!haveBaseTopic) {
        if (errorText != nullptr) {
            *errorText = "Need mqtt baseTopic";
        }
        return false;
    }
    if (serverType != MqttServerTypeLocal && !haveServer) {
        if (errorText != nullptr) {
            *errorText = "Need mqtt server, baseTopic";
        }
        return false;
    }
    if (!haveServer) {
        server = String(s_settings->getSettings()->mqtt.server);
    }
    if (server.length() == 0) {
        server = DEFAULT_MQTT_SERVER;
    }
    if (baseTopic.length() == 0) {
        baseTopic = DEFAULT_MQTT_BASE_TOPIC;
    }
    if (port < 1 || port > 65535) {
        if (errorText != nullptr) {
            *errorText = "port must be 1-65535";
        }
        return false;
    }
    if (reconnectIntervalMs < 500) {
        reconnectIntervalMs = DEFAULT_MQTT_RECONNECT_MS;
    }
    SettingsManager::clampMqttClientTimeout(clientTimeoutMs);
    GlobalSettings *settings = s_settings->getSettings();
    strncpy(settings->mqtt.server, server.c_str(), sizeof(settings->mqtt.server) - 1);
    settings->mqtt.server[sizeof(settings->mqtt.server) - 1] = '\0';
    settings->mqtt.port = port;
    settings->mqtt.reconnectIntervalMs = reconnectIntervalMs;
    settings->mqtt.clientTimeoutMs = clientTimeoutMs;
    settings->mqtt.serverType = serverType;
    strncpy(settings->mqtt.username, username.c_str(), sizeof(settings->mqtt.username) - 1);
    settings->mqtt.username[sizeof(settings->mqtt.username) - 1] = '\0';
    strncpy(settings->mqtt.password, password.c_str(), sizeof(settings->mqtt.password) - 1);
    settings->mqtt.password[sizeof(settings->mqtt.password) - 1] = '\0';
    strncpy(settings->mqtt.baseTopic, baseTopic.c_str(), sizeof(settings->mqtt.baseTopic) - 1);
    settings->mqtt.baseTopic[sizeof(settings->mqtt.baseTopic) - 1] = '\0';
    strncpy(
        settings->mqtt.serverBornTopic,
        serverBornTopic.c_str(),
        sizeof(settings->mqtt.serverBornTopic) - 1
    );
    settings->mqtt.serverBornTopic[sizeof(settings->mqtt.serverBornTopic) - 1] = '\0';
    settings->mqtt.bornIntervalMin = clampBornIntervalMin(bornIntervalMin);
    return true;
}

static bool applyEmailJson(const char *json, String *errorText, bool emptyPasswordMeansKeep) {
    SettingsManager *s_settings = hostProductSettingsManager();
    if (s_settings == nullptr) {
        if (errorText != nullptr) {
            *errorText = "Settings unavailable";
        }
        return false;
    }

    String host;
    String username;
    String password;
    String fromAddress;
    String fromName;
    String replyTo;
    String ehloHostname;
    String encryptionText;
    int port = DEFAULT_EMAIL_SMTP_PORT;
    int connectTimeoutMs = DEFAULT_EMAIL_CONNECT_TIMEOUT_MS;
    int sendTimeoutMs = DEFAULT_EMAIL_SEND_TIMEOUT_MS;
    int checkAccountIntervalMin = DEFAULT_EMAIL_CHECK_ACCOUNT_INTERVAL_MIN;
    bool authEnabled = true;
    EmailEncryptionMode encryption = EmailEncryptionStartTls;

    if (!extractJsonString(json, "host", host)) {
        host = "";
    }
    if (!extractJsonString(json, "fromAddress", fromAddress)) {
        fromAddress = "";
    }
    extractJsonString(json, "username", username);
    const bool havePassword = extractJsonString(json, "password", password);
    extractJsonString(json, "fromName", fromName);
    extractJsonString(json, "replyTo", replyTo);
    extractJsonString(json, "ehloHostname", ehloHostname);
    extractJsonInt(json, "port", port);
    extractJsonInt(json, "connectTimeoutMs", connectTimeoutMs);
    extractJsonInt(json, "sendTimeoutMs", sendTimeoutMs);
    extractJsonInt(json, "checkAccountIntervalMin", checkAccountIntervalMin);
    extractJsonBool(json, "authEnabled", authEnabled);
    if (extractJsonString(json, "encryption", encryptionText)) {
        if (!parseEmailEncryptionMode(encryptionText.c_str(), encryption)) {
            if (errorText != nullptr) {
                *errorText = "encryption must be none, starttls, or ssl";
            }
            return false;
        }
    }
    SettingsManager::clampEmailPort(port);
    SettingsManager::clampEmailTimeoutMs(connectTimeoutMs, DEFAULT_EMAIL_CONNECT_TIMEOUT_MS);
    SettingsManager::clampEmailTimeoutMs(sendTimeoutMs, DEFAULT_EMAIL_SEND_TIMEOUT_MS);
    SettingsManager::clampEmailCheckAccountIntervalMin(checkAccountIntervalMin);

    GlobalSettings *settings = s_settings->getSettings();
    strncpy(settings->email.host, host.c_str(), sizeof(settings->email.host) - 1);
    settings->email.host[sizeof(settings->email.host) - 1] = '\0';
    settings->email.port = port;
    settings->email.encryption = encryption;
    settings->email.authEnabled = authEnabled;
    strncpy(settings->email.username, username.c_str(), sizeof(settings->email.username) - 1);
    settings->email.username[sizeof(settings->email.username) - 1] = '\0';
    if (havePassword
        && password != EMAIL_PASSWORD_UI_MASK
        && !(emptyPasswordMeansKeep && password.length() == 0)) {
        strncpy(settings->email.password, password.c_str(), sizeof(settings->email.password) - 1);
        settings->email.password[sizeof(settings->email.password) - 1] = '\0';
    }
    strncpy(settings->email.fromAddress, fromAddress.c_str(), sizeof(settings->email.fromAddress) - 1);
    settings->email.fromAddress[sizeof(settings->email.fromAddress) - 1] = '\0';
    strncpy(settings->email.fromName, fromName.c_str(), sizeof(settings->email.fromName) - 1);
    settings->email.fromName[sizeof(settings->email.fromName) - 1] = '\0';
    strncpy(settings->email.replyTo, replyTo.c_str(), sizeof(settings->email.replyTo) - 1);
    settings->email.replyTo[sizeof(settings->email.replyTo) - 1] = '\0';
    strncpy(settings->email.ehloHostname, ehloHostname.c_str(), sizeof(settings->email.ehloHostname) - 1);
    settings->email.ehloHostname[sizeof(settings->email.ehloHostname) - 1] = '\0';
    settings->email.connectTimeoutMs = connectTimeoutMs;
    settings->email.sendTimeoutMs = sendTimeoutMs;
    settings->email.checkAccountIntervalMin = checkAccountIntervalMin;
    return true;
}


static bool applyThemeJson(const char *json, UserRecord *user, String *errorText) {
    String themeText;
    if (user == nullptr) {
        if (errorText != nullptr) {
            *errorText = "Need signed-in user";
        }
        return false;
    }
    if (!extractJsonString(json, "theme", themeText)) {
        if (errorText != nullptr) {
            *errorText = "Need ui theme";
        }
        return false;
    }
    themeText.toLowerCase();
    if (themeText != "light" && themeText != "dark") {
        if (errorText != nullptr) {
            *errorText = "theme must be light or dark";
        }
        return false;
    }
    user->theme = UserStore::themeFromJsonId(themeText.c_str());
    hostProductUserStore()->noteRecordChanged(user);
    return true;
}

namespace {
struct FullRestoreBakeContext {
    SceneStore *sceneStore = nullptr;
    bool ok = true;
};

bool fullRestoreWriteBakeVisitor(
    const char *path,
    const uint8_t *data,
    size_t length,
    void *context
) {
    auto *ctx = static_cast<FullRestoreBakeContext *>(context);
    if (ctx == nullptr || ctx->sceneStore == nullptr || path == nullptr) {
        return true;
    }
    const char *planPrefix = "scenes/bakes/";
    const char *customPrefix = "scenes/custom/";
    const char *fileName = nullptr;
    if (strncmp(path, planPrefix, 13) == 0) {
        fileName = path + 13;
    } else if (strncmp(path, customPrefix, 14) == 0) {
        fileName = path + 14;
    } else {
        return true;
    }
    const char *dot = strrchr(fileName, '.');
    if (dot == nullptr) {
        return true;
    }
    if (strcmp(dot, ".jpg") != 0 && strcmp(dot, ".jpeg") != 0 && strcmp(dot, ".png") != 0) {
        return true;
    }
    char sceneId[SCENE_ID_BUF];
    const size_t idLen = (size_t)(dot - fileName);
    if (idLen == 0 || idLen >= sizeof(sceneId)) {
        return true;
    }
    memcpy(sceneId, fileName, idLen);
    sceneId[idLen] = '\0';
    const SceneWriteResult writeResult = ctx->sceneStore->writeBakeJpeg(sceneId, data, length);
    if (writeResult == SceneWriteSdUnavailable) {
        LOGGER.error("Full restore: SD unavailable for custom background " + String(sceneId));
        ctx->ok = false;
        return false;
    }
    if (writeResult != SceneWriteOk) {
        ctx->ok = false;
        return false;
    }
    return true;
}

}  // namespace

esp_err_t hostProductHandleFullRestorePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    const UserRecord *user = nullptr;
    if (!requireAdminUser(request, &user)) {
        return ESP_OK;
    }
    SettingsManager *settingsManager = hostProductSettingsManager();
    UserStore *userStore = hostProductUserStore();
    ConsoleStore *consoleStore = hostProductConsoleStore();
    AutomationStore *automationStore = hostProductAutomationStore();
    CameraStore *cameraStore = hostProductCameraStore();
    SceneStore *sceneStore = hostProductSceneStore();
    HistoryStore *historyStore = hostProductHistoryStore();
    RouterInterconnect *routerInterconnect = hostInterconnectMainRouter();
    if (settingsManager == nullptr || userStore == nullptr || user == nullptr) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Stores unavailable");
    }
    if (!isMainRoleForFullBackup()) {
        return sendText(request, "403 Forbidden", "text/plain", "Full restore is Main-only");
        return ESP_OK;
    }
    if (body.length() == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ZIP body");
        return ESP_OK;
    }

    const bool importWifi = queryFlagTrue(request, "importWifi", true);
    const bool importEmail = queryFlagTrue(request, "importEmail", true);
    const bool importHistory = queryFlagTrue(request, "importHistory", true);
    const bool continueWithoutSecrets = queryFlagTrue(request, "continueWithoutSecrets", false);
    String passphrase;
    {
        const size_t hdrLen = httpd_req_get_hdr_value_len(request, "X-Full-Backup-Passphrase") + 1;
        if (hdrLen > 1) {
            char *hdr = (char *)malloc(hdrLen);
            if (hdr != nullptr) {
                if (httpd_req_get_hdr_value_str(request, "X-Full-Backup-Passphrase", hdr, hdrLen) == ESP_OK) {
                    passphrase = hdr;
                }
                free(hdr);
            }
        }
    }

    StoreZipReader zip;
    if (!zip.open((const uint8_t *)body.c_str(), body.length())) {
        return sendText(request, "400 Bad Request", "text/plain", "Invalid ZIP archive");
        return ESP_OK;
    }
    const uint8_t *settingsBytes = nullptr;
    size_t settingsLen = 0;
    if (!zip.findFile("settings.json", &settingsBytes, &settingsLen)
        || settingsBytes == nullptr
        || settingsLen == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "ZIP missing settings.json");
        return ESP_OK;
    }
    PsramJsonBuffer settingsJson;
    settingsJson.requireExternalMemory();
    if (!settingsJson.appendBytes(settingsBytes, settingsLen)) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
        return ESP_OK;
    }

    char wifiPassword[64];
    char emailPassword[64];
    wifiPassword[0] = '\0';
    emailPassword[0] = '\0';
    bool hadSecrets = false;
    const bool decryptOk = fullBackupDecryptSecrets(
        settingsJson.c_str(),
        passphrase.c_str(),
        wifiPassword,
        sizeof(wifiPassword),
        emailPassword,
        sizeof(emailPassword),
        &hadSecrets
    );
    if (hadSecrets && !decryptOk && !continueWithoutSecrets) {
        return sendText(request, "409 Conflict", "text/plain", "bad_passphrase");
        return ESP_OK;
    }
    const bool applySecrets = hadSecrets && decryptOk;

    // Validate core slices exist before wipe.
    String mqttJson;
    String emailJson;
    String zigbeeJson;
    String hardwareJson;
    String wifiJson;
    String uiJson;
    String interconnectJson;
    PsramJsonBuffer devicesJson;
    PsramJsonBuffer usersJson;
    PsramJsonBuffer consolesJson;
    PsramJsonBuffer automationsJson;
    PsramJsonBuffer camerasJson;
    PsramJsonBuffer scenesJson;
    const bool haveMqtt = extractJsonKeyedSlice(settingsJson.c_str(), "mqtt", '{', mqttJson);
    const bool haveEmail = extractJsonKeyedSlice(settingsJson.c_str(), "email", '{', emailJson);
    const bool haveZigbee = extractJsonKeyedSlice(settingsJson.c_str(), "zigbee", '{', zigbeeJson);
    const bool haveHardware = extractJsonKeyedSlice(settingsJson.c_str(), "hardware", '{', hardwareJson);
    const bool haveWifi = extractJsonKeyedSlice(settingsJson.c_str(), "wifi", '{', wifiJson);
    const bool haveDevices = extractJsonKeyedSlice(settingsJson.c_str(), "devices", '[', devicesJson);
    const bool haveUsers = extractJsonKeyedSlice(settingsJson.c_str(), "users", '[', usersJson);
    const bool haveConsoles = extractJsonKeyedSlice(settingsJson.c_str(), "consoles", '[', consolesJson);
    const bool haveAutomations =
        extractJsonKeyedSlice(settingsJson.c_str(), "automations", '[', automationsJson);
    const bool haveCameras = extractJsonKeyedSlice(settingsJson.c_str(), "cameras", '[', camerasJson);
    const bool haveScenes = extractJsonKeyedSlice(settingsJson.c_str(), "scenes", '[', scenesJson);
    const bool haveUi = extractJsonKeyedSlice(settingsJson.c_str(), "ui", '{', uiJson);
    const bool haveInterconnect =
        extractJsonKeyedSlice(settingsJson.c_str(), "interconnect", '{', interconnectJson);
    if (!devicesJson.ok() || !usersJson.ok() || !consolesJson.ok() || !automationsJson.ok()
        || !camerasJson.ok() || !scenesJson.ok()) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
        return ESP_OK;
    }
    if (!haveUsers) {
        return sendText(request, "400 Bad Request", "text/plain", "Backup missing users");
        return ESP_OK;
    }

    // Capture current device IEEEs so slave publishes deletes after wipe+replace.
    DeviceTopicMap *deviceMap = settingsManager->deviceMap();
    const int previousDeviceCount = deviceMap->usedCount();
    uint8_t (*previousIeees)[8] = nullptr;
    if (previousDeviceCount > 0) {
        previousIeees = (uint8_t (*)[8])malloc((size_t)previousDeviceCount * 8);
        if (previousIeees == nullptr) {
            return sendText(request, "503 Service Unavailable", "text/plain", "Out of memory for device wipe");
            return ESP_OK;
        }
        int copied = 0;
        for (DeviceTopicEntry *entry = deviceMap->first(); entry != nullptr;
             entry = DeviceTopicMap::nextEntry(entry)) {
            if (!entry->used) {
                continue;
            }
            memcpy(previousIeees[copied], entry->ieee, 8);
            copied++;
        }
    }

    // Wipe owned collections before apply.
    if (sceneStore != nullptr) {
        sceneStore->wipeAllIncludingBakes();
    }
    if (cameraStore != nullptr && cameraStore->replaceAllFromJson("[]") != CameraWriteOk) {
        free(previousIeees);
        return sendText(request, "500 Internal Server Error", "text/plain", "Failed to wipe cameras");
        return ESP_OK;
    }
    if (automationStore != nullptr && !automationStore->replaceAllFromJson("[]")) {
        free(previousIeees);
        return sendText(request, "500 Internal Server Error", "text/plain", "Failed to wipe automations");
        return ESP_OK;
    }
    if (consoleStore != nullptr && !consoleStore->replaceAllFromJson("[]")) {
        free(previousIeees);
        return sendText(request, "500 Internal Server Error", "text/plain", "Failed to wipe consoles");
        return ESP_OK;
    }
    deviceMap->clearAll();

    String errorText;
    if (haveMqtt && !applyMqttJson(mqttJson.c_str(), &errorText)) {
        return sendText(request, "400 Bad Request", "text/plain", errorText.c_str());
        return ESP_OK;
    }
    if (importEmail && haveEmail) {
        if (!applyEmailJson(emailJson.c_str(), &errorText, true)) {
            return sendText(request, "400 Bad Request", "text/plain", errorText.c_str());
            return ESP_OK;
        }
        if (applySecrets && emailPassword[0] != '\0') {
            GlobalSettings *settings = settingsManager->getSettings();
            strncpy(settings->email.password, emailPassword, sizeof(settings->email.password) - 1);
            settings->email.password[sizeof(settings->email.password) - 1] = '\0';
        }
    }
    if (haveZigbee && !applyZigbeeJson(zigbeeJson.c_str(), &errorText)) {
        return sendText(request, "400 Bad Request", "text/plain", errorText.c_str());
        return ESP_OK;
    }
    if (haveHardware && !applyHardwareJson(hardwareJson.c_str(), &errorText)) {
        return sendText(request, "400 Bad Request", "text/plain", errorText.c_str());
        return ESP_OK;
    }
    if (importWifi && haveWifi) {
        GlobalSettings *settings = settingsManager->getSettings();
        String bssid;
        String deviceName;
        String apIpText;
        String modeText;
        bool otgEnabled = settings->wifi.otgEnabled;
        extractJsonString(wifiJson.c_str(), "bssid", bssid);
        extractJsonString(wifiJson.c_str(), "deviceName", deviceName);
        extractJsonString(wifiJson.c_str(), "apIp", apIpText);
        extractJsonString(wifiJson.c_str(), "mode", modeText);
        extractJsonBool(wifiJson.c_str(), "otgEnabled", otgEnabled);
        if (bssid.length() == 0) {
            bssid = WIFI_DEFAULT_BSSID;
        }
        if (deviceName.length() > 0) {
            strncpy(settings->wifi.deviceName, deviceName.c_str(), sizeof(settings->wifi.deviceName) - 1);
            settings->wifi.deviceName[sizeof(settings->wifi.deviceName) - 1] = '\0';
        }
        strncpy(settings->wifi.bssid, bssid.c_str(), sizeof(settings->wifi.bssid) - 1);
        settings->wifi.bssid[sizeof(settings->wifi.bssid) - 1] = '\0';
        if (apIpText.length() == 0) {
            apIpText = WIFI_DEFAULT_AP_IP;
        }
        IPAddress apIp;
        if (apIp.fromString(apIpText.c_str())) {
            strncpy(settings->wifi.apIp, apIp.toString().c_str(), sizeof(settings->wifi.apIp) - 1);
            settings->wifi.apIp[sizeof(settings->wifi.apIp) - 1] = '\0';
        }
        modeText.toUpperCase();
        if (modeText == "STA" || modeText == "AP") {
            settings->wifi.mode = modeText == "STA" ? WifiSettingsModeSta : WifiSettingsModeAp;
        }
        settings->wifi.otgEnabled = otgEnabled;
        if (applySecrets && wifiPassword[0] != '\0') {
            strncpy(settings->wifi.password, wifiPassword, sizeof(settings->wifi.password) - 1);
            settings->wifi.password[sizeof(settings->wifi.password) - 1] = '\0';
        }
    }

    char actorName[USER_NAME_MAX];
    strncpy(actorName, user->userName, sizeof(actorName) - 1);
    actorName[sizeof(actorName) - 1] = '\0';
    char removedUserNames[USER_STORE_MAX][USER_NAME_MAX];
    int removedUserCount = 0;
    if (!userStore->replaceFromExportJson(
            usersJson.c_str(),
            removedUserNames,
            &removedUserCount,
            USER_STORE_MAX
        )) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid users list with at least one unlocked admin");
        return ESP_OK;
    }
    ZIGBEE_SPI_PROXY.queueDeletedUserNamesAndPushAll(removedUserNames, removedUserCount);
    if (haveConsoles) {
        if (consoleStore == nullptr || !consoleStore->replaceAllFromJson(consolesJson.c_str())) {
            return sendText(request, "400 Bad Request", "text/plain", "Need a valid consoles list");
            return ESP_OK;
        }
    }
    if (haveAutomations) {
        if (automationStore == nullptr
            || !automationStore->replaceAllFromJson(automationsJson.c_str())) {
            return sendText(request, "400 Bad Request", "text/plain", "Need a valid automations list");
            return ESP_OK;
        }
    }
    if (haveCameras) {
        if (cameraStore == nullptr) {
            return sendText(request, "500 Internal Server Error", "text/plain", "Cameras unavailable");
            return ESP_OK;
        }
        if (cameraStore->replaceAllFromJson(camerasJson.c_str()) != CameraWriteOk) {
            return sendText(request, "400 Bad Request", "text/plain", "Need a valid cameras list");
            return ESP_OK;
        }
    }
    if (haveScenes) {
        if (sceneStore == nullptr) {
            return sendText(request, "500 Internal Server Error", "text/plain", "Scenes unavailable");
            return ESP_OK;
        }
        if (sceneStore->replaceAllFromJson(scenesJson.c_str()) != SceneWriteOk) {
            return sendText(request, "400 Bad Request", "text/plain", "Need a valid scenes list");
            return ESP_OK;
        }
        FullRestoreBakeContext bakeCtx;
        bakeCtx.sceneStore = sceneStore;
        zip.forEach(fullRestoreWriteBakeVisitor, &bakeCtx);
        if (!bakeCtx.ok) {
            return sendText(request, "500 Internal Server Error", "text/plain", "Failed to restore scene bake images");
            return ESP_OK;
        }
    }
    if (haveInterconnect) {
        if (routerInterconnect == nullptr || routerInterconnect->store() == nullptr) {
            return sendText(request, "503 Service Unavailable", "text/plain", "Interconnect unavailable");
            return ESP_OK;
        }
        if (!routerInterconnect->store()->importJson(interconnectJson.c_str(), false)) {
            return sendText(request, "400 Bad Request", "text/plain", "Need a valid interconnect section");
            return ESP_OK;
        }
        routerInterconnect->begin();
    }
    if (haveUi) {
        applyThemeJson(uiJson.c_str(), userStore->findByName(actorName), &errorText);
    }

    if (haveDevices) {
        deviceMap->replaceFromJson(devicesJson.c_str());
    }
    int removedDeviceCount = 0;
    uint8_t (*removedIeees)[8] = nullptr;
    if (previousDeviceCount > 0 && previousIeees != nullptr) {
        removedIeees = (uint8_t (*)[8])malloc((size_t)previousDeviceCount * 8);
        if (removedIeees == nullptr) {
            free(previousIeees);
            return sendText(request, "503 Service Unavailable", "text/plain", "Out of memory for device restore");
            return ESP_OK;
        }
        for (int i = 0; i < previousDeviceCount; i++) {
            if (deviceMap->findByIeee(previousIeees[i]) == nullptr) {
                memcpy(removedIeees[removedDeviceCount], previousIeees[i], 8);
                removedDeviceCount++;
            }
        }
    }
    free(previousIeees);
    hostMqttProductReloadFromSettings();
    settingsManager->saveDevicesJson();
    ZIGBEE_SPI_PROXY.queueDeletedIeeesAndPushAll(removedIeees, removedDeviceCount);
    free(removedIeees);

    if (historyStore != nullptr) {
        const uint16_t maxKiB = settingsManager->historyMaxSizeKiB();
        const uint16_t entrySize = settingsManager->historyEntrySize();
        if (importHistory) {
            const uint8_t *historyBytes = nullptr;
            size_t historyLen = 0;
            if (zip.findFile("history/snapshot.bin", &historyBytes, &historyLen)
                && historyBytes != nullptr
                && historyLen > 0) {
                if (!historyStore->importSnapshotFromHeap(historyBytes, historyLen)) {
                    return sendText(request, "400 Bad Request", "text/plain", "Failed to import history snapshot");
                    return ESP_OK;
                }
                // Persist before the restart delay so a failed preRestart path
                // cannot leave the imported internal DB empty after reboot.
                if (!historyStore->persistSnapshot()) {
                    LOGGER.warning("History snapshot persist after full restore failed");
                }
            } else {
                historyStore->wipeAllSamples(maxKiB, entrySize);
            }
        } else {
            historyStore->wipeAllSamples(maxKiB, entrySize);
        }
    }

    hostHttpBroadcastDevicesReload();
    hostHttpBroadcastConsolesReload();
    if (importEmail && haveEmail) {
        EmailSender *emailSender = hostProductEmailSender();
        if (emailSender != nullptr) {
            emailSender->requestAccountCheck();
        }
    }
    settingsManager->saveMain(true);
    settingsManager->requestRestart();
    return sendText(request, "200 OK", "text/plain", "Restored. Device will restart.");
}


#endif
