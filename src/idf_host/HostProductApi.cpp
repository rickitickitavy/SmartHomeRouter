#include "HostProductApi.h"

#if defined(BOARD_ROLE_HOST)

#include "ActionCommandQueue.h"
#include "AutomationEngine.h"
#include "AutomationStore.h"
#include "CameraStore.h"
#include "ConsoleStore.h"
#include "Defines.h"
#include "EmailSender.h"
#include "FirmwareOta.h"
#include "HistoryStore.h"
#include "HostAuth.h"
#include "HostBootId.h"
#include "HostCrashForensics.h"
#include "HostDeviceCommand.h"
#include "HostDeviceSearch.h"
#include "HostHttpServer.h"
#include "HostInterconnectMain.h"
#include "HostMqttProduct.h"
#include "SdCardStorage.h"
#include "HostServices.h"
#include "HostWallClock.h"
#include "HostWifi.h"
#include "InterChipHost.h"
#include "InterconnectStore.h"
#include "RouterInterconnect.h"
#include "JsonField.h"
#include "LittleFS.h"
#include "Logger.h"
#include "PsramJsonBuffer.h"
#include "SceneStore.h"
#include "SettingsManager.h"
#include "CpuUsageSampler.h"
#include "StatusRgb.h"
#include "UserStore.h"
#include "ZigbeeSpiProxy.h"
#include "esp32-hal-psram.h"

#include "esp_http_server.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "lwip/tcp.h"
#include "lwip/priv/tcp_priv.h"
#include "lwip/tcpip.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <utility>

static const char *kLogTag = "host_product";

static SettingsManager *s_settings = nullptr;
static UserStore *s_users = nullptr;
static ConsoleStore *s_consoles = nullptr;
static AutomationStore *s_automations = nullptr;
static SceneStore *s_scenes = nullptr;
static CameraStore *s_cameras = nullptr;
static InterconnectStore *s_interconnect = nullptr;
static RouterInterconnect *s_routerIc = nullptr;
static HistoryStore *s_history = nullptr;
static EmailSender *s_emailSender = nullptr;
static AutomationEngine *s_automationEngine = nullptr;
static SdCardStorage s_sdCard;
static CpuUsageSampler s_cpuUsage;
ActionCommandQueue actionCommandQueue;
static bool s_hostPreparationLatched = false;

static esp_err_t sendText(httpd_req_t *request, const char *status, const char *type, const char *body) {
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, type);
    return httpd_resp_send(request, body, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t sendJsonBuffer(httpd_req_t *request, const PsramJsonBuffer &json) {
    if (!json.ok()) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_send(request, json.c_str(), json.length());
}

static bool readCookieHeader(httpd_req_t *request, char **outHeader) {
    *outHeader = nullptr;
    const size_t cookieLen = httpd_req_get_hdr_value_len(request, "Cookie") + 1;
    if (cookieLen <= 1) {
        return false;
    }
    char *cookieHeader = static_cast<char *>(malloc(cookieLen));
    if (cookieHeader == nullptr) {
        return false;
    }
    if (httpd_req_get_hdr_value_str(request, "Cookie", cookieHeader, cookieLen) != ESP_OK) {
        free(cookieHeader);
        return false;
    }
    *outHeader = cookieHeader;
    return true;
}

static bool requireSignedIn(
    httpd_req_t *request,
    bool requireAdmin,
    const UserRecord **outActor = nullptr,
    char *userNameOut = nullptr,
    size_t userNameOutSize = 0
) {
    if (outActor != nullptr) {
        *outActor = nullptr;
    }
    char *cookieHeader = nullptr;
    if (!readCookieHeader(request, &cookieHeader)) {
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
    if (requireAdmin && !isAdmin) {
        sendText(request, "403 Forbidden", "text/plain", "Forbidden");
        return false;
    }
    if (userNameOut != nullptr && userNameOutSize > 0) {
        strncpy(userNameOut, userName, userNameOutSize - 1);
        userNameOut[userNameOutSize - 1] = '\0';
    }
    if (outActor != nullptr && s_users != nullptr) {
        *outActor = s_users->findByName(userName);
    }
    return true;
}

static bool requireEditUsers(httpd_req_t *request, const UserRecord **outActor) {
    const UserRecord *actor = nullptr;
    char userName[USER_NAME_MAX] = {};
    bool isAdmin = false;
    char *cookieHeader = nullptr;
    if (!readCookieHeader(request, &cookieHeader)) {
        sendText(request, "401 Unauthorized", "text/plain", "Unauthorized");
        return false;
    }
    const bool ok = hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin);
    free(cookieHeader);
    if (!ok) {
        sendText(request, "401 Unauthorized", "text/plain", "Unauthorized");
        return false;
    }
    if (s_users != nullptr) {
        actor = s_users->findByName(userName);
    }
    if (actor == nullptr && isAdmin && s_users != nullptr) {
        actor = s_users->findByName("admin");
    }
    if (actor == nullptr || (!actor->isAdmin && !actor->editUsers)) {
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
    static const int kAllowed[] = {128, 256, 384, 512, 768, 1024, 1536, 2048};
    int best = kAllowed[0];
    int bestDistance = value - best;
    if (bestDistance < 0) {
        bestDistance = -bestDistance;
    }
    int nearestCount = 1;
    for (size_t index = 1; index < sizeof(kAllowed) / sizeof(kAllowed[0]); index++) {
        int distance = value - kAllowed[index];
        if (distance < 0) {
            distance = -distance;
        }
        if (distance < bestDistance) {
            best = kAllowed[index];
            bestDistance = distance;
            nearestCount = 1;
        } else if (distance == bestDistance) {
            nearestCount++;
        }
    }
    if (nearestCount > 1) {
        return DEFAULT_HISTORY_ENTRY_SIZE;
    }
    return best;
}

static bool jsonObjectHasKey(const char *json, const char *key) {
    if (json == nullptr || key == nullptr) {
        return false;
    }
    char pattern[96];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    return strstr(json, pattern) != nullptr;
}

static void fillUserFromJson(const char *json, UserRecord *user) {
    UserStore::clearUserRecord(user);
    String userName;
    String themeText;
    extractJsonString(json, "userName", userName);
    strncpy(user->userName, userName.c_str(), sizeof(user->userName) - 1);
    extractJsonBool(json, "isAdmin", user->isAdmin);
    extractJsonBool(json, "editDevices", user->editDevices);
    extractJsonBool(json, "addDevices", user->addDevices);
    extractJsonBool(json, "removeDevices", user->removeDevices);
    extractJsonBool(json, "editUsers", user->editUsers);
    extractJsonBool(json, "editConsoles", user->editConsoles);
    extractJsonBool(json, "editScenes", user->editScenes);
    extractJsonBool(json, "monitor", user->monitor);
    extractJsonBool(json, "controlDevices", user->controlDevices);
    extractJsonBool(json, "isBlocked", user->isBlocked);
    extractJsonString(json, "theme", themeText);
    user->theme = UserStore::themeFromJsonId(themeText.c_str());
    UserStore::parseConsoleIdListFromObject(json, &user->consoleIds);
}

static esp_err_t sendUserWriteResult(httpd_req_t *request, UserWriteResult result) {
    if (result == UserWriteOk) {
        hostHttpBroadcastConsolesReload();
        return sendText(request, "200 OK", "text/plain", "Saved");
    }
    if (result == UserWriteForbidden) {
        return sendText(request, "403 Forbidden", "text/plain", "Forbidden");
    }
    if (result == UserWriteLastAdmin) {
        return sendText(request, "403 Forbidden", "text/plain", "At least one unlocked admin must remain");
    }
    if (result == UserWriteNotFound) {
        return sendText(request, "404 Not Found", "text/plain", "User not found");
    }
    if (result == UserWriteDuplicate) {
        return sendText(request, "400 Bad Request", "text/plain", "User already exists");
    }
    if (result == UserWriteFull) {
        return sendText(request, "400 Bad Request", "text/plain", "User table full");
    }
    if (result == UserWriteNeedPassword) {
        return sendText(request, "400 Bad Request", "text/plain", "Need password");
    }
    if (result == UserWriteOutOfMemory) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    return sendText(request, "400 Bad Request", "text/plain", "Bad user name");
}

static bool applyMqttJson(const char *json, String *errorText) {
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

static esp_err_t handleConsolesGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false) || s_consoles == nullptr || s_users == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_consoles->listSummaryJson(s_users));
}

static esp_err_t handleConsolesStoreGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_consoles == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_consoles->listFullJson());
}


static void logHardwareFieldClamp(const char *fieldName, int before, int after) {
    if (before == after) {
        return;
    }
    LOGGER.info(
        String("Hardware clamp ") + fieldName + " " + String(before) + " -> " + String(after)
    );
}

static void configTime(long gmtOffset_sec, int daylightOffset_sec, const char *server1, const char *server2 = nullptr) {
    (void)daylightOffset_sec;
    (void)server1;
    (void)server2;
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

static bool applyZigbeeJson(const char *json, String *errorText) {
    if (s_settings == nullptr) {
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
    GlobalSettings *settings = s_settings->getSettings();
    settings->zigbee.channel = (uint8_t)channel;
    settings->zigbee.permitJoinOnBootSec = (uint8_t)permitJoinOnBootSec;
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
    if (s_users != nullptr) {
        s_users->noteRecordChanged(user);
    }
    return true;
}

static bool applyHardwareJson(const char *json, String *errorText) {
    if (s_settings == nullptr) {
        if (errorText != nullptr) {
            *errorText = "Settings unavailable";
        }
        return false;
    }
    (void)errorText;
    int spiSpeedHz = (int)s_settings->spiSpeedHz();
    if (extractJsonInt(json, "spiSpeedHz", spiSpeedHz)) {
        const uint32_t clamped = SettingsManager::clampSpiSpeedHz((uint32_t)spiSpeedHz);
        logHardwareFieldClamp("spiSpeedHz", spiSpeedHz, (int)clamped);
        s_settings->setSpiSpeedHz(clamped);
    }
    const uint32_t clamped = s_settings->spiSpeedHz();
    int rfUpdateSpiSpeedHz = (int)s_settings->rfUpdateSpiSpeedHz();
    if (extractJsonInt(json, "rfUpdateSpiSpeedHz", rfUpdateSpiSpeedHz)) {
        const uint32_t rfUpdateClamped =
            SettingsManager::clampRfUpdateSpiSpeedHz((uint32_t)rfUpdateSpiSpeedHz);
        logHardwareFieldClamp("rfUpdateSpiSpeedHz", rfUpdateSpiSpeedHz, (int)rfUpdateClamped);
        s_settings->setRfUpdateSpiSpeedHz(rfUpdateClamped);
    }
    uint8_t bluePercent = s_settings->blueLedBrightness();
    uint8_t greenPercent = s_settings->greenLedBrightness();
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
    int historyMaxStoreDays = s_settings->historyMaxStoreDays();
    int historySweepIntervalMin = s_settings->historySweepIntervalMin();
    int historyMaxSizeKiB = s_settings->historyMaxSizeKiB();
    int historyEntrySize = s_settings->historyEntrySize();
    if (extractJsonInt(json, "historyMaxStoreDays", historyMaxStoreDays)) {
        const int clampedDays = clampSignedToRange(
            historyMaxStoreDays,
            HISTORY_MAX_STORE_DAYS_MIN,
            HISTORY_MAX_STORE_DAYS_MAX
        );
        logHardwareFieldClamp("historyMaxStoreDays", historyMaxStoreDays, clampedDays);
        s_settings->setHistoryMaxStoreDays((uint8_t)clampedDays);
    }
    if (extractJsonInt(json, "historySweepIntervalMin", historySweepIntervalMin)) {
        const int clampedSweep = clampSignedToRange(
            historySweepIntervalMin,
            HISTORY_SWEEP_INTERVAL_MIN_MIN,
            HISTORY_SWEEP_INTERVAL_MIN_MAX
        );
        logHardwareFieldClamp("historySweepIntervalMin", historySweepIntervalMin, clampedSweep);
        s_settings->setHistorySweepIntervalMin((uint8_t)clampedSweep);
    }
    if (extractJsonInt(json, "historyMaxSizeKiB", historyMaxSizeKiB)) {
        const int clampedSize = clampSignedToRange(
            historyMaxSizeKiB,
            (int)HISTORY_MAX_SIZE_KIB_MIN,
            (int)HISTORY_MAX_SIZE_KIB_MAX
        );
        logHardwareFieldClamp("historyMaxSizeKiB", historyMaxSizeKiB, clampedSize);
        historyMaxSizeKiB = clampedSize;
        s_settings->setHistoryMaxSizeKiB((uint16_t)clampedSize);
    }
    if (extractJsonInt(json, "historyEntrySize", historyEntrySize)) {
        const int snappedEntry = nearestHistoryEntrySize(historyEntrySize);
        logHardwareFieldClamp("historyEntrySize", historyEntrySize, snappedEntry);
        s_settings->setHistoryEntrySize((uint16_t)snappedEntry);
    } else if (jsonObjectHasKey(json, "historyEntrySize")) {
        LOGGER.info("Hardware clamp historyEntrySize non-numeric -> 1024");
        s_settings->setHistoryEntrySize(DEFAULT_HISTORY_ENTRY_SIZE);
    }
    int historySdBackupIntervalMin = s_settings->historySdBackupIntervalMin();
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
        s_settings->setHistorySdBackupIntervalMin((uint16_t)clampedSd);
    }
#if !defined(BOARD_HOST_P4)
    bool historyPersistFlash = s_settings->historyPersistFlash();
    if (extractJsonBool(json, "historyPersistFlash", historyPersistFlash)
        || historyMaxSizeKiB > (int)HISTORY_FLASH_PERSIST_MAX_KIB) {
        if (historyMaxSizeKiB > (int)HISTORY_FLASH_PERSIST_MAX_KIB) {
            historyPersistFlash = false;
        }
        s_settings->setHistoryPersistFlash(historyPersistFlash);
    }
    int historyFlashBackupIntervalMin = s_settings->historyFlashBackupIntervalMin();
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
        s_settings->setHistoryFlashBackupIntervalMin((uint16_t)clampedFlash);
    }
#endif
    int lowMemoryThresholdKb = s_settings->lowMemoryThresholdKb();
    if (extractJsonInt(json, "lowMemoryThresholdKb", lowMemoryThresholdKb)) {
        const int clampedLowMemory = clampSignedToRange(
            lowMemoryThresholdKb,
            LOW_MEMORY_THRESHOLD_KB_MIN,
            LOW_MEMORY_THRESHOLD_KB_MAX
        );
        logHardwareFieldClamp("lowMemoryThresholdKb", lowMemoryThresholdKb, clampedLowMemory);
        s_settings->setLowMemoryThresholdKb((uint16_t)clampedLowMemory);
        hostFailsafeSetThresholdKb((uint16_t)clampedLowMemory);
    }
    int wsBroadcastRateLimitMs = s_settings->wsBroadcastRateLimitMs();
    if (extractJsonInt(json, "wsBroadcastRateLimitMs", wsBroadcastRateLimitMs)) {
        const int clampedWsBroadcastRateLimitMs = clampSignedToRange(
            wsBroadcastRateLimitMs,
            WS_BROADCAST_RATE_LIMIT_MS_MIN,
            WS_BROADCAST_RATE_LIMIT_MS_MAX
        );
        logHardwareFieldClamp(
            "wsBroadcastRateLimitMs",
            wsBroadcastRateLimitMs,
            clampedWsBroadcastRateLimitMs
        );
        s_settings->setWsBroadcastRateLimitMs((uint16_t)clampedWsBroadcastRateLimitMs);
    }
    int statusBroadcastMinIntervalMs = s_settings->statusBroadcastMinIntervalMs();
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
        s_settings->setStatusBroadcastMinIntervalMs((uint16_t)clampedStatusInterval);
    }
    int timeZoneUtcOffsetMin = s_settings->timeZoneUtcOffsetMin();
    if (extractJsonInt(json, "timeZoneUtcOffsetMin", timeZoneUtcOffsetMin)) {
        const int16_t clampedTimeZone =
            SettingsManager::clampTimeZoneUtcOffsetMin(timeZoneUtcOffsetMin);
        logHardwareFieldClamp("timeZoneUtcOffsetMin", timeZoneUtcOffsetMin, (int)clampedTimeZone);
        s_settings->setTimeZoneUtcOffsetMin(clampedTimeZone);
        configTime((long)clampedTimeZone * 60L, 0, "pool.ntp.org", "time.nist.gov");
        if (s_routerIc != nullptr
            && s_routerIc->store() != nullptr
            && s_routerIc->store()->settings().role == InterconnectRoleMain) {
            s_routerIc->pushSharedVariablesToAllPeers();
        }
    }
    s_settings->setSpiSpeedHz(clamped);
    s_settings->setLedBrightness(bluePercent, greenPercent);
    STATUS_RGB.setColorBrightness(bluePercent, greenPercent);
    INTER_CHIP_HOST.pushLedBrightness(bluePercent, greenPercent);
    if (s_history != nullptr) {
        s_history->setRetention(
            s_settings->historyMaxStoreDays(),
            s_settings->historySweepIntervalMin()
        );
        s_history->setSdBackupIntervalMin(s_settings->historySdBackupIntervalMin());
        s_history->setFlashPersist(
            s_settings->historyPersistFlash(),
            s_settings->historyFlashBackupIntervalMin()
        );
    }
    return true;
}

static esp_err_t handleConsolesMineGet(httpd_req_t *request) {
    const UserRecord *user = nullptr;
    if (!requireSignedIn(request, false, &user) || s_consoles == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_consoles->mineJson(user));
}

static esp_err_t handleConsolesRestorePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_consoles == nullptr) {
        return ESP_OK;
    }
    body.trim();
    if (body.length() == 0 || body.charAt(0) != '[') {
        return sendText(request, "400 Bad Request", "text/plain", "Need a consoles JSON array");
    }
    if (!s_consoles->replaceAllFromJson(body.c_str())) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid consoles list");
    }
    hostHttpBroadcastConsolesReload();
    return sendText(request, "200 OK", "text/plain", "Restored");
}

static esp_err_t handleAutomationsGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false) || s_automations == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_automations->listSummaryJson());
}

static esp_err_t handleAutomationsStoreGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_automations == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_automations->listFullJson());
}

static esp_err_t handleAutomationsRestorePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_automations == nullptr) {
        return ESP_OK;
    }
    body.trim();
    char query[64] = {};
    bool merge = false;
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) == ESP_OK) {
        merge = strstr(query, "merge=1") != nullptr;
    }
    const bool ok = merge ? s_automations->mergeAllFromJson(body.c_str())
                          : s_automations->replaceAllFromJson(body.c_str());
    if (!ok) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid automations list");
    }
    return sendText(request, "200 OK", "text/plain", "Restored");
}

static esp_err_t handleScenesGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false) || s_scenes == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_scenes->listJson());
}

static esp_err_t handleScenesStoreGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_scenes == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_scenes->exportJson());
}

static esp_err_t handleScenesRestorePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_scenes == nullptr) {
        return ESP_OK;
    }
    if (s_scenes->replaceAllFromJson(body.c_str()) != SceneWriteOk) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid scenes list");
    }
    return sendText(request, "200 OK", "text/plain", "Restored");
}

static esp_err_t handleCamerasGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false) || s_cameras == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_cameras->listJson(false));
}

static esp_err_t handleCamerasStoreGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_cameras == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_cameras->listJson(true));
}

static esp_err_t handleCamerasRestorePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_cameras == nullptr) {
        return ESP_OK;
    }
    if (s_cameras->replaceAllFromJson(body.c_str()) != CameraWriteOk) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid cameras list");
    }
    return sendText(request, "200 OK", "text/plain", "Restored");
}

static bool devicesOnlineFn(const uint8_t ieee[8]) {
    return hostDeviceIsOnline(ieee);
}

static bool devicesLastRssiFn(const uint8_t ieee[8], int8_t *rssiDbm) {
    return hostDeviceLastRssiDbm(ieee, rssiDbm);
}

static void devicesTelemetryFn(const uint8_t ieee[8], PsramJsonBuffer &json) {
    hostDeviceAppendListTelemetry(ieee, json);
}

static esp_err_t handleDevicesGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false) || s_settings == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(
        request,
        s_settings->deviceMap()->listJson(devicesOnlineFn, devicesLastRssiFn, devicesTelemetryFn)
    );
}

static esp_err_t handleDevicesStoreGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_settings->deviceMap()->listStoreJson());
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

static esp_err_t handleHistoryGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false)) {
        return ESP_OK;
    }
    if (s_history == nullptr || !s_history->available()) {
        return sendText(request, "503 Service Unavailable", "text/plain", "History unavailable");
    }
    String ieeeText;
    String kindText;
    if (!queryParam(request, "ieee", ieeeText) || !queryParam(request, "kind", kindText)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ieee and kind");
    }
    uint8_t ieee[8];
    if (s_settings == nullptr || s_settings->deviceMap() == nullptr
        || !s_settings->deviceMap()->parseIeee(ieeeText.c_str(), ieee)) {
        return sendText(request, "400 Bad Request", "text/plain", "Bad ieee");
    }
    HistorySeriesKey key{};
    memcpy(key.ieee, ieee, 8);
    if (kindText == "main") {
        key.kind = HistorySeriesMainState;
        int channel = 1;
        String channelText;
        if (queryParam(request, "channel", channelText)) {
            channel = channelText.toInt();
        }
        if (channel < 1) {
            channel = 1;
        }
        key.channel = (uint8_t)channel;
    } else if (kindText == "reportable") {
        key.kind = HistorySeriesReportable;
        String clusterText;
        String attributeText;
        if (!queryParam(request, "cluster", clusterText) || !queryParam(request, "attribute", attributeText)) {
            return sendText(request, "400 Bad Request", "text/plain", "Need cluster and attribute");
        }
        key.cluster = (uint16_t)strtoul(clusterText.c_str(), nullptr, 0);
        key.attribute = (uint16_t)strtoul(attributeText.c_str(), nullptr, 0);
    } else {
        return sendText(request, "400 Bad Request", "text/plain", "kind must be main or reportable");
    }
    const time_t nowUnix = time(nullptr);
    uint32_t toEpoch = HistoryStore::unixToEpoch2010(nowUnix);
    uint32_t fromEpoch = toEpoch > 86400UL ? toEpoch - 86400UL : 0;
    String fromText;
    String toText;
    if (queryParam(request, "from", fromText)) {
        fromEpoch = (uint32_t)strtoul(fromText.c_str(), nullptr, 10);
    }
    if (queryParam(request, "to", toText)) {
        toEpoch = (uint32_t)strtoul(toText.c_str(), nullptr, 10);
    }
    uint16_t maxPoints = 256;
    String maxPointsText;
    if (queryParam(request, "maxPoints", maxPointsText)) {
        const int parsedMax = maxPointsText.toInt();
        if (parsedMax > 0 && parsedMax <= 256) {
            maxPoints = (uint16_t)parsedMax;
        }
    }
    uint8_t beforeCount = 0;
    uint8_t afterCount = 0;
    String contextText;
    if (queryParam(request, "before", contextText)) {
        const int parsedBefore = contextText.toInt();
        if (parsedBefore > 0) {
            beforeCount = (uint8_t)(parsedBefore > 64 ? 64 : parsedBefore);
        }
    }
    if (queryParam(request, "after", contextText)) {
        const int parsedAfter = contextText.toInt();
        if (parsedAfter > 0) {
            afterCount = (uint8_t)(parsedAfter > 64 ? 64 : parsedAfter);
        }
    }
    bool hasBinaryThreshold = false;
    float binaryThreshold = 0.0f;
    String thresholdText;
    if (queryParam(request, "binaryThreshold", thresholdText)) {
        const char *start = thresholdText.c_str();
        while (*start == ' ' || *start == '\t') {
            start++;
        }
        char *endPtr = nullptr;
        const float parsedThreshold = strtof(start, &endPtr);
        if (endPtr != start) {
            while (*endPtr == ' ' || *endPtr == '\t') {
                endPtr++;
            }
            if (*endPtr == '\0' && isfinite(parsedThreshold)) {
                hasBinaryThreshold = true;
                binaryThreshold = parsedThreshold;
            }
        }
    }
    HistoryValueType valueType = HistoryValueFloat;
    if (!s_history->seriesValueType(key, &valueType)) {
        valueType = HistoryValueFloat;
    }
    size_t sampleBytes = sizeof(HistoryFloatSample);
    if (valueType == HistoryValueBool) {
        sampleBytes = sizeof(HistoryBoolSample);
    } else if (valueType == HistoryValueInt) {
        sampleBytes = sizeof(HistoryIntSample);
    } else if (valueType == HistoryValueString) {
        sampleBytes = sizeof(HistoryStringSample);
    }
    void *samples = heap_caps_malloc(
        (size_t)maxPoints * sampleBytes,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (samples == nullptr) {
        samples = malloc((size_t)maxPoints * sampleBytes);
    }
    if (samples == nullptr) {
        return sendText(request, "503 Service Unavailable", "text/plain", "History buffer unavailable");
    }
    uint16_t sampleCount = 0;
    bool queried = false;
    if (valueType == HistoryValueBool) {
        queried = s_history->queryBool(
            key, fromEpoch, toEpoch, maxPoints, (HistoryBoolSample *)samples, &sampleCount,
            beforeCount, afterCount
        );
    } else if (valueType == HistoryValueInt) {
        queried = s_history->queryInt(
            key, fromEpoch, toEpoch, maxPoints, (HistoryIntSample *)samples, &sampleCount,
            beforeCount, afterCount
        );
    } else if (valueType == HistoryValueString) {
        queried = s_history->queryString(
            key, fromEpoch, toEpoch, maxPoints, (HistoryStringSample *)samples, &sampleCount,
            beforeCount, afterCount
        );
    } else {
        queried = s_history->queryFloat(
            key, fromEpoch, toEpoch, maxPoints, (HistoryFloatSample *)samples, &sampleCount,
            beforeCount, afterCount
        );
    }
    if (!queried) {
        sampleCount = 0;
    }
    HistoryBinarySummary binarySummary{};
    const bool haveBinarySummary = s_history->queryBinarySummary(
        key,
        fromEpoch,
        toEpoch,
        hasBinaryThreshold,
        binaryThreshold,
        &binarySummary
    ) && binarySummary.valid;
    String json;
    json.reserve((size_t)sampleCount * 48u + 96u);
    json = "{\"valueType\":\"";
    if (valueType == HistoryValueBool) {
        json += "bool";
    } else if (valueType == HistoryValueInt) {
        json += "int";
    } else if (valueType == HistoryValueString) {
        json += "string";
    } else {
        json += "float";
    }
    json += "\",\"points\":[";
    for (uint16_t index = 0; index < sampleCount; index++) {
        if (index > 0) {
            json += ",";
        }
        json += "{\"t\":";
        if (valueType == HistoryValueBool) {
            const HistoryBoolSample *sample = &((HistoryBoolSample *)samples)[index];
            json += String((unsigned long)sample->epoch2010);
            json += ",\"v\":";
            json += sample->value ? "true" : "false";
        } else if (valueType == HistoryValueInt) {
            const HistoryIntSample *sample = &((HistoryIntSample *)samples)[index];
            json += String((unsigned long)sample->epoch2010);
            json += ",\"v\":";
            json += String((long)sample->value);
        } else if (valueType == HistoryValueString) {
            const HistoryStringSample *sample = &((HistoryStringSample *)samples)[index];
            json += String((unsigned long)sample->epoch2010);
            json += ",\"v\":\"";
            appendJsonEscaped(json, sample->value, sizeof(sample->value));
            json += "\"";
        } else {
            const HistoryFloatSample *sample = &((HistoryFloatSample *)samples)[index];
            json += String((unsigned long)sample->epoch2010);
            json += ",\"v\":";
            char floatText[32];
            snprintf(floatText, sizeof(floatText), "%.6g", (double)sample->value);
            json += floatText;
        }
        json += "}";
    }
    json += "]";
    if (haveBinarySummary) {
        char summaryNumber[32];
        json += ",\"binarySummary\":{\"onSeconds\":";
        snprintf(
            summaryNumber,
            sizeof(summaryNumber),
            "%llu",
            (unsigned long long)binarySummary.onSeconds
        );
        json += summaryNumber;
        json += ",\"offSeconds\":";
        snprintf(
            summaryNumber,
            sizeof(summaryNumber),
            "%llu",
            (unsigned long long)binarySummary.offSeconds
        );
        json += summaryNumber;
        json += "}";
    }
    json += "}";
    free(samples);
    return sendText(request, "200 OK", "application/json", json.c_str());
}

static void appendMqttJson(PsramJsonBuffer &json) {
    GlobalSettings *settings = s_settings->getSettings();
    char digits[24];
    json += "\"serverType\":\"";
    json += mqttServerTypeName(settings->mqtt.serverType);
    json += "\",\"server\":\"";
    appendJsonEscaped(json, settings->mqtt.server, sizeof(settings->mqtt.server));
    json += "\",\"port\":";
    snprintf(digits, sizeof(digits), "%d", settings->mqtt.port);
    json += digits;
    json += ",\"username\":\"";
    appendJsonEscaped(json, settings->mqtt.username, sizeof(settings->mqtt.username));
    json += "\",\"password\":\"";
    appendJsonEscaped(json, settings->mqtt.password, sizeof(settings->mqtt.password));
    json += "\",\"baseTopic\":\"";
    appendJsonEscaped(json, settings->mqtt.baseTopic, sizeof(settings->mqtt.baseTopic));
    json += "\",\"reconnectIntervalMs\":";
    snprintf(digits, sizeof(digits), "%ld", (long)settings->mqtt.reconnectIntervalMs);
    json += digits;
    json += ",\"clientTimeoutMs\":";
    snprintf(digits, sizeof(digits), "%d", settings->mqtt.clientTimeoutMs);
    json += digits;
    json += ",\"serverBornTopic\":\"";
    appendJsonEscaped(json, settings->mqtt.serverBornTopic, sizeof(settings->mqtt.serverBornTopic));
    json += "\",\"bornIntervalMin\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)settings->mqtt.bornIntervalMin);
    json += digits;
}

static void appendEmailJson(PsramJsonBuffer &json, bool exportWithEmptyPassword) {
    GlobalSettings *settings = s_settings->getSettings();
    char digits[24];
    json += "\"host\":\"";
    appendJsonEscaped(json, settings->email.host, sizeof(settings->email.host));
    json += "\",\"port\":";
    snprintf(digits, sizeof(digits), "%d", settings->email.port);
    json += digits;
    json += ",\"encryption\":\"";
    json += emailEncryptionModeName(settings->email.encryption);
    json += "\",\"authEnabled\":";
    json += settings->email.authEnabled ? "true" : "false";
    json += ",\"username\":\"";
    appendJsonEscaped(json, settings->email.username, sizeof(settings->email.username));
    if (exportWithEmptyPassword) {
        json += "\",\"password\":\"\"";
    } else {
        json += "\",\"passwordConfigured\":";
        json += settings->email.password[0] != '\0' ? "true" : "false";
    }
    json += ",\"fromAddress\":\"";
    appendJsonEscaped(json, settings->email.fromAddress, sizeof(settings->email.fromAddress));
    json += "\",\"fromName\":\"";
    appendJsonEscaped(json, settings->email.fromName, sizeof(settings->email.fromName));
    json += "\",\"replyTo\":\"";
    appendJsonEscaped(json, settings->email.replyTo, sizeof(settings->email.replyTo));
    json += "\",\"ehloHostname\":\"";
    appendJsonEscaped(json, settings->email.ehloHostname, sizeof(settings->email.ehloHostname));
    json += "\",\"connectTimeoutMs\":";
    snprintf(digits, sizeof(digits), "%d", settings->email.connectTimeoutMs);
    json += digits;
    json += ",\"sendTimeoutMs\":";
    snprintf(digits, sizeof(digits), "%d", settings->email.sendTimeoutMs);
    json += digits;
    json += ",\"checkAccountIntervalMin\":";
    snprintf(digits, sizeof(digits), "%d", settings->email.checkAccountIntervalMin);
    json += digits;
    json += ",\"configured\":";
    json += SettingsManager::isEmailConfigured(settings->email) ? "true" : "false";
}

static esp_err_t handleSettingsExportGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    PsramJsonBuffer camerasJson =
        s_cameras != nullptr ? s_cameras->listJson(true) : PsramJsonBuffer();
    if (s_cameras == nullptr) {
        camerasJson += "[]";
    }
    PsramJsonBuffer scenesJson = s_scenes != nullptr ? s_scenes->exportJson() : PsramJsonBuffer();
    if (s_scenes == nullptr) {
        scenesJson += "[]";
    }
    PsramJsonBuffer devicesJson = s_settings->deviceMap()->listStoreJson();
    PsramJsonBuffer usersJson = s_users != nullptr ? s_users->listExportJson() : PsramJsonBuffer();
    if (s_users == nullptr) {
        usersJson += "[]";
    }
    PsramJsonBuffer consolesJson = s_consoles != nullptr ? s_consoles->listFullJson() : PsramJsonBuffer();
    if (s_consoles == nullptr) {
        consolesJson += "[]";
    }
    PsramJsonBuffer automationsJson =
        s_automations != nullptr ? s_automations->listFullJson() : PsramJsonBuffer();
    if (s_automations == nullptr) {
        automationsJson += "[]";
    }
    if (!camerasJson.ok() || !scenesJson.ok() || !devicesJson.ok() || !usersJson.ok()
        || !consolesJson.ok() || !automationsJson.ok()) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }

    GlobalSettings *settings = s_settings->getSettings();
    PsramJsonBuffer json;
    json.requireExternalMemory();
    char number[24];
    json += "{\"version\":\"";
    json += FIRMWARE_VERSION;
    json += "\",\"mqtt\":{";
    appendMqttJson(json);
    json += "},\"email\":{";
    appendEmailJson(json, true);
    json += "},\"zigbee\":{\"channel\":";
    snprintf(number, sizeof(number), "%u", (unsigned)settings->zigbee.channel);
    json += number;
    json += ",\"permitJoinOnBootSec\":";
    snprintf(number, sizeof(number), "%u", (unsigned)settings->zigbee.permitJoinOnBootSec);
    json += number;
    json += "},\"hardware\":{\"spiSpeedHz\":";
    snprintf(number, sizeof(number), "%lu", (unsigned long)s_settings->spiSpeedHz());
    json += number;
    json += ",\"lowMemoryThresholdKb\":";
    snprintf(number, sizeof(number), "%u", (unsigned)s_settings->lowMemoryThresholdKb());
    json += number;
    json += ",\"wsBroadcastRateLimitMs\":";
    snprintf(number, sizeof(number), "%u", (unsigned)s_settings->wsBroadcastRateLimitMs());
    json += number;
    json += ",\"statusBroadcastMinIntervalMs\":";
    snprintf(number, sizeof(number), "%u", (unsigned)s_settings->statusBroadcastMinIntervalMs());
    json += number;
    json += ",\"timeZoneUtcOffsetMin\":";
    snprintf(number, sizeof(number), "%d", (int)s_settings->timeZoneUtcOffsetMin());
    json += number;
    json += "},\"ui\":{\"theme\":\"dark\"},\"devices\":";
    json += devicesJson.c_str();
    json += ",\"users\":";
    json += usersJson.c_str();
    json += ",\"consoles\":";
    json += consolesJson.c_str();
    json += ",\"automations\":";
    json += automationsJson.c_str();
    json += ",\"cameras\":";
    json += camerasJson.c_str();
    json += ",\"scenes\":";
    json += scenesJson.c_str();
    if (s_interconnect != nullptr) {
        PsramJsonBuffer interconnectJson = s_interconnect->exportJson();
        if (!interconnectJson.ok()) {
            return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
        }
        json += ",\"interconnect\":";
        json += interconnectJson.c_str();
    }
    json += "}";
    // Wi-Fi credentials intentionally excluded.
    return sendJsonBuffer(request, json);
}

static esp_err_t handleSettingsRestorePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    const UserRecord *user = nullptr;
    if (!requireSignedIn(request, true, &user) || s_settings == nullptr) {
        return ESP_OK;
    }

    String errorText;
    String mqttJson;
    String emailJson;
    String zigbeeJson;
    String hardwareJson;
    String uiJson;
    String interconnectJson;
    PsramJsonBuffer devicesJson;
    PsramJsonBuffer usersJson;
    PsramJsonBuffer consolesJson;
    PsramJsonBuffer automationsJson;
    PsramJsonBuffer camerasJson;
    PsramJsonBuffer scenesJson;
    const bool haveMqtt = extractJsonKeyedSlice(body.c_str(), "mqtt", '{', mqttJson);
    const bool haveEmail = extractJsonKeyedSlice(body.c_str(), "email", '{', emailJson);
    const bool haveZigbee = extractJsonKeyedSlice(body.c_str(), "zigbee", '{', zigbeeJson);
    const bool haveHardware = extractJsonKeyedSlice(body.c_str(), "hardware", '{', hardwareJson);
    const bool haveDevices = extractJsonKeyedSlice(body.c_str(), "devices", '[', devicesJson);
    const bool haveUi = extractJsonKeyedSlice(body.c_str(), "ui", '{', uiJson);
    const bool haveUsers = extractJsonKeyedSlice(body.c_str(), "users", '[', usersJson);
    const bool haveConsoles = extractJsonKeyedSlice(body.c_str(), "consoles", '[', consolesJson);
    const bool haveAutomations = extractJsonKeyedSlice(body.c_str(), "automations", '[', automationsJson);
    const bool haveCameras = extractJsonKeyedSlice(body.c_str(), "cameras", '[', camerasJson);
    const bool haveScenes = extractJsonKeyedSlice(body.c_str(), "scenes", '[', scenesJson);
    const bool haveInterconnect = extractJsonKeyedSlice(body.c_str(), "interconnect", '{', interconnectJson);

    if (!devicesJson.ok() || !usersJson.ok() || !consolesJson.ok() || !automationsJson.ok()
        || !camerasJson.ok() || !scenesJson.ok()) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    if (haveMqtt && !applyMqttJson(mqttJson.c_str(), &errorText)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            errorText.length() > 0 ? errorText.c_str() : "Need mqtt settings"
        );
    }
    if (haveEmail && !applyEmailJson(emailJson.c_str(), &errorText, true)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            errorText.length() > 0 ? errorText.c_str() : "Need email settings"
        );
    }
    if (haveZigbee && !applyZigbeeJson(zigbeeJson.c_str(), &errorText)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            errorText.length() > 0 ? errorText.c_str() : "Need zigbee settings"
        );
    }
    if (haveHardware && !applyHardwareJson(hardwareJson.c_str(), &errorText)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            errorText.length() > 0 ? errorText.c_str() : "Need hardware settings"
        );
    }

    char actorName[USER_NAME_MAX];
    actorName[0] = '\0';
    if (user != nullptr) {
        strncpy(actorName, user->userName, sizeof(actorName) - 1);
        actorName[sizeof(actorName) - 1] = '\0';
    }
    char removed[USER_STORE_MAX][USER_NAME_MAX];
    int removedCount = 0;
    if (haveUsers && s_users != nullptr) {
        if (!s_users->replaceFromExportJson(usersJson.c_str(), removed, &removedCount, USER_STORE_MAX)) {
            return sendText(
                request,
                "400 Bad Request",
                "text/plain",
                "Need a valid users list with at least one unlocked admin"
            );
        }
    }
    if (haveConsoles && (s_consoles == nullptr || !s_consoles->replaceAllFromJson(consolesJson.c_str()))) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid consoles list");
    }
    if (haveAutomations
        && (s_automations == nullptr || !s_automations->replaceAllFromJson(automationsJson.c_str()))) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid automations list");
    }
    if (haveCameras && (s_cameras == nullptr || s_cameras->replaceAllFromJson(camerasJson.c_str()) != CameraWriteOk)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid cameras list");
    }
    if (haveScenes
        && (s_scenes == nullptr || s_scenes->replaceAllFromJson(scenesJson.c_str()) != SceneWriteOk)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need a valid scenes list");
    }
    if (haveInterconnect && s_interconnect != nullptr) {
        if (!s_interconnect->importJson(interconnectJson.c_str(), false)) {
            return sendText(request, "400 Bad Request", "text/plain", "Need a valid interconnect object");
        }
        if (s_routerIc != nullptr) {
            s_routerIc->begin();
        }
    }
    if (haveUi) {
        UserRecord *themeUser = s_users != nullptr ? s_users->findByName(actorName) : nullptr;
        if (!applyThemeJson(uiJson.c_str(), themeUser, &errorText)) {
            return sendText(
                request,
                "400 Bad Request",
                "text/plain",
                errorText.length() > 0 ? errorText.c_str() : "Need ui theme"
            );
        }
    }
    if (haveDevices && s_settings != nullptr) {
        s_settings->deviceMap()->replaceFromJson(devicesJson.c_str());
        s_settings->saveDevicesJson();
        hostHttpBroadcastDevicesReload();
    }
    if (haveConsoles || haveUsers) {
        hostHttpBroadcastConsolesReload();
    }
    if (haveMqtt || haveZigbee) {
        s_settings->saveMain(true);
        return sendText(request, "200 OK", "text/plain", "Restored. Device will restart to apply settings.");
    }
    if (haveEmail || haveHardware || haveUi) {
        s_settings->saveMain(false);
        if (haveEmail && s_emailSender != nullptr) {
            s_emailSender->requestAccountCheck();
        }
    }
    return sendText(request, "200 OK", "text/plain", "Restored");
}

static esp_err_t handleWifiGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    GlobalSettings *settings = s_settings->getSettings();
    String json = "{";
    json += "\"bssid\":\"";
    appendJsonEscaped(json, settings->wifi.bssid, sizeof(settings->wifi.bssid));
    json += "\",\"password\":\"";
    appendJsonEscaped(json, settings->wifi.password, sizeof(settings->wifi.password));
    json += "\",\"deviceName\":\"";
    appendJsonEscaped(json, settings->wifi.deviceName, sizeof(settings->wifi.deviceName));
    json += "\",\"apIp\":\"";
    appendJsonEscaped(json, settings->wifi.apIp, sizeof(settings->wifi.apIp));
    json += "\",\"mode\":\"";
    json += settings->wifi.mode == WifiSettingsModeSta ? "STA" : "AP";
    json += "\",\"otgEnabled\":";
    json += settings->wifi.otgEnabled ? "true" : "false";
    json += "}";
    return sendText(request, "200 OK", "application/json", json.c_str());
}

static esp_err_t handleWifiPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    String bssid;
    String password;
    String deviceName;
    String apIpText;
    String modeText;
    bool otgEnabled = false;
    bool haveBssid = extractJsonString(body.c_str(), "bssid", bssid);
    if (!haveBssid) {
        haveBssid = extractJsonString(body.c_str(), "bsid", bssid);
    }
    const bool havePassword = extractJsonString(body.c_str(), "password", password);
    const bool haveDeviceName = extractJsonString(body.c_str(), "deviceName", deviceName);
    const bool haveApIp = extractJsonString(body.c_str(), "apIp", apIpText);
    const bool haveMode = extractJsonString(body.c_str(), "mode", modeText);
    extractJsonBool(body.c_str(), "otgEnabled", otgEnabled);
    if (!haveBssid || !havePassword || !haveDeviceName || !haveMode) {
        return sendText(request, "400 Bad Request", "text/plain", "Need bssid, password, deviceName, mode");
    }
    if (!haveApIp || apIpText.length() == 0) {
        apIpText = WIFI_DEFAULT_AP_IP;
    }
    modeText.toUpperCase();
    if (modeText != "AP" && modeText != "STA") {
        return sendText(request, "400 Bad Request", "text/plain", "mode must be AP or STA");
    }
    if (password.length() == 0) {
        password = WIFI_DEFAULT_PASSWORD;
    }
    if (bssid.length() == 0) {
        bssid = WIFI_DEFAULT_BSSID;
    }
    GlobalSettings *settings = s_settings->getSettings();
    strncpy(settings->wifi.bssid, bssid.c_str(), sizeof(settings->wifi.bssid) - 1);
    settings->wifi.bssid[sizeof(settings->wifi.bssid) - 1] = '\0';
    strncpy(settings->wifi.password, password.c_str(), sizeof(settings->wifi.password) - 1);
    settings->wifi.password[sizeof(settings->wifi.password) - 1] = '\0';
    strncpy(settings->wifi.deviceName, deviceName.c_str(), sizeof(settings->wifi.deviceName) - 1);
    settings->wifi.deviceName[sizeof(settings->wifi.deviceName) - 1] = '\0';
    strncpy(settings->wifi.apIp, apIpText.c_str(), sizeof(settings->wifi.apIp) - 1);
    settings->wifi.apIp[sizeof(settings->wifi.apIp) - 1] = '\0';
    settings->wifi.mode = modeText == "STA" ? WifiSettingsModeSta : WifiSettingsModeAp;
    settings->wifi.otgEnabled = otgEnabled;
    s_settings->saveMain(true);
    return sendText(request, "200 OK", "text/plain", "Saved. Device will restart to apply Wi-Fi.");
}

static esp_err_t handleInterconnectGet(httpd_req_t *request) {
    // Same algorithm as WebConsole::handleInterconnectGet — routerInterconnect->statusJson().
    if (!requireSignedIn(request, true) || s_routerIc == nullptr || s_routerIc->store() == nullptr) {
        return ESP_OK;
    }
    if (s_settings != nullptr) {
        s_routerIc->store()->refreshDeviceCounts(s_settings->deviceMap());
    }
    return sendJsonBuffer(request, s_routerIc->statusJson());
}

static esp_err_t handleInterconnectPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_interconnect == nullptr) {
        return ESP_OK;
    }
    String action;
    if (extractJsonString(body.c_str(), "action", action)) {
        if (action == "startPairWait") {
            if (s_interconnect->settings().role != InterconnectRoleExtender) {
                return sendText(request, "400 Bad Request", "text/plain", "Pair wait is Extender-only (Repeater)");
            }
            if (!hostInterconnectStartPairingWait()) {
                return sendText(request, "500 Internal Server Error", "text/plain", "Failed to start pair wait");
            }
            STATUS_RGB.setInterconnectPairingBlink(true);
            hostHttpBroadcastInterconnectLive();
            return sendText(request, "200 OK", "application/json", "{\"ok\":true}");
        }
        if (action == "cancelPairWait") {
            hostInterconnectCancelPairingWait();
            STATUS_RGB.setInterconnectPairingBlink(false);
            hostHttpBroadcastInterconnectLive();
            return sendText(request, "200 OK", "application/json", "{\"ok\":true}");
        }
        if (action == "pairTo") {
            if (s_interconnect->settings().role != InterconnectRoleMain) {
                return sendText(request, "400 Bad Request", "text/plain", "pairTo is Main-only");
            }
            String ip;
            int port = INTERCONNECT_PORT_DEFAULT;
            int replaceRouterId = 0;
            extractJsonString(body.c_str(), "ip", ip);
            extractJsonInt(body.c_str(), "port", port);
            extractJsonInt(body.c_str(), "replaceRouterId", replaceRouterId);
            if (port <= 0 || port > 65535) {
                return sendText(request, "400 Bad Request", "text/plain", "port invalid");
            }
            if (replaceRouterId > 0) {
                if (!hostInterconnectStartPairReplace(
                        ip.length() > 0 ? ip.c_str() : nullptr,
                        (uint16_t)port,
                        (uint32_t)replaceRouterId
                    )) {
                    return sendText(request, "503 Service Unavailable", "text/plain", "Replace pair busy or rejected");
                }
                hostHttpBroadcastInterconnectLive();
                return sendText(
                    request,
                    "200 OK",
                    "application/json",
                    ip.length() > 0 ? "{\"ok\":true,\"queued\":true}" : "{\"ok\":true,\"scanning\":true}"
                );
            }
            if (ip.length() == 0) {
                if (!hostInterconnectStartSubnetScan((uint16_t)port)) {
                    return sendText(request, "503 Service Unavailable", "text/plain", "Scan could not start");
                }
                hostHttpBroadcastInterconnectLive();
                return sendText(request, "200 OK", "application/json", "{\"ok\":true,\"scanning\":true}");
            }
            if (!hostInterconnectStartPairTo(ip.c_str(), (uint16_t)port)) {
                return sendText(request, "503 Service Unavailable", "text/plain", "Pair queue full or rejected");
            }
            hostHttpBroadcastInterconnectLive();
            return sendText(request, "200 OK", "application/json", "{\"ok\":true,\"queued\":true}");
        }
        if (action == "cancelScan") {
            hostInterconnectCancelSubnetScan();
            hostHttpBroadcastInterconnectLive();
            return sendText(request, "200 OK", "application/json", "{\"ok\":true}");
        }
        if (action == "acceptScanCandidate") {
            if (!hostInterconnectAcceptScanCandidate()) {
                return sendText(request, "400 Bad Request", "text/plain", "No scan candidate");
            }
            hostHttpBroadcastInterconnectLive();
            return sendText(request, "200 OK", "application/json", "{\"ok\":true,\"queued\":true}");
        }
        if (action == "rejectScanCandidate") {
            hostInterconnectRejectScanCandidate();
            hostHttpBroadcastInterconnectLive();
            return sendText(request, "200 OK", "application/json", "{\"ok\":true}");
        }
        if (action == "deletePeer") {
            if (s_interconnect->settings().role != InterconnectRoleMain) {
                return sendText(request, "400 Bad Request", "text/plain", "deletePeer is Main-only");
            }
            String macText;
            if (!extractJsonString(body.c_str(), "mac", macText) || macText.length() == 0) {
                return sendText(request, "400 Bad Request", "text/plain", "Need mac");
            }
            InterconnectPeer *peer = s_interconnect->findByMacText(macText.c_str());
            if (peer == nullptr) {
                return sendText(request, "404 Not Found", "text/plain", "Peer not found");
            }
            if (!s_interconnect->removePeerByMac(peer->mac)) {
                return sendText(request, "500 Internal Server Error", "text/plain", "Delete failed");
            }
            hostHttpBroadcastInterconnectLive();
            return sendText(request, "200 OK", "application/json", "{\"ok\":true}");
        }
        if (action == "setPeerLogTraffic") {
            if (s_interconnect->settings().role != InterconnectRoleMain) {
                return sendText(
                    request,
                    "400 Bad Request",
                    "text/plain",
                    "setPeerLogTraffic is Main-only"
                );
            }
            String macText;
            if (!extractJsonString(body.c_str(), "mac", macText) || macText.length() == 0) {
                return sendText(request, "400 Bad Request", "text/plain", "Need mac");
            }
            uint8_t mac[6];
            if (!InterconnectStore::parseMacText(macText.c_str(), mac)) {
                return sendText(request, "400 Bad Request", "text/plain", "Bad mac");
            }
            bool enabled = false;
            if (!extractJsonBool(body.c_str(), "enabled", enabled)) {
                return sendText(request, "400 Bad Request", "text/plain", "Need enabled boolean");
            }
            InterconnectPeer *peer = s_interconnect->findByMac(mac);
            if (peer == nullptr) {
                return sendText(request, "404 Not Found", "text/plain", "Peer not found");
            }
            peer->logTraffic = enabled;
            s_interconnect->requestPersist();
            if (s_routerIc != nullptr) {
                s_routerIc->pushSharedVariablesToPeer(peer->mac);
            }
            hostHttpBroadcastInterconnectLive();
            char macNorm[18];
            snprintf(
                macNorm,
                sizeof(macNorm),
                "%02x:%02x:%02x:%02x:%02x:%02x",
                peer->mac[0],
                peer->mac[1],
                peer->mac[2],
                peer->mac[3],
                peer->mac[4],
                peer->mac[5]
            );
            char response[96];
            snprintf(
                response,
                sizeof(response),
                "{\"ok\":true,\"mac\":\"%s\",\"logTraffic\":%s}",
                macNorm,
                enabled ? "true" : "false"
            );
            return sendText(request, "200 OK", "application/json", response);
        }
        if (action == "rePair") {
            if (s_interconnect->settings().role != InterconnectRoleMain) {
                return sendText(request, "400 Bad Request", "text/plain", "rePair is Main-only");
            }
            String macText;
            if (!extractJsonString(body.c_str(), "mac", macText) || macText.length() == 0) {
                return sendText(request, "400 Bad Request", "text/plain", "Need mac");
            }
            uint8_t mac[6];
            if (!InterconnectStore::parseMacText(macText.c_str(), mac)) {
                return sendText(request, "400 Bad Request", "text/plain", "Bad mac");
            }
            if (s_interconnect->findByMac(mac) == nullptr) {
                return sendText(request, "404 Not Found", "text/plain", "Peer not found");
            }
            if (!hostInterconnectStartRePair(mac)) {
                return sendText(request, "503 Service Unavailable", "text/plain", "Re-pair busy or rejected");
            }
            hostHttpBroadcastInterconnectLive();
            return sendText(request, "200 OK", "application/json", "{\"ok\":true,\"queued\":true}");
        }
        if (action == "rePairWithNew") {
            if (s_interconnect->settings().role != InterconnectRoleMain) {
                return sendText(request, "400 Bad Request", "text/plain", "rePairWithNew is Main-only");
            }
            String macText;
            if (!extractJsonString(body.c_str(), "mac", macText) || macText.length() == 0) {
                return sendText(request, "400 Bad Request", "text/plain", "Need mac");
            }
            InterconnectPeer *peer = s_interconnect->findByMacText(macText.c_str());
            if (peer == nullptr) {
                return sendText(request, "404 Not Found", "text/plain", "Peer not found");
            }
            String ip;
            int port = s_interconnect->settings().port;
            extractJsonString(body.c_str(), "ip", ip);
            extractJsonInt(body.c_str(), "port", port);
            if (port <= 0 || port > 65535) {
                return sendText(request, "400 Bad Request", "text/plain", "port invalid");
            }
            if (!hostInterconnectStartPairReplace(
                    ip.length() > 0 ? ip.c_str() : nullptr,
                    (uint16_t)port,
                    peer->routerId
                )) {
                return sendText(
                    request,
                    "503 Service Unavailable",
                    "text/plain",
                    "Re-pair with new busy or rejected"
                );
            }
            hostHttpBroadcastInterconnectLive();
            return sendText(
                request,
                "200 OK",
                "application/json",
                ip.length() > 0 ? "{\"ok\":true,\"queued\":true}" : "{\"ok\":true,\"scanning\":true}"
            );
        }
        return sendText(request, "400 Bad Request", "text/plain", "Unknown action");
    }

    String routerName;
    String roleText;
    int port = s_interconnect->settings().port;
    int checkAliveSec = s_interconnect->settings().checkAliveSec;
    if (!extractJsonString(body.c_str(), "routerName", routerName) || routerName.length() == 0
        || routerName.length() > INTERCONNECT_NAME_MAX) {
        return sendText(request, "400 Bad Request", "text/plain", "Need routerName (1-32)");
    }
    if (!extractJsonString(body.c_str(), "role", roleText)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need role");
    }
    InterconnectRole role = InterconnectRoleMain;
    if (roleText == "Extender" || roleText == "Repeater") {
        role = InterconnectRoleExtender;
    } else if (roleText != "Main") {
        return sendText(request, "400 Bad Request", "text/plain", "role must be Main or Extender (Repeater)");
    }
    if (!extractJsonInt(body.c_str(), "port", port) || port <= 0 || port > 65535) {
        return sendText(request, "400 Bad Request", "text/plain", "Need port");
    }
    if (!extractJsonInt(body.c_str(), "checkAliveSec", checkAliveSec)
        || checkAliveSec < INTERCONNECT_CHECK_ALIVE_MIN_SEC
        || checkAliveSec > INTERCONNECT_CHECK_ALIVE_MAX_SEC) {
        return sendText(request, "400 Bad Request", "text/plain", "checkAliveSec out of range");
    }
    const bool roleChanged = role != s_interconnect->settings().role;
    const uint16_t previousPort = s_interconnect->settings().port;
    if (roleChanged) {
        s_interconnect->clearPeers();
        hostInterconnectCancelPairingWait();
        STATUS_RGB.setInterconnectPairingBlink(false);
    }
    if (!s_interconnect->setLocalIdentity(
            routerName.c_str(), role, (uint16_t)port, (uint16_t)checkAliveSec
        )) {
        return sendText(request, "400 Bad Request", "text/plain", "Invalid interconnect settings");
    }
    s_interconnect->requestPersist();
    if ((uint16_t)port != previousPort && s_routerIc != nullptr) {
        s_routerIc->begin();
    }
    if (role == InterconnectRoleMain && s_routerIc != nullptr) {
        s_routerIc->pushSharedVariablesToAllPeers();
    }
    hostHttpBroadcastInterconnectLive();
    if (roleChanged) {
        s_settings->requestRestart();
        return sendText(request, "200 OK", "text/plain", "Saved. Device will restart to apply router role.");
    }
    return sendText(request, "200 OK", "application/json", "{\"ok\":true}");
}

static esp_err_t handleThemeGet(httpd_req_t *request) {
    const UserRecord *actor = nullptr;
    if (!requireSignedIn(request, false, &actor)) {
        return ESP_OK;
    }
    const char *themeId = "dark";
    if (actor != nullptr) {
        themeId = UserStore::themeJsonId(actor->theme);
    }
    char json[64];
    snprintf(json, sizeof(json), "{\"theme\":\"%s\"}", themeId);
    return sendText(request, "200 OK", "application/json", json);
}

static esp_err_t handleThemePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    const UserRecord *actor = nullptr;
    if (!requireSignedIn(request, false, &actor) || s_users == nullptr) {
        return ESP_OK;
    }
    if (actor == nullptr) {
        return sendText(request, "400 Bad Request", "text/plain", "Need signed-in user");
    }
    String themeText;
    if (!extractJsonString(body.c_str(), "theme", themeText)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need ui theme");
    }
    themeText.toLowerCase();
    if (themeText != "light" && themeText != "dark") {
        return sendText(request, "400 Bad Request", "text/plain", "theme must be light or dark");
    }
    UserRecord *mutableUser = s_users->findByName(actor->userName);
    if (mutableUser == nullptr) {
        return sendText(request, "404 Not Found", "text/plain", "User not found");
    }
    mutableUser->theme = UserStore::themeFromJsonId(themeText.c_str());
    s_users->noteRecordChanged(mutableUser);
    return sendText(request, "200 OK", "text/plain", "Saved");
}

static esp_err_t handleVersionGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false)) {
        return ESP_OK;
    }
    char json[160];
    snprintf(
        json,
        sizeof(json),
        "{\"version\":\"%s\",\"masterVersion\":\"%s\"}",
        FIRMWARE_VERSION,
        FIRMWARE_VERSION
    );
    return sendText(request, "200 OK", "application/json", json);
}

static esp_err_t handleUsersGet(httpd_req_t *request) {
    if (!requireEditUsers(request, nullptr) || s_users == nullptr) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, s_users->listPublicJson());
}

static esp_err_t handleUsersPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    const UserRecord *actor = nullptr;
    if (!requireEditUsers(request, &actor) || s_users == nullptr) {
        return ESP_OK;
    }
    UserRecord source{};
    fillUserFromJson(body.c_str(), &source);
    String password;
    extractJsonString(body.c_str(), "password", password);
    bool isEdit = false;
    const bool hasIsEdit = extractJsonBool(body.c_str(), "isEdit", isEdit);
    UserWriteResult result = UserWriteOk;
    if (isEdit || (!hasIsEdit && s_users->findByName(source.userName) != nullptr)) {
        result = s_users->updateUser(actor, source.userName, &source, password.c_str());
    } else {
        result = s_users->createUser(actor, &source, password.c_str());
    }
    if (result == UserWriteOk && password.length() > 0) {
        hostAuthClearSessionsForUser(source.userName);
    }
    UserStore::freeConsoleIdList(source.consoleIds);
    return sendUserWriteResult(request, result);
}

static esp_err_t handleUsersUpdatePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    const UserRecord *actor = nullptr;
    if (!requireEditUsers(request, &actor) || s_users == nullptr) {
        return ESP_OK;
    }
    UserRecord source{};
    fillUserFromJson(body.c_str(), &source);
    String password;
    extractJsonString(body.c_str(), "password", password);
    const UserWriteResult result =
        s_users->updateUser(actor, source.userName, &source, password.c_str());
    if (result == UserWriteOk && password.length() > 0) {
        hostAuthClearSessionsForUser(source.userName);
    }
    UserStore::freeConsoleIdList(source.consoleIds);
    return sendUserWriteResult(request, result);
}

static esp_err_t handleUsersDelete(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    const UserRecord *actor = nullptr;
    if (!requireEditUsers(request, &actor) || s_users == nullptr) {
        return ESP_OK;
    }
    String userName;
    extractJsonString(body.c_str(), "userName", userName);
    const UserWriteResult result = s_users->deleteUser(actor, userName.c_str());
    if (result == UserWriteOk) {
        hostHttpBroadcastConsolesReload();
        return sendText(request, "200 OK", "text/plain", "Deleted");
    }
    return sendUserWriteResult(request, result);
}

static esp_err_t handleMqttGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    PsramJsonBuffer json;
    json.requireExternalMemory();
    json += "{";
    appendMqttJson(json);
    json += "}";
    return sendJsonBuffer(request, json);
}

static esp_err_t handleMqttPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    String errorText;
    if (!applyMqttJson(body.c_str(), &errorText)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            errorText.length() > 0 ? errorText.c_str() : "Need mqtt settings"
        );
    }
    s_settings->saveMain(false);
    hostMqttProductReloadFromSettings();
    return sendText(request, "200 OK", "text/plain", "Saved. MQTT settings applied.");
}

static esp_err_t handleEmailGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    PsramJsonBuffer json;
    json.requireExternalMemory();
    json += "{";
    appendEmailJson(json, false);
    json += "}";
    return sendJsonBuffer(request, json);
}

static esp_err_t handleEmailPost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    String errorText;
    if (!applyEmailJson(body.c_str(), &errorText, true)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            errorText.length() > 0 ? errorText.c_str() : "Need email settings"
        );
    }
    s_settings->saveMain(false);
    if (s_emailSender != nullptr) {
        s_emailSender->requestAccountCheck();
    }
    return sendText(request, "200 OK", "text/plain", "Saved. E-mail settings applied.");
}

static esp_err_t handleZigbeeGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    GlobalSettings *settings = s_settings->getSettings();
    char json[96];
    snprintf(
        json,
        sizeof(json),
        "{\"channel\":%u,\"permitJoinOnBootSec\":%u}",
        (unsigned)settings->zigbee.channel,
        (unsigned)settings->zigbee.permitJoinOnBootSec
    );
    return sendText(request, "200 OK", "application/json", json);
}

static esp_err_t handleZigbeePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    int channel = DEFAULT_ZIGBEE_CHANNEL;
    int permitJoinOnBootSec = DEFAULT_PERMIT_JOIN_SEC;
    if (!extractJsonInt(body.c_str(), "channel", channel)
        || !extractJsonInt(body.c_str(), "permitJoinOnBootSec", permitJoinOnBootSec)) {
        return sendText(request, "400 Bad Request", "text/plain", "Need channel, permitJoinOnBootSec");
    }
    if (channel < 11 || channel > 26) {
        return sendText(request, "400 Bad Request", "text/plain", "channel must be 11-26");
    }
    if (permitJoinOnBootSec < 0 || permitJoinOnBootSec > 254) {
        return sendText(request, "400 Bad Request", "text/plain", "permitJoinOnBootSec must be 0-254");
    }
    GlobalSettings *settings = s_settings->getSettings();
    settings->zigbee.channel = (uint8_t)channel;
    settings->zigbee.permitJoinOnBootSec = (uint8_t)permitJoinOnBootSec;
    s_settings->saveMain(false);
    return sendText(request, "200 OK", "text/plain", "Saved. ZigBee settings applied.");
}

static esp_err_t handleHardwareGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    PsramJsonBuffer json;
    json.requireExternalMemory();
    char digits[24];
    json += "{\"spiSpeedHz\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)s_settings->spiSpeedHz());
    json += digits;
    json += ",\"rfUpdateSpiSpeedHz\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)s_settings->rfUpdateSpiSpeedHz());
    json += digits;
    json += ",\"blueLedBrightness\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->blueLedBrightness());
    json += digits;
    json += ",\"greenLedBrightness\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->greenLedBrightness());
    json += digits;
    json += ",\"historyMaxStoreDays\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->historyMaxStoreDays());
    json += digits;
    json += ",\"historySweepIntervalMin\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->historySweepIntervalMin());
    json += digits;
    json += ",\"historyMaxSizeKiB\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->historyMaxSizeKiB());
    json += digits;
    json += ",\"historyMaxSizeKiBMax\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)HISTORY_MAX_SIZE_KIB_MAX);
    json += digits;
    json += ",\"historyEntrySize\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->historyEntrySize());
    json += digits;
#if defined(BOARD_HOST_P4)
    json += ",\"historySdBackupIntervalMin\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->historySdBackupIntervalMin());
    json += digits;
#else
    json += ",\"historyPersistFlash\":";
    json += s_settings->historyPersistFlash() ? "true" : "false";
    json += ",\"historyFlashBackupIntervalMin\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->historyFlashBackupIntervalMin());
    json += digits;
#endif
    json += ",\"sdCardUsable\":";
    json += s_sdCard.usable() ? "true" : "false";
    json += ",\"lowMemoryThresholdKb\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->lowMemoryThresholdKb());
    json += digits;
    json += ",\"wsBroadcastRateLimitMs\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->wsBroadcastRateLimitMs());
    json += digits;
    json += ",\"statusBroadcastMinIntervalMs\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->statusBroadcastMinIntervalMs());
    json += digits;
    json += ",\"timeZoneUtcOffsetMin\":";
    snprintf(digits, sizeof(digits), "%d", (int)s_settings->timeZoneUtcOffsetMin());
    json += digits;
    json += ",\"bornIntervalMin\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)s_settings->getSettings()->mqtt.bornIntervalMin);
    json += digits;
    json += "}";
    return sendJsonBuffer(request, json);
}

static esp_err_t handleHardwarePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    int spiSpeedHz = DEFAULT_SPI_SPEED_HZ;
    int rfUpdateSpiSpeedHz = DEFAULT_RF_UPDATE_SPI_SPEED_HZ;
    int blueLedBrightness = DEFAULT_LED_BRIGHTNESS_PERCENT;
    int greenLedBrightness = DEFAULT_LED_BRIGHTNESS_PERCENT;
    if (!extractJsonInt(body.c_str(), "spiSpeedHz", spiSpeedHz)
        || !extractJsonInt(body.c_str(), "blueLedBrightness", blueLedBrightness)
        || !extractJsonInt(body.c_str(), "greenLedBrightness", greenLedBrightness)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            "Need spiSpeedHz, blueLedBrightness, greenLedBrightness"
        );
    }
    extractJsonInt(body.c_str(), "rfUpdateSpiSpeedHz", rfUpdateSpiSpeedHz);
    const uint32_t clamped = SettingsManager::clampSpiSpeedHz((uint32_t)spiSpeedHz);
    if (clamped != (uint32_t)spiSpeedHz) {
        return sendText(request, "400 Bad Request", "text/plain", "spiSpeedHz must be 100000-40000000");
    }
    const uint32_t rfUpdateClamped =
        SettingsManager::clampRfUpdateSpiSpeedHz((uint32_t)rfUpdateSpiSpeedHz);
    if (rfUpdateClamped != (uint32_t)rfUpdateSpiSpeedHz) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            "rfUpdateSpiSpeedHz must be 100k/200k/500k/1M/2M"
        );
    }
    if (blueLedBrightness < LED_BRIGHTNESS_PERCENT_MIN || blueLedBrightness > LED_BRIGHTNESS_PERCENT_MAX
        || greenLedBrightness < LED_BRIGHTNESS_PERCENT_MIN
        || greenLedBrightness > LED_BRIGHTNESS_PERCENT_MAX) {
        return sendText(request, "400 Bad Request", "text/plain", "LED brightness must be 1-100");
    }
    int historyMaxStoreDays = s_settings->historyMaxStoreDays();
    int historySweepIntervalMin = s_settings->historySweepIntervalMin();
    int historyMaxSizeKiB = s_settings->historyMaxSizeKiB();
    int historyEntrySize = s_settings->historyEntrySize();
    int historySdBackupIntervalMin = s_settings->historySdBackupIntervalMin();
    int lowMemoryThresholdKb = s_settings->lowMemoryThresholdKb();
    int wsBroadcastRateLimitMs = s_settings->wsBroadcastRateLimitMs();
    int statusBroadcastMinIntervalMs = s_settings->statusBroadcastMinIntervalMs();
    const bool haveHistoryDays = extractJsonInt(body.c_str(), "historyMaxStoreDays", historyMaxStoreDays);
    const bool haveHistorySweep =
        extractJsonInt(body.c_str(), "historySweepIntervalMin", historySweepIntervalMin);
    const bool haveHistorySize = extractJsonInt(body.c_str(), "historyMaxSizeKiB", historyMaxSizeKiB);
    bool haveHistoryEntry = extractJsonInt(body.c_str(), "historyEntrySize", historyEntrySize);
    const bool haveHistorySdBackup =
        extractJsonInt(body.c_str(), "historySdBackupIntervalMin", historySdBackupIntervalMin);
    bool historyPersistFlash = s_settings->historyPersistFlash();
    int historyFlashBackupIntervalMin = s_settings->historyFlashBackupIntervalMin();
    const bool haveHistoryPersistFlash =
        extractJsonBool(body.c_str(), "historyPersistFlash", historyPersistFlash);
    const bool haveHistoryFlashBackup =
        extractJsonInt(body.c_str(), "historyFlashBackupIntervalMin", historyFlashBackupIntervalMin);
    const bool haveLowMemoryThreshold =
        extractJsonInt(body.c_str(), "lowMemoryThresholdKb", lowMemoryThresholdKb);
    const bool haveWsBroadcastRateLimitMs =
        extractJsonInt(body.c_str(), "wsBroadcastRateLimitMs", wsBroadcastRateLimitMs);
    const bool haveStatusBroadcastMinIntervalMs = extractJsonInt(
        body.c_str(),
        "statusBroadcastMinIntervalMs",
        statusBroadcastMinIntervalMs
    );
    int timeZoneUtcOffsetMin = s_settings->timeZoneUtcOffsetMin();
    const bool isExtenderRole =
        s_interconnect != nullptr && s_interconnect->settings().role == InterconnectRoleExtender;
    const bool haveTimeZoneUtcOffsetMin =
        !isExtenderRole && extractJsonInt(body.c_str(), "timeZoneUtcOffsetMin", timeZoneUtcOffsetMin);
    if (haveHistoryDays) {
        historyMaxStoreDays = clampSignedToRange(
            historyMaxStoreDays,
            HISTORY_MAX_STORE_DAYS_MIN,
            HISTORY_MAX_STORE_DAYS_MAX
        );
    }
    if (haveHistorySweep) {
        historySweepIntervalMin = clampSignedToRange(
            historySweepIntervalMin,
            HISTORY_SWEEP_INTERVAL_MIN_MIN,
            HISTORY_SWEEP_INTERVAL_MIN_MAX
        );
    }
    if (haveHistorySize) {
        historyMaxSizeKiB = clampSignedToRange(
            historyMaxSizeKiB,
            (int)HISTORY_MAX_SIZE_KIB_MIN,
            (int)HISTORY_MAX_SIZE_KIB_MAX
        );
    }
    if (haveHistoryEntry) {
        historyEntrySize = nearestHistoryEntrySize(historyEntrySize);
    } else if (jsonObjectHasKey(body.c_str(), "historyEntrySize")) {
        historyEntrySize = DEFAULT_HISTORY_ENTRY_SIZE;
        haveHistoryEntry = true;
    }
    if (haveHistorySdBackup) {
        historySdBackupIntervalMin = clampSignedToRange(
            historySdBackupIntervalMin,
            HISTORY_SD_BACKUP_INTERVAL_MIN_MIN,
            HISTORY_SD_BACKUP_INTERVAL_MIN_MAX
        );
    }
    if (haveHistoryFlashBackup) {
        historyFlashBackupIntervalMin = clampSignedToRange(
            historyFlashBackupIntervalMin,
            HISTORY_FLASH_BACKUP_INTERVAL_MIN_MIN,
            HISTORY_FLASH_BACKUP_INTERVAL_MIN_MAX
        );
    }
    if (haveLowMemoryThreshold
        && (lowMemoryThresholdKb < LOW_MEMORY_THRESHOLD_KB_MIN
            || lowMemoryThresholdKb > LOW_MEMORY_THRESHOLD_KB_MAX)) {
        return sendText(request, "400 Bad Request", "text/plain", "lowMemoryThresholdKb must be 10-32");
    }
    if (haveWsBroadcastRateLimitMs
        && (wsBroadcastRateLimitMs < WS_BROADCAST_RATE_LIMIT_MS_MIN
            || wsBroadcastRateLimitMs > WS_BROADCAST_RATE_LIMIT_MS_MAX)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            "wsBroadcastRateLimitMs must be 11-3000"
        );
    }
    if (haveStatusBroadcastMinIntervalMs
        && (statusBroadcastMinIntervalMs < STATUS_BROADCAST_MIN_INTERVAL_MS_MIN
            || statusBroadcastMinIntervalMs > STATUS_BROADCAST_MIN_INTERVAL_MS_MAX)) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            "statusBroadcastMinIntervalMs must be 100-10000"
        );
    }

    s_settings->setSpiSpeedHz(clamped);
    s_settings->setRfUpdateSpiSpeedHz(rfUpdateClamped);
    s_settings->setLedBrightness((uint8_t)blueLedBrightness, (uint8_t)greenLedBrightness);
    if (haveHistoryDays) {
        s_settings->setHistoryMaxStoreDays((uint8_t)historyMaxStoreDays);
    }
    if (haveHistorySweep) {
        s_settings->setHistorySweepIntervalMin((uint8_t)historySweepIntervalMin);
    }
    if (haveHistorySize) {
        s_settings->setHistoryMaxSizeKiB((uint16_t)historyMaxSizeKiB);
    }
    if (haveHistoryEntry) {
        s_settings->setHistoryEntrySize((uint16_t)historyEntrySize);
    }
    if (haveHistorySdBackup) {
        s_settings->setHistorySdBackupIntervalMin((uint16_t)historySdBackupIntervalMin);
    }
#if !defined(BOARD_HOST_P4)
    if (haveHistoryPersistFlash || haveHistorySize) {
        s_settings->setHistoryPersistFlash(historyPersistFlash);
    }
    if (haveHistoryFlashBackup) {
        s_settings->setHistoryFlashBackupIntervalMin((uint16_t)historyFlashBackupIntervalMin);
    }
#else
    (void)historyPersistFlash;
    (void)haveHistoryPersistFlash;
#endif
    if (haveLowMemoryThreshold) {
        s_settings->setLowMemoryThresholdKb((uint16_t)lowMemoryThresholdKb);
        hostFailsafeSetThresholdKb((uint16_t)lowMemoryThresholdKb);
    }
    if (haveWsBroadcastRateLimitMs) {
        s_settings->setWsBroadcastRateLimitMs((uint16_t)wsBroadcastRateLimitMs);
    }
    if (haveStatusBroadcastMinIntervalMs) {
        s_settings->setStatusBroadcastMinIntervalMs((uint16_t)statusBroadcastMinIntervalMs);
    }
    if (haveTimeZoneUtcOffsetMin) {
        s_settings->setTimeZoneUtcOffsetMin(
            SettingsManager::clampTimeZoneUtcOffsetMin(timeZoneUtcOffsetMin)
        );
    }
    int bornIntervalMin = s_settings->getSettings()->mqtt.bornIntervalMin;
    if (extractJsonInt(body.c_str(), "bornIntervalMin", bornIntervalMin)) {
        s_settings->getSettings()->mqtt.bornIntervalMin =
            (uint8_t)clampBornIntervalMin(bornIntervalMin);
    }
    s_settings->saveMain(false);
    STATUS_RGB.setColorBrightness(s_settings->blueLedBrightness(), s_settings->greenLedBrightness());
    INTER_CHIP_HOST.pushLedBrightness(
        s_settings->blueLedBrightness(),
        s_settings->greenLedBrightness()
    );
    if (s_history != nullptr) {
        s_history->setRetention(
            s_settings->historyMaxStoreDays(),
            s_settings->historySweepIntervalMin()
        );
        s_history->setSdBackupIntervalMin(s_settings->historySdBackupIntervalMin());
        s_history->setFlashPersist(
            s_settings->historyPersistFlash(),
            s_settings->historyFlashBackupIntervalMin()
        );
    }
    return sendText(request, "200 OK", "text/plain", "Saved");
}

static esp_err_t handleDatetimeGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    const time_t nowUnix = time(nullptr);
    char routerDateTime[32] = "—";
    if (HistoryStore::clockIsSane(nowUnix)) {
        struct tm timeInfo = {};
        if (localtime_r(&nowUnix, &timeInfo) != nullptr) {
            snprintf(
                routerDateTime,
                sizeof(routerDateTime),
                "%02d-%02d-%04d %02d:%02d:%02d",
                timeInfo.tm_mday,
                timeInfo.tm_mon + 1,
                timeInfo.tm_year + 1900,
                timeInfo.tm_hour,
                timeInfo.tm_min,
                timeInfo.tm_sec
            );
        }
    }
    char json[384];
    snprintf(
        json,
        sizeof(json),
        "{\"routerDateTime\":\"%s\",\"ntpAccessible\":%s,\"timeZoneUtcOffsetMin\":%d,"
        "\"historyIngestMode\":\"%s\",\"manualSetAllowed\":%s}",
        routerDateTime,
        hostWallClockNtpAccessible() ? "true" : "false",
        (int)s_settings->timeZoneUtcOffsetMin(),
        s_history != nullptr ? s_history->ingestMode() : "suspended: no date",
        hostWallClockNtpAccessible() ? "false" : "true"
    );
    return sendText(request, "200 OK", "application/json", json);
}

static bool parseRouterDateTimeLocal(const char *text, time_t *outUnix) {
    if (text == nullptr || outUnix == nullptr) {
        return false;
    }
    int day = 0;
    int month = 0;
    int year = 0;
    int hour = 0;
    int minute = 0;
    int second = 0;
    if (sscanf(text, "%d-%d-%d %d:%d:%d", &day, &month, &year, &hour, &minute, &second) != 6) {
        return false;
    }
    if (year < 2023 || month < 1 || month > 12 || day < 1 || day > 31
        || hour < 0 || hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 59) {
        return false;
    }
    struct tm timeInfo = {};
    timeInfo.tm_mday = day;
    timeInfo.tm_mon = month - 1;
    timeInfo.tm_year = year - 1900;
    timeInfo.tm_hour = hour;
    timeInfo.tm_min = minute;
    timeInfo.tm_sec = second;
    timeInfo.tm_isdst = -1;
    const time_t unixSec = mktime(&timeInfo);
    if (unixSec == (time_t)-1 || !HistoryStore::clockIsSane(unixSec)) {
        return false;
    }
    *outUnix = unixSec;
    return true;
}

static esp_err_t handleDatetimePost(httpd_req_t *request) {
    PsramJsonBuffer body;
    if (!readBodyPsram(request, &body)) {
        return ESP_OK;
    }
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    int timeZoneUtcOffsetMin = s_settings->timeZoneUtcOffsetMin();
    const bool isExtenderRole =
        s_interconnect != nullptr && s_interconnect->settings().role == InterconnectRoleExtender;
    const bool haveTimeZone =
        !isExtenderRole && extractJsonInt(body.c_str(), "timeZoneUtcOffsetMin", timeZoneUtcOffsetMin);
    if (haveTimeZone) {
        const int16_t clampedTimeZone =
            SettingsManager::clampTimeZoneUtcOffsetMin(timeZoneUtcOffsetMin);
        s_settings->setTimeZoneUtcOffsetMin(clampedTimeZone);
        const int hours = clampedTimeZone / 60;
        const int minsAbs =
            clampedTimeZone >= 0 ? (clampedTimeZone % 60) : (-(clampedTimeZone % 60));
        char tz[24];
        if (minsAbs == 0) {
            snprintf(tz, sizeof(tz), "UTC%+d", -hours);
        } else {
            snprintf(tz, sizeof(tz), "UTC%+d:%02d", -hours, minsAbs);
        }
        setenv("TZ", tz, 1);
        tzset();
    }

    String dateTimeText;
    const bool haveDateTime = extractJsonString(body.c_str(), "routerDateTime", dateTimeText);
    if (haveDateTime) {
        // Time zone stays editable on Main even when NTP is synced; only manual clock is blocked.
        if (hostWallClockNtpAccessible()) {
            return sendText(
                request,
                "409 Conflict",
                "text/plain",
                "NTP is accessible; manual date/time is disabled"
            );
        }
        time_t unixSec = 0;
        if (!parseRouterDateTimeLocal(dateTimeText.c_str(), &unixSec)) {
            return sendText(
                request,
                "400 Bad Request",
                "text/plain",
                "Need routerDateTime as dd-MM-yyyy HH:mm:ss"
            );
        }
        if (!hostWallClockSetManualUnix(unixSec)) {
            return sendText(request, "400 Bad Request", "text/plain", "Failed to set date/time");
        }
    } else if (!haveTimeZone) {
        return sendText(
            request,
            "400 Bad Request",
            "text/plain",
            "Need routerDateTime and/or timeZoneUtcOffsetMin"
        );
    }
    if (haveTimeZone || haveDateTime) {
        s_settings->saveMain(false);
    }
    return sendText(request, "200 OK", "text/plain", "Saved");
}

static esp_err_t handleLogGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false)) {
        return ESP_OK;
    }
    size_t start = 0;
    size_t length = 0;
    LOGGER.snapshotRingTail(Logger::kWebViewMaxBytes, &start, &length);
    char *buffer = static_cast<char *>(hostPsramAlloc(length + 1));
    if (buffer == nullptr && length > 0) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    if (length == 0) {
        httpd_resp_set_type(request, "text/plain");
        httpd_resp_set_hdr(request, "Cache-Control", "no-store");
        return httpd_resp_send(request, "", 0);
    }
    const size_t copied = LOGGER.copyRingSlice(start, length, 0, buffer, length);
    buffer[copied] = '\0';
    httpd_resp_set_type(request, "text/plain");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    const esp_err_t err = httpd_resp_send(request, buffer, copied);
    hostPsramFree(buffer);
    return err;
}

static esp_err_t handleLogDownloadGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false)) {
        return ESP_OK;
    }
    size_t start = 0;
    size_t length = 0;
    LOGGER.snapshotRing(&start, &length);
    char *buffer = static_cast<char *>(hostPsramAlloc(length + 1));
    if (buffer == nullptr && length > 0) {
        return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
    }
    char capacityHdr[24];
    char usedHdr[24];
    snprintf(capacityHdr, sizeof(capacityHdr), "%lu", (unsigned long)LOGGER.ringCapacityBytes());
    snprintf(usedHdr, sizeof(usedHdr), "%lu", (unsigned long)length);
    httpd_resp_set_type(request, "text/plain");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    httpd_resp_set_hdr(request, "Content-Disposition", "attachment; filename=\"z2m-log.txt\"");
    httpd_resp_set_hdr(request, "X-Log-Ring-Capacity", capacityHdr);
    httpd_resp_set_hdr(request, "X-Log-Ring-Used", usedHdr);
    if (length == 0) {
        return httpd_resp_send(request, "", 0);
    }
    const size_t copied = LOGGER.copyRingSlice(start, length, 0, buffer, length);
    const esp_err_t err = httpd_resp_send(request, buffer, copied);
    hostPsramFree(buffer);
    return err;
}

static esp_err_t handleRebootPost(httpd_req_t *request) {
    if (!requireSignedIn(request, true) || s_settings == nullptr) {
        return ESP_OK;
    }
    s_settings->requestRestart();
    return sendText(request, "200 OK", "text/plain", "Reboot scheduled.");
}

static esp_err_t handleDevicesFoundGet(httpd_req_t *request) {
    if (!requireSignedIn(request, false)) {
        return ESP_OK;
    }
    return sendJsonBuffer(request, hostDeviceSearchFoundJson());
}

static esp_err_t handleFirmwareUpdateStatusGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true)) {
        return ESP_OK;
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    const String json = FIRMWARE_OTA.statusJson();
    return httpd_resp_send(request, json.c_str(), json.length());
}

static esp_err_t handleSlaveResetPauseGet(httpd_req_t *request) {
    if (!requireSignedIn(request, true)) {
        return ESP_OK;
    }
    const bool active = INTER_CHIP_HOST.isSlaveResetPaused();
    const uint32_t remainingMs = INTER_CHIP_HOST.slaveResetPauseRemainingMs();
    char json[96];
    snprintf(
        json,
        sizeof(json),
        "{\"active\":%s,\"remainingMs\":%lu}",
        active ? "true" : "false",
        (unsigned long)remainingMs
    );
    return sendText(request, "200 OK", "application/json", json);
}

static esp_err_t ledWrappedUriHandler(httpd_req_t *request) {
    auto *inner = reinterpret_cast<esp_err_t (*)(httpd_req_t *)>(request->user_ctx);
    // Match the old AsyncWebServer response behavior: close each HTTP connection
    // after its response instead of accumulating idle keep-alive sessions.
    httpd_resp_set_hdr(request, "Connection", "close");
    httpd_resp_set_hdr(request, kHostBootIdHeader, hostBootId());
    STATUS_RGB.beginWebRequest();
    const esp_err_t err = inner != nullptr ? inner(request) : ESP_FAIL;
    STATUS_RGB.endWebRequest();
    return err;
}

static void registerUri(httpd_handle_t server, const char *uri, httpd_method_t method, esp_err_t (*handler)(httpd_req_t *)) {
    httpd_uri_t route = {};
    route.uri = uri;
    route.method = method;
    route.handler = ledWrappedUriHandler;
    route.user_ctx = reinterpret_cast<void *>(handler);
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &route));
}

bool hostProductBegin(void) {
    LOGGER.begin();
    LOGGER.setRoleLabel("host");
    hostWallClockNoteBootRetention();

    // With CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE, a new OTA image boots once as
    // PENDING_VERIFY. Confirm here so a later reboot does not roll back.
    {
        const esp_partition_t *running = esp_ota_get_running_partition();
        esp_ota_img_states_t otaState = ESP_OTA_IMG_UNDEFINED;
        if (running != nullptr
            && esp_ota_get_state_partition(running, &otaState) == ESP_OK
            && otaState == ESP_OTA_IMG_PENDING_VERIFY) {
            const esp_err_t markErr = esp_ota_mark_app_valid_cancel_rollback();
            if (markErr == ESP_OK) {
                LOGGER.info("OTA image marked valid (rollback cancelled)");
            } else {
                LOGGER.warning(
                    String("OTA mark valid failed: ") + esp_err_to_name(markErr)
                );
            }
        }
    }

    s_settings = new SettingsManager();
    s_settings->readSettings();

    // Load interconnect early so Extender can skip devices, history, and other configs
    // (Arduino main.cpp parity).
    s_interconnect = new InterconnectStore();
    s_interconnect->begin(true);
    const bool loadOperatorFeatureStores =
        s_interconnect->settings().role != InterconnectRoleExtender;
    if (loadOperatorFeatureStores) {
        s_settings->loadDeviceFile();
    } else {
        s_settings->deviceMap()->clearAll();
        LOGGER.info("Device list skipped on Extender");
    }

    s_users = new UserStore();
    s_users->begin(true);

    s_consoles = new ConsoleStore();
    s_consoles->begin(loadOperatorFeatureStores);

    s_automations = new AutomationStore();
    s_automations->setDeviceMap(s_settings->deviceMap());
    s_automations->begin(loadOperatorFeatureStores);

    s_scenes = new SceneStore();
    s_scenes->begin(loadOperatorFeatureStores);

    s_cameras = new CameraStore();
    s_cameras->begin(loadOperatorFeatureStores);

    s_routerIc = new RouterInterconnect(s_interconnect);
    hostInterconnectMainSetRouter(s_routerIc);
    s_routerIc->setLiveChangedHandler([]() {
        hostHttpBroadcastInterconnectLive();
    });

    hostFailsafeSetThresholdKb(s_settings->lowMemoryThresholdKb());

    STATUS_RGB.begin();
    STATUS_RGB.setColorBrightness(s_settings->blueLedBrightness(), s_settings->greenLedBrightness());
    STATUS_RGB.setReadyGreen(false);
    STATUS_RGB.setBootHeld(true);
    s_cpuUsage.begin();
    hostDeviceSearchBegin();
    hostDeviceOnlineBegin();
    // RouterInterconnect::begin() (WiFiServer + outbound worker) waits until after
    // beginWifiFromSettings() in app_main — lwIP tcpip mbox is not valid yet.
    // SD probe runs after ESP-Hosted is up (hostProductProbeSdAfterWifi) so slot 0
    // LDO/power is not racing Hosted's SDMMC host bring-up on slot 1.
    if (s_scenes != nullptr) {
        s_scenes->setSdBackend(&s_sdCard);
    }

    s_history = new HistoryStore();
    if (loadOperatorFeatureStores) {
        if (!s_history->begin(s_settings->historyMaxSizeKiB(), s_settings->historyEntrySize())) {
            LOGGER.warning("History store slab unavailable");
        } else {
            {
                const size_t freeInternal =
                    heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
                const size_t freeSpiram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
                const size_t largestSpiram =
                    heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
                ESP_LOGI(
                    kLogTag,
                    "After history begin: freeInternal=%u freeSPIRAM=%u largestSPIRAM=%u historyKiB=%u",
                    (unsigned)freeInternal,
                    (unsigned)freeSpiram,
                    (unsigned)largestSpiram,
                    (unsigned)s_settings->historyMaxSizeKiB()
                );
            }
            s_history->setRetention(
                s_settings->historyMaxStoreDays(),
                s_settings->historySweepIntervalMin()
            );
            s_history->setSdBackend(&s_sdCard);
            s_history->setDeviceMap(s_settings->deviceMap());
            s_history->setSdBackupIntervalMin(s_settings->historySdBackupIntervalMin());
            s_history->setFlashPersist(
                s_settings->historyPersistFlash(),
                s_settings->historyFlashBackupIntervalMin()
            );
            ZIGBEE_SPI_PROXY.setHistoryStore(s_history);
#if !defined(BOARD_HOST_P4)
            // S3: LittleFS/flash persist — restore now. P4 waits for SD probe.
            if (s_history->snapshotFilePresent()) {
                if (s_history->restoreSnapshot()) {
                    LOGGER.info("History snapshot restored from LittleFS");
                } else {
                    LOGGER.warning("History snapshot restore failed; discarding");
                    s_history->discardSnapshotFile();
                }
            }
            s_history->syncSeriesFromDevices(s_settings->deviceMap());
            ZIGBEE_SPI_PROXY.retainRegisteredTelemetry(s_settings->deviceMap());
            ZIGBEE_SPI_PROXY.seedLiveCacheFromHistory(s_history);
#endif
        }
    } else {
        LOGGER.info("History store skipped on Extender");
        ZIGBEE_SPI_PROXY.retainRegisteredTelemetry(s_settings->deviceMap());
    }
    // Arduino: persistSnapshot in setPreRestartHandler before ESP.restart.
    // Without this, full-restore imports RAM-only then reboot wipes history.
    s_settings->setPreRestartHandler([]() {
        if (s_history == nullptr || !s_history->available()) {
            return;
        }
        if (!s_history->persistSnapshot()) {
            LOGGER.warning("History snapshot flush skipped or failed");
        } else {
            LOGGER.info(
                s_history->persistOnSd()
                    ? "History snapshot saved to SD before restart"
                    : "History snapshot saved to LittleFS before restart"
            );
        }
    });

    s_emailSender = new EmailSender(s_settings);
    s_automationEngine = new AutomationEngine();
    actionCommandQueue.begin();
    actionCommandQueue.setHandlers(
        hostDeviceApplyCommandImmediate,
        [](const AutomationAction *action, uint8_t depth) {
            if (s_automationEngine != nullptr) {
                s_automationEngine->applyQueuedAction(action, depth);
            }
        }
    );
    s_automationEngine->begin(
        s_automations,
        &ZIGBEE_SPI_PROXY,
        s_settings->deviceMap(),
        hostDeviceApplyCommandImmediate,
        s_emailSender,
        s_cameras
    );
    ZIGBEE_SPI_PROXY.setLightStateHandler(
        [](const char *message, const uint8_t ieee[8], uint8_t endpoint, uint16_t /*shortAddr*/) {
            if (s_settings == nullptr || message == nullptr) {
                return;
            }
            DeviceTopicEntry *entry = s_settings->deviceMap()->findByIeee(ieee);
            if (entry == nullptr) {
                return;
            }
            hostMqttProductPublishDeviceState(entry, message, endpoint);
        }
    );
    ZIGBEE_SPI_PROXY.setDeviceLiveChangedHandler([](const uint8_t ieee[8]) {
        hostHttpNotifyDeviceLiveChanged(ieee);
    });
    ZIGBEE_SPI_PROXY.setBootPermitJoinSecProvider([]() -> uint8_t {
        SettingsManager *settings = hostProductSettingsManager();
        return settings != nullptr ? settings->getSettings()->zigbee.permitJoinOnBootSec : 0;
    });
    ZIGBEE_SPI_PROXY.armBootPermitJoin();
    ZIGBEE_SPI_PROXY.setStatusValueChangedHandler(
        [](const uint8_t ieee[8],
           uint8_t endpoint,
           uint16_t clusterOr0,
           const char *newState,
           bool valueChanged) {
            if (s_automationEngine != nullptr) {
                s_automationEngine->onStatusChanged(
                    ieee,
                    endpoint,
                    clusterOr0,
                    newState,
                    valueChanged
                );
            }
            if (s_settings != nullptr && newState != nullptr) {
                DeviceTopicEntry *entry = s_settings->deviceMap()->findByIeee(ieee);
                if (entry != nullptr) {
                    hostMqttProductPublishDeviceState(entry, newState, endpoint);
                }
            }
        }
    );

    ESP_LOGI(kLogTag, "Product stores ready");
    return true;
}

void hostProductProbeSdAfterWifi(void) {
#if defined(BOARD_HOST_P4)
    s_sdCard.beginBootProbe();
    if (s_sdCard.usable() && s_settings != nullptr && s_settings->historyPersistFlash()) {
        s_settings->setHistoryPersistFlash(false);
        s_settings->saveMain(false);
        LOGGER.info("History flash persist forced off because SD card is present");
    }
    if (s_history != nullptr && s_history->available() && s_settings != nullptr) {
        s_history->setSdBackend(&s_sdCard);
        s_history->setDeviceMap(s_settings->deviceMap());
        s_history->setSdBackupIntervalMin(s_settings->historySdBackupIntervalMin());
        s_history->setFlashPersist(
            s_settings->historyPersistFlash(),
            s_settings->historyFlashBackupIntervalMin()
        );
        // Arduino main.cpp: restoreSnapshot after SD boot probe, before seed.
        if (s_history->snapshotFilePresent()) {
            if (s_history->restoreSnapshot()) {
                LOGGER.info(
                    s_history->persistOnSd()
                        ? "History snapshot restored from SD"
                        : "History snapshot restored from LittleFS"
                );
            } else {
                LOGGER.warning("History snapshot restore failed; discarding");
                s_history->discardSnapshotFile();
            }
        }
        s_history->syncSeriesFromDevices(s_settings->deviceMap());
        ZIGBEE_SPI_PROXY.retainRegisteredTelemetry(s_settings->deviceMap());
        ZIGBEE_SPI_PROXY.seedLiveCacheFromHistory(s_history);
    }
#endif
}

void hostProductRegisterRoutes(httpd_handle_t server) {
    if (server == nullptr) {
        return;
    }
    registerUri(server, "/api/consoles", HTTP_GET, handleConsolesGet);
    registerUri(server, "/api/consoles/store", HTTP_GET, handleConsolesStoreGet);
    registerUri(server, "/api/consoles/mine", HTTP_GET, handleConsolesMineGet);
    registerUri(server, "/api/consoles/restore", HTTP_POST, handleConsolesRestorePost);
    registerUri(server, "/api/automations", HTTP_GET, handleAutomationsGet);
    registerUri(server, "/api/automations/store", HTTP_GET, handleAutomationsStoreGet);
    registerUri(server, "/api/automations/restore", HTTP_POST, handleAutomationsRestorePost);
    registerUri(server, "/api/scenes", HTTP_GET, handleScenesGet);
    registerUri(server, "/api/scenes/store", HTTP_GET, handleScenesStoreGet);
    registerUri(server, "/api/scenes/restore", HTTP_POST, handleScenesRestorePost);
    registerUri(server, "/api/cameras", HTTP_GET, handleCamerasGet);
    registerUri(server, "/api/cameras/store", HTTP_GET, handleCamerasStoreGet);
    registerUri(server, "/api/cameras/restore", HTTP_POST, handleCamerasRestorePost);
    registerUri(server, "/api/devices", HTTP_GET, handleDevicesGet);
    registerUri(server, "/api/devices/store", HTTP_GET, handleDevicesStoreGet);
    registerUri(server, "/api/devices/found", HTTP_GET, handleDevicesFoundGet);
    registerUri(server, "/api/history", HTTP_GET, handleHistoryGet);
    registerUri(server, "/api/settings/export", HTTP_GET, handleSettingsExportGet);
    registerUri(server, "/api/settings/restore", HTTP_POST, handleSettingsRestorePost);
    registerUri(server, "/api/wifi", HTTP_GET, handleWifiGet);
    registerUri(server, "/api/wifi", HTTP_POST, handleWifiPost);
    registerUri(server, "/api/mqtt", HTTP_GET, handleMqttGet);
    registerUri(server, "/api/mqtt", HTTP_POST, handleMqttPost);
    registerUri(server, "/api/email", HTTP_GET, handleEmailGet);
    registerUri(server, "/api/email", HTTP_POST, handleEmailPost);
    registerUri(server, "/api/zigbee", HTTP_GET, handleZigbeeGet);
    registerUri(server, "/api/zigbee", HTTP_POST, handleZigbeePost);
    registerUri(server, "/api/hardware", HTTP_GET, handleHardwareGet);
    registerUri(server, "/api/hardware", HTTP_POST, handleHardwarePost);
    registerUri(server, "/api/datetime", HTTP_GET, handleDatetimeGet);
    registerUri(server, "/api/datetime", HTTP_POST, handleDatetimePost);
    registerUri(server, "/api/log", HTTP_GET, handleLogGet);
    registerUri(server, "/api/log/download", HTTP_GET, handleLogDownloadGet);
    registerUri(server, "/api/reboot", HTTP_POST, handleRebootPost);
    registerUri(server, "/api/firmware/update/status", HTTP_GET, handleFirmwareUpdateStatusGet);
    registerUri(server, "/update", HTTP_POST, hostProductHandleFirmwareUploadPost);
    registerUri(server, "/api/slave-reset-pause", HTTP_GET, handleSlaveResetPauseGet);
    registerUri(server, "/api/interconnect", HTTP_GET, handleInterconnectGet);
    registerUri(server, "/api/interconnect", HTTP_POST, handleInterconnectPost);
    registerUri(server, "/api/theme", HTTP_GET, handleThemeGet);
    registerUri(server, "/api/theme", HTTP_POST, handleThemePost);
    registerUri(server, "/api/version", HTTP_GET, handleVersionGet);
    registerUri(server, "/api/users", HTTP_GET, handleUsersGet);
    registerUri(server, "/api/users", HTTP_POST, handleUsersPost);
    registerUri(server, "/api/users", HTTP_DELETE, handleUsersDelete);
    registerUri(server, "/api/users/update", HTTP_POST, handleUsersUpdatePost);
    hostProductRegisterCrudRoutes(server);
}

UserStore *hostProductUserStore(void) {
    return s_users;
}

ConsoleStore *hostProductConsoleStore(void) {
    return s_consoles;
}

AutomationStore *hostProductAutomationStore(void) {
    return s_automations;
}

SceneStore *hostProductSceneStore(void) {
    return s_scenes;
}

CameraStore *hostProductCameraStore(void) {
    return s_cameras;
}

InterconnectStore *hostProductInterconnectStore(void) {
    return s_interconnect;
}

HistoryStore *hostProductHistoryStore(void) {
    return s_history;
}

const EmailSettings *hostProductEmailSettings(void) {
    if (s_settings == nullptr) {
        return nullptr;
    }
    return &s_settings->getSettings()->email;
}

SettingsManager *hostProductSettingsManager(void) {
    return s_settings;
}

const GlobalSettings *hostProductGlobalSettings(void) {
    if (s_settings == nullptr) {
        return nullptr;
    }
    return s_settings->getSettings();
}

static void countLwipTcpConnections(int *inboundOut, int *outboundOut) {
    int inbound = 0;
    int outbound = 0;
#if LWIP_TCPIP_CORE_LOCKING
    LOCK_TCPIP_CORE();
#endif
    for (struct tcp_pcb *pcb = tcp_active_pcbs; pcb != nullptr; pcb = pcb->next) {
        const tcp_state state = pcb->state;
        if (state != ESTABLISHED && state != CLOSE_WAIT && state != SYN_RCVD && state != SYN_SENT) {
            continue;
        }
        bool isInbound = false;
        if (state != SYN_SENT) {
            for (struct tcp_pcb_listen *listenPcb = tcp_listen_pcbs.listen_pcbs;
                 listenPcb != nullptr;
                 listenPcb = listenPcb->next) {
                if (listenPcb->local_port == pcb->local_port) {
                    isInbound = true;
                    break;
                }
            }
        }
        if (isInbound) {
            inbound++;
        } else {
            outbound++;
        }
    }
#if LWIP_TCPIP_CORE_LOCKING
    UNLOCK_TCPIP_CORE();
#endif
    if (inboundOut != nullptr) {
        *inboundOut = inbound;
    }
    if (outboundOut != nullptr) {
        *outboundOut = outbound;
    }
}

static size_t littleFsFileSizeBytes(const char *path) {
    if (path == nullptr || path[0] == '\0' || !LittleFS.exists(path)) {
        return 0;
    }
    File file = LittleFS.open(path, "r");
    if (!file) {
        return 0;
    }
    const size_t size = file.size();
    file.close();
    return size;
}

static size_t littleFsDirSizeBytes(const char *dirPath) {
    if (dirPath == nullptr || dirPath[0] == '\0') {
        return 0;
    }
    File dir = LittleFS.open(dirPath);
    if (!dir || !dir.isDirectory()) {
        return 0;
    }
    size_t total = 0;
    File entry = dir.openNextFile();
    while (entry) {
        if (!entry.isDirectory()) {
            total += entry.size();
        }
        entry = dir.openNextFile();
    }
    return total;
}

static size_t littleFsConfigSizeBytes() {
    return littleFsFileSizeBytes(DEVICES_STORE_PATH)
        + littleFsFileSizeBytes(USERS_STORE_PATH)
        + littleFsFileSizeBytes(CONSOLES_STORE_PATH)
        + littleFsFileSizeBytes(AUTOMATIONS_STORE_PATH)
        + littleFsFileSizeBytes(CAMERAS_STORE_PATH)
        + littleFsFileSizeBytes(SCENES_STORE_PATH);
}

static constexpr uint32_t kStatusSlowCacheTtlMs = 2000;

static uint32_t statusCacheNowMs() {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static bool statusCacheDue(uint32_t nowMs, uint32_t updatedMs, bool valid) {
    return !valid || (uint32_t)(nowMs - updatedMs) >= kStatusSlowCacheTtlMs;
}

static HostForensicsSnapshot s_statusDiagSnapshot = {};
static bool s_statusDiagCoredumpPresent = false;
static uint32_t s_statusDiagCoredumpSize = 0;
static bool s_statusDiagValid = false;
static uint32_t s_statusDiagUpdatedMs = 0;

static void refreshStatusDiagnosticsCacheIfDue() {
    const uint32_t nowMs = statusCacheNowMs();
    if (!statusCacheDue(nowMs, s_statusDiagUpdatedMs, s_statusDiagValid)) {
        return;
    }
    HostForensicsSnapshot snapshot = {};
    hostForensicsSnapshot(&snapshot);
    uint32_t coredumpSize = 0;
    const bool coredumpPresent = hostForensicsCoredumpInfo(&coredumpSize);
    s_statusDiagSnapshot = snapshot;
    s_statusDiagCoredumpPresent = coredumpPresent;
    s_statusDiagCoredumpSize = coredumpSize;
    s_statusDiagValid = true;
    s_statusDiagUpdatedMs = nowMs;
}

static HistoryStoreStats statusHistoryStatsCached() {
    static HistoryStoreStats cache = {};
    static bool valid = false;
    static uint32_t updatedMs = 0;
    if (s_history == nullptr) {
        return {};
    }
    const uint32_t nowMs = statusCacheNowMs();
    if (statusCacheDue(nowMs, updatedMs, valid)) {
        cache = s_history->stats();
        updatedMs = nowMs;
        valid = true;
    }
    return cache;
}

static void statusFsSizesCached(
    size_t *totalOut,
    size_t *freeOut,
    size_t *configOut,
    size_t *sceneOut
) {
    static bool valid = false;
    static uint32_t updatedMs = 0;
    static size_t cachedTotal = 0;
    static size_t cachedFree = 0;
    static size_t cachedConfig = 0;
    static size_t cachedScene = 0;
    const uint32_t nowMs = statusCacheNowMs();
    if (statusCacheDue(nowMs, updatedMs, valid)) {
        const size_t fsTotal = LittleFS.totalBytes();
        const size_t fsUsed = LittleFS.usedBytes();
        cachedTotal = fsTotal;
        cachedFree = fsTotal > fsUsed ? (fsTotal - fsUsed) : 0;
        cachedConfig = littleFsConfigSizeBytes();
        cachedScene = littleFsDirSizeBytes(SCENE_BAKES_DIR);
        updatedMs = nowMs;
        valid = true;
    }
    if (totalOut != nullptr) {
        *totalOut = cachedTotal;
    }
    if (freeOut != nullptr) {
        *freeOut = cachedFree;
    }
    if (configOut != nullptr) {
        *configOut = cachedConfig;
    }
    if (sceneOut != nullptr) {
        *sceneOut = cachedScene;
    }
}

static PsramJsonBuffer s_statusInterconnectCache;
static bool s_statusInterconnectCacheValid = false;
static uint32_t s_statusInterconnectCacheUpdatedMs = 0;

static const PsramJsonBuffer *statusInterconnectJsonCached() {
    if (s_interconnect == nullptr) {
        return nullptr;
    }
    const uint32_t nowMs = statusCacheNowMs();
    if (statusCacheDue(nowMs, s_statusInterconnectCacheUpdatedMs, s_statusInterconnectCacheValid)) {
        if (s_settings != nullptr) {
            s_interconnect->refreshDeviceCounts(s_settings->deviceMap());
        }
        PsramJsonBuffer fresh =
            s_interconnect->statusJson(hostInterconnectPairingWaitRemainingMs());
        if (fresh.ok() && fresh.length() > 0) {
            s_statusInterconnectCache = std::move(fresh);
            s_statusInterconnectCacheValid = true;
        }
        s_statusInterconnectCacheUpdatedMs = nowMs;
    }
    return s_statusInterconnectCacheValid ? &s_statusInterconnectCache : nullptr;
}

static void appendHostDiagnosticsJson(PsramJsonBuffer *out) {
    refreshStatusDiagnosticsCacheIfDue();
    const HostForensicsSnapshot &snapshot = s_statusDiagSnapshot;
    char digits[32];
    *out += "{\"resetReason\":\"";
    appendJsonEscaped(*out, hostForensicsResetReasonLabel(), 64);
    *out += "\",\"resetReasonCode\":";
    snprintf(digits, sizeof(digits), "%d", snapshot.resetReason);
    *out += digits;
    *out += ",\"resetReasonRaw\":{\"core0\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)snapshot.resetRawCore0);
    *out += digits;
    *out += ",\"core1\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)snapshot.resetRawCore1);
    *out += digits;
    *out += "},\"recordValid\":";
    *out += snapshot.recordValid ? "true" : "false";
    *out += ",\"bootCount\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)snapshot.bootCount);
    *out += digits;
    *out += ",\"lastUptimeMs\":";
    if (snapshot.recordValid) {
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)snapshot.lastUptimeMs);
        *out += digits;
    } else {
        *out += "null";
    }
    *out += ",\"stallCount\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)snapshot.stallCount);
    *out += digits;
    *out += ",\"worstGapMs\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)snapshot.worstGapMs);
    *out += digits;
    *out += ",\"episodes\":[";
    for (size_t index = 0; index < snapshot.episodeCount; index++) {
        const HostForensicsEpisodeView &episode = snapshot.episodes[index];
        if (index > 0) {
            *out += ",";
        }
        *out += "{\"startMs\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)episode.startMs);
        *out += digits;
        *out += ",\"endMs\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)episode.endMs);
        *out += digits;
        *out += ",\"gapMs\":";
        snprintf(digits, sizeof(digits), "%u", (unsigned)episode.gapMs);
        *out += digits;
        *out += ",\"count\":";
        snprintf(digits, sizeof(digits), "%u", (unsigned)episode.count);
        *out += digits;
        *out += ",\"complete\":";
        *out += episode.complete ? "true" : "false";
        *out += ",\"lastCode\":\"";
        appendJsonEscaped(*out, hostForensicsCodeName(episode.lastCode), 48);
        *out += "\"}";
    }
    *out += "],\"onset\":[";
    for (size_t index = 0; index < snapshot.onsetCount; index++) {
        if (index > 0) {
            *out += ",";
        }
        *out += "\"";
        appendJsonEscaped(*out, hostForensicsCodeName(snapshot.onsetCodes[index]), 48);
        *out += "\"";
    }
    *out += "]";
    const uint32_t coredumpSize = s_statusDiagCoredumpSize;
    const bool coredumpPresent = s_statusDiagCoredumpPresent;
    *out += ",\"coredump\":{\"present\":";
    *out += coredumpPresent ? "true" : "false";
    *out += ",\"size\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)coredumpSize);
    *out += digits;
    *out += "}}";
}

bool hostProductBuildGatewayStatusJson(PsramJsonBuffer *out) {
    if (out == nullptr) {
        return false;
    }
    out->clear();
    out->requireExternalMemory();
    if (!out->reserve(2048)) {
        hostLogJsonAllocOom("gateway_status.reserve");
        return false;
    }

    int zigbeeDevices = 0;
    int zigbeeOnline = 0;
    int mqttDevices = 0;
    int mqttOnline = 0;
    if (s_settings != nullptr) {
        DeviceTopicMap *topicMap = s_settings->deviceMap();
        int slotIndex = topicMap->nextUsedIndex(0);
        while (slotIndex >= 0) {
            DeviceTopicEntry *entry = topicMap->slotAt(slotIndex);
            if (entry != nullptr && entry->used) {
                const bool online = hostDeviceIsOnline(entry->ieee);
                if (clampDeviceTransport(entry->transport) == DeviceTransportMqtt) {
                    mqttDevices++;
                    if (online) {
                        mqttOnline++;
                    }
                } else {
                    zigbeeDevices++;
                    if (online) {
                        zigbeeOnline++;
                    }
                }
            }
            slotIndex = topicMap->nextUsedIndex(slotIndex + 1);
        }
    }
    const int registeredCount = zigbeeDevices + mqttDevices;
    const int onlineCount = zigbeeOnline + mqttOnline;
    const GlobalSettings *globalSettings = s_settings != nullptr ? s_settings->getSettings() : nullptr;
    const MqttServerType mqttServerType =
        globalSettings != nullptr ? globalSettings->mqtt.serverType : MqttServerTypeDisable;
    const bool mqttClientConnected = hostMqttProductClientConnected();
    const char *mqttLocalStatus = "unused";
    const char *mqttStatus = "off";
    int mqttTopicCount =
        s_settings != nullptr ? s_settings->deviceMap()->uniqueMqttTopicCount() : 0;
    int mqttConnectionCount = 0;
    int mqttInboundConnections = 0;
    // Outbound MQTT is real remote TCP only. Local mode attaches in-process (no PCB).
    const int mqttOutboundConnections =
        (mqttServerType == MqttServerTypeRemote && mqttClientConnected) ? 1 : 0;
    if (mqttServerType == MqttServerTypeLocal) {
        if (hostMqttProductBrokerListening()) {
            mqttLocalStatus = "listening";
            mqttStatus = "listening";
            mqttInboundConnections = hostMqttProductBrokerConnectionCount();
            mqttConnectionCount = mqttInboundConnections;
            if (mqttClientConnected) {
                mqttConnectionCount++;
            }
        } else {
            mqttLocalStatus = "down";
            mqttStatus = "off";
        }
    } else if (mqttServerType == MqttServerTypeRemote) {
        mqttStatus = mqttClientConnected ? "connected" : "not connected";
        if (mqttClientConnected) {
            mqttConnectionCount = 1;
        }
    }

    bool apMode = true;
    bool staConnected = false;
#if defined(BOARD_HOST_P4)
    apMode = hostWifiIsApModeP4();
    staConnected = hostWifiIsStaConnectedP4();
#elif defined(BOARD_HOST_S3)
    apMode = hostWifiIsApModeS3();
    staConnected = hostWifiIsStaConnectedS3();
#endif
    const char *wifiModeText = "AP";
    const int radioMode = hostWifiGetModeInt();
    if (radioMode == 3 || (apMode && staConnected)) {
        wifiModeText = "AP+STA";
    } else if (radioMode == 1 || staConnected
        || (globalSettings != nullptr && globalSettings->wifi.mode == WifiSettingsModeSta)) {
        wifiModeText = "STA";
    } else if (radioMode == 2 || apMode) {
        wifiModeText = "AP";
    }
    const char *wifiBssid = globalSettings != nullptr ? globalSettings->wifi.bssid : "";
    char staMacText[18] = {};
    uint8_t macBytes[6] = {};
    bool haveStaMac = false;
#if defined(BOARD_HOST_P4)
    haveStaMac = hostWifiCopyStaMacP4(macBytes);
#elif defined(BOARD_HOST_S3)
    haveStaMac = hostWifiCopyStaMacS3(macBytes);
#endif
    if (haveStaMac) {
        snprintf(
            staMacText,
            sizeof(staMacText),
            "%02X:%02X:%02X:%02X:%02X:%02X",
            macBytes[0],
            macBytes[1],
            macBytes[2],
            macBytes[3],
            macBytes[4],
            macBytes[5]
        );
    }
    int8_t staRssiDbm = 0;
    bool staHasRssi = false;
#if defined(BOARD_HOST_P4)
    staHasRssi = staConnected && hostWifiStaRssiDbmP4(&staRssiDbm);
#elif defined(BOARD_HOST_S3)
    staHasRssi = staConnected && hostWifiStaRssiDbmS3(&staRssiDbm);
#else
    (void)staConnected;
#endif

    char digits[32];
    *out += "{\"devices\":";
    snprintf(digits, sizeof(digits), "%d", registeredCount);
    *out += digits;
    *out += ",\"online\":";
    snprintf(digits, sizeof(digits), "%d", onlineCount);
    *out += digits;
    *out += ",\"zigbeeDevices\":";
    snprintf(digits, sizeof(digits), "%d", zigbeeDevices);
    *out += digits;
    *out += ",\"zigbeeOnline\":";
    snprintf(digits, sizeof(digits), "%d", zigbeeOnline);
    *out += digits;
    *out += ",\"mqttDevices\":";
    snprintf(digits, sizeof(digits), "%d", mqttDevices);
    *out += digits;
    *out += ",\"mqttOnline\":";
    snprintf(digits, sizeof(digits), "%d", mqttOnline);
    *out += digits;
    *out += ",\"packetsRx\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)ZIGBEE_SPI_PROXY.packetsReceived());
    *out += digits;
    *out += ",\"packetsTx\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)ZIGBEE_SPI_PROXY.packetsSent());
    *out += digits;
    *out += ",\"spiZigbeePacketsRx\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)INTER_CHIP_HOST.spiZigbeePacketsReceived());
    *out += digits;
    const uint32_t spiSpeedHz =
        s_settings != nullptr ? s_settings->spiSpeedHz() : (uint32_t)DEFAULT_SPI_SPEED_HZ;
    const uint32_t rfUpdateSpiSpeedHz = s_settings != nullptr
        ? s_settings->rfUpdateSpiSpeedHz()
        : (uint32_t)DEFAULT_RF_UPDATE_SPI_SPEED_HZ;
    *out += ",\"spiSpeedHz\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)spiSpeedHz);
    *out += digits;
    *out += ",\"rfUpdateSpiSpeedHz\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)rfUpdateSpiSpeedHz);
    *out += digits;
    *out += ",\"mqttPacketsRx\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)hostMqttProductClientPacketsRx());
    *out += digits;
    *out += ",\"mqttPacketsTx\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)hostMqttProductClientPacketsTx());
    *out += digits;
    {
        uint32_t extenderPacketsTx = 0;
        uint32_t extenderPacketsRx = 0;
        if (s_interconnect != nullptr) {
            if (s_interconnect->settings().role == InterconnectRoleMain) {
                for (int peerIndex = 0; peerIndex < INTERCONNECT_MAX_REPEATERS; peerIndex++) {
                    const InterconnectPeer *peer = s_interconnect->peerAt(peerIndex);
                    if (peer == nullptr || !peer->used) {
                        continue;
                    }
                    extenderPacketsTx += peer->packetsOut;
                    extenderPacketsRx += peer->packetsIn;
                }
            } else if (s_interconnect->settings().role == InterconnectRoleExtender) {
                extenderPacketsTx = s_interconnect->settings().mainPacketsOut;
                extenderPacketsRx = s_interconnect->settings().mainPacketsIn;
            }
        }
        *out += ",\"extenderPacketsTx\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)extenderPacketsTx);
        *out += digits;
        *out += ",\"extenderPacketsRx\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)extenderPacketsRx);
        *out += digits;
        // Legacy key names kept for consoles loaded before the Repeater->Extender
        // rename; an already-open page keeps reading these until it reloads.
        *out += ",\"repeaterPacketsTx\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)extenderPacketsTx);
        *out += digits;
        *out += ",\"repeaterPacketsRx\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)extenderPacketsRx);
        *out += digits;
    }
    *out += ",\"version\":\"";
    *out += FIRMWARE_VERSION;
    *out += "\",\"masterVersion\":\"";
    *out += FIRMWARE_VERSION;
    *out += "\",\"slaveVersion\":\"";
    *out += INTER_CHIP_HOST.slaveFirmwareVersion();
    *out += "\",\"pairingActive\":";
    *out += hostDeviceSearchPairingActive() ? "true" : "false";
    *out += ",\"spiHealthy\":";
    *out += INTER_CHIP_HOST.isLinkHealthy() ? "true" : "false";
    *out += ",\"spiBringup\":";
    snprintf(digits, sizeof(digits), "%d", (int)INTER_CHIP_HOST.bringupState());
    *out += digits;
    *out += ",\"onlineSec\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)(esp_timer_get_time() / 1000000ULL));
    *out += digits;
    *out += ",\"routerDateTime\":\"";
    {
        time_t now = time(nullptr);
        struct tm timeInfo;
        if (now > 1700000000 && localtime_r(&now, &timeInfo) != nullptr) {
            char routerDateTime[24];
            snprintf(
                routerDateTime,
                sizeof(routerDateTime),
                "%02d-%02d-%04d %02d:%02d:%02d",
                timeInfo.tm_mday,
                timeInfo.tm_mon + 1,
                timeInfo.tm_year + 1900,
                timeInfo.tm_hour,
                timeInfo.tm_min,
                timeInfo.tm_sec
            );
            *out += routerDateTime;
        }
    }
    *out += "\",\"mqttServerType\":\"";
    *out += mqttServerTypeName(mqttServerType);
    *out += "\",\"mqttStatus\":\"";
    *out += mqttStatus;
    *out += "\",\"mqttLocalStatus\":\"";
    *out += mqttLocalStatus;
    *out += "\",\"mqttTopicCount\":";
    snprintf(digits, sizeof(digits), "%d", mqttTopicCount);
    *out += digits;
    *out += ",\"mqttConnectionCount\":";
    snprintf(digits, sizeof(digits), "%d", mqttConnectionCount);
    *out += digits;
    // Web = all open httpd sockets (HTTP keep-alive + WS), not WS-only.
    const int webActiveConnections = hostHttpActiveConnectionCount();
    *out += ",\"webActiveConnections\":";
    snprintf(digits, sizeof(digits), "%d", webActiveConnections);
    *out += digits;
    *out += ",\"mqttInboundConnections\":";
    snprintf(digits, sizeof(digits), "%d", mqttInboundConnections);
    *out += digits;
    *out += ",\"mqttOutboundConnections\":";
    snprintf(digits, sizeof(digits), "%d", mqttOutboundConnections);
    *out += digits;
    // Totals = real lwIP TCP PCBs (transport truth). Service rows place Web/MQTT.
    int totalInboundConnections = 0;
    int totalOutboundConnections = 0;
    countLwipTcpConnections(&totalInboundConnections, &totalOutboundConnections);
    *out += ",\"totalInboundConnections\":";
    snprintf(digits, sizeof(digits), "%d", totalInboundConnections);
    *out += digits;
    *out += ",\"totalOutboundConnections\":";
    snprintf(digits, sizeof(digits), "%d", totalOutboundConnections);
    *out += digits;
    *out += ",\"wifiMode\":\"";
    *out += wifiModeText;
    *out += "\",\"wifiBssid\":\"";
    appendJsonEscaped(*out, wifiBssid, 64);
    *out += "\",\"wifiStaMac\":\"";
    appendJsonEscaped(*out, staMacText, sizeof(staMacText));
    *out += "\",\"wifiRssiDbm\":";
    if (staHasRssi) {
        snprintf(digits, sizeof(digits), "%d", (int)staRssiDbm);
        *out += digits;
    } else {
        *out += "null";
    }

    const size_t heapTotal = heap_caps_get_total_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const size_t heapFree = ESP.getFreeHeap();
    *out += ",\"heapFreeKb\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)((heapFree + 512) / 1024));
    *out += digits;
    *out += ",\"heapFreePercent\":";
    snprintf(
        digits,
        sizeof(digits),
        "%lu",
        heapTotal > 0 ? (unsigned long)((heapFree * 100UL) / heapTotal) : 0UL
    );
    *out += digits;
    const bool havePsram = psramFound();
    const size_t psramTotal = havePsram ? heap_caps_get_total_size(MALLOC_CAP_SPIRAM) : 0;
    const size_t psramFree = havePsram ? ESP.getFreePsram() : 0;
    *out += ",\"psramPresent\":";
    *out += havePsram ? "true" : "false";
    *out += ",\"psramFreeKb\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)((psramFree + 512) / 1024));
    *out += digits;
    *out += ",\"psramFreePercent\":";
    snprintf(
        digits,
        sizeof(digits),
        "%lu",
        psramTotal > 0 ? (unsigned long)((psramFree * 100UL) / psramTotal) : 0UL
    );
    *out += digits;
    *out += ",\"hostCpu0Percent\":";
    if (s_cpuUsage.cpu0Ready()) {
        snprintf(digits, sizeof(digits), "%u", (unsigned)s_cpuUsage.cpu0Percent());
        *out += digits;
    } else {
        *out += "null";
    }
    *out += ",\"hostCpu1Percent\":";
    if (s_cpuUsage.cpu1Ready()) {
        snprintf(digits, sizeof(digits), "%u", (unsigned)s_cpuUsage.cpu1Percent());
        *out += digits;
    } else {
        *out += "null";
    }
    *out += ",\"emailStatus\":\"";
    *out += s_emailSender != nullptr ? s_emailSender->accountStatusText() : "not configured";
    *out += "\",\"emailLastCheckAgeSec\":";
    if (s_emailSender != nullptr && s_emailSender->hasAccountCheckResult()) {
        snprintf(
            digits,
            sizeof(digits),
            "%lu",
            (unsigned long)s_emailSender->secondsSinceLastCheck()
        );
        *out += digits;
    } else {
        *out += "null";
    }
    *out += ",\"emailSent\":";
    snprintf(
        digits,
        sizeof(digits),
        "%lu",
        (unsigned long)(s_emailSender != nullptr ? s_emailSender->emailsSent() : 0)
    );
    *out += digits;
    *out += ",\"emailQueue\":";
    snprintf(digits, sizeof(digits), "%u", (unsigned)hostSmtpQueueDepth());
    *out += digits;
    *out += ",\"actionQueue\":";
    snprintf(digits, sizeof(digits), "%lu", (unsigned long)actionCommandQueue.busyCount());
    *out += digits;
    {
        HistoryStoreStats historyStats = statusHistoryStatsCached();
        *out += ",\"historyEntries\":";
        snprintf(digits, sizeof(digits), "%u", (unsigned)historyStats.entriesCount);
        *out += digits;
        *out += ",\"historyPages\":";
        snprintf(digits, sizeof(digits), "%u", (unsigned)historyStats.pagesUsed);
        *out += digits;
        *out += ",\"historyPagesTotal\":";
        snprintf(digits, sizeof(digits), "%u", (unsigned)historyStats.pagesTotal);
        *out += digits;
        *out += ",\"historyPsramKiB\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)historyStats.slabUsedKiB);
        *out += digits;
        *out += ",\"historyValuesStored\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)historyStats.valuesStored);
        *out += digits;
        *out += ",\"historyIngestMode\":\"";
        *out += s_history != nullptr ? s_history->ingestMode() : "suspended: no date";
        *out += "\"";
        if (s_history != nullptr && s_history->persistOnSd()) {
            *out += ",\"historySdSecondsToSave\":";
            snprintf(digits, sizeof(digits), "%lu", (unsigned long)s_history->sdSecondsToSave());
            *out += digits;
            *out += ",\"historySdSizeKiB\":";
            snprintf(digits, sizeof(digits), "%lu", (unsigned long)s_sdCard.historySnapshotKiB());
            *out += digits;
        } else {
            *out += ",\"historySdSecondsToSave\":null,\"historySdSizeKiB\":null";
        }
        if (s_history != nullptr && s_history->persistOnFlash()) {
            *out += ",\"historyFlashSecondsToSave\":";
            snprintf(digits, sizeof(digits), "%lu", (unsigned long)s_history->flashSecondsToSave());
            *out += digits;
            *out += ",\"historyFlashSizeKiB\":";
            snprintf(digits, sizeof(digits), "%lu", (unsigned long)s_history->flashSnapshotKiB());
            *out += digits;
        } else {
            *out += ",\"historyFlashSecondsToSave\":null,\"historyFlashSizeKiB\":null";
        }
    }
#if defined(BOARD_HOST_P4)
    {
        static bool sdValid = false;
        static uint32_t sdUpdatedMs = 0;
        static char sdStatus[16] = "absent";
        static bool sdUsable = false;
        static uint32_t sdCapacity = 0;
        static uint32_t sdFree = 0;
        static uint32_t sdUserData = 0;
        const uint32_t nowMs = statusCacheNowMs();
        if (statusCacheDue(nowMs, sdUpdatedMs, sdValid)) {
            const char *status = s_sdCard.statusText();
            snprintf(sdStatus, sizeof(sdStatus), "%s", status != nullptr ? status : "absent");
            sdUsable = s_sdCard.usable();
            sdCapacity = sdUsable ? (uint32_t)s_sdCard.capacityMb() : 0;
            sdFree = sdUsable ? (uint32_t)s_sdCard.freeMb() : 0;
            sdUserData = sdUsable ? (uint32_t)s_sdCard.userDataKiB() : 0;
            sdValid = true;
            sdUpdatedMs = nowMs;
        }
        *out += ",\"sdStatus\":\"";
        *out += sdStatus;
        *out += "\",\"sdCapacityMb\":";
        if (sdUsable) {
            snprintf(digits, sizeof(digits), "%lu", (unsigned long)sdCapacity);
            *out += digits;
        } else {
            *out += "null";
        }
        *out += ",\"sdFreeMb\":";
        if (sdUsable) {
            snprintf(digits, sizeof(digits), "%lu", (unsigned long)sdFree);
            *out += digits;
        } else {
            *out += "null";
        }
        *out += ",\"sdUserDataKb\":";
        if (sdUsable) {
            snprintf(digits, sizeof(digits), "%lu", (unsigned long)sdUserData);
            *out += digits;
        } else {
            *out += "null";
        }
    }
#endif
    {
        size_t fsTotal = 0;
        size_t fsFree = 0;
        size_t fsConfig = 0;
        size_t fsScene = 0;
        statusFsSizesCached(&fsTotal, &fsFree, &fsConfig, &fsScene);
        *out += ",\"fsTotalKb\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)((fsTotal + 512) / 1024));
        *out += digits;
        *out += ",\"fsFreeKb\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)((fsFree + 512) / 1024));
        *out += digits;
        *out += ",\"fsConfigKb\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)((fsConfig + 512) / 1024));
        *out += digits;
        *out += ",\"fsSceneKb\":";
        snprintf(digits, sizeof(digits), "%lu", (unsigned long)((fsScene + 512) / 1024));
        *out += digits;
    }
    *out += ",\"interconnect\":";
    {
        const PsramJsonBuffer *interconnectJson = statusInterconnectJsonCached();
        if (interconnectJson != nullptr && interconnectJson->ok()) {
            *out += interconnectJson->c_str();
        } else {
            *out += "null";
        }
    }
    *out += ",\"diagnostics\":";
    appendHostDiagnosticsJson(out);
    *out += "}";
    return out->ok();
}

void hostProductTick(void) {
    const bool hostIsExtender =
        s_interconnect != nullptr && s_interconnect->settings().role == InterconnectRoleExtender;
    STATUS_RGB.service();
    s_cpuUsage.sample();
    ZIGBEE_SPI_PROXY.pumpOnlineWindows();
    ZIGBEE_SPI_PROXY.pumpRegistrySync();
    hostHttpPumpDeviceLiveBroadcasts();
    hostHttpStatusServiceTick();
    actionCommandQueue.tick();
    FIRMWARE_OTA.pump();
    if (FIRMWARE_OTA.consumeHostRestart()) {
        if (s_settings != nullptr) {
            s_settings->requestRestart();
        }
    }
    STATUS_RGB.setUpdateHeld(FIRMWARE_OTA.busy());
    if (s_automationEngine != nullptr && !hostIsExtender) {
        s_automationEngine->tick();
    }
    if (s_emailSender != nullptr && !hostIsExtender) {
        s_emailSender->tick();
    }
    if (s_history != nullptr && !hostIsExtender) {
        s_history->loop();
    }
    if (s_cameras != nullptr && !hostIsExtender) {
        s_cameras->tickDiscovery();
    }
    if (s_consoles != nullptr) {
        s_consoles->persistIfDue();
    }
    if (s_automations != nullptr) {
        s_automations->persistIfDue();
    }
    if (s_scenes != nullptr) {
        s_scenes->persistIfDue();
    }
    if (s_cameras != nullptr) {
        s_cameras->persistIfDue();
    }
    if (s_users != nullptr) {
        s_users->persistIfDue();
    }
    if (s_interconnect != nullptr) {
        s_interconnect->persistIfDue();
    }
    bool wifiUsable = false;
#if defined(BOARD_HOST_P4)
    wifiUsable = hostWifiHasUsableInterfaceP4();
#elif defined(BOARD_HOST_S3)
    wifiUsable = hostWifiHasUsableInterfaceS3();
#endif
    if (wifiUsable) {
        STATUS_RGB.setBootHeld(false);
    }
    if (!s_hostPreparationLatched && wifiUsable && INTER_CHIP_HOST.isNormal()) {
        s_hostPreparationLatched = true;
        if (s_emailSender != nullptr && !hostIsExtender) {
            s_emailSender->requestAccountCheck();
        }
    }
    if (s_hostPreparationLatched) {
        STATUS_RGB.setCritical(!INTER_CHIP_HOST.isLinkHealthy());
    }
    if (s_settings != nullptr) {
        s_settings->handlePendingRestart(2500);
    }
}

EmailSender *hostProductEmailSender(void) {
    return s_emailSender;
}

int hostProductRunActionJson(const char *actionObjectJson) {
    if (s_automations == nullptr || s_automationEngine == nullptr || actionObjectJson == nullptr) {
        return 503;
    }
    AutomationAction *actions = nullptr;
    if (!s_automations->parseSingleActionJson(actionObjectJson, &actions) || actions == nullptr) {
        AutomationStore::freeActionList(actions);
        return 400;
    }
    s_automationEngine->runAction(actions);
    AutomationStore::freeActionList(actions);
    return 200;
}

#endif
