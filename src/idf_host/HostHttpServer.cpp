#include "HostHttpServer.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "DeviceTopicMap.h"
#include "HostAuth.h"
#include "HostDeviceCommand.h"
#include "HostProductApi.h"
#include "HostServices.h"
#include "PsramJsonBuffer.h"
#include "SettingsManager.h"
#include "StatusRgb.h"
#include "UserStore.h"
#include "InterconnectStore.h"
#include "generated/EmbeddedWebAssetsIdf.h"

#include "esp_http_server.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *kLogTag = "host_http";
static httpd_handle_t s_server = nullptr;
static constexpr int kListenPort = 80;
static constexpr int kBindRetries = 5;
static constexpr int kDeviceWsClientMax = 8;

static int s_deviceWsFds[kDeviceWsClientMax];
static int s_deviceWsCount = 0;
static int s_consoleWsFds[kDeviceWsClientMax];
static int s_consoleWsCount = 0;
static int s_interconnectWsFds[kDeviceWsClientMax];
static int s_interconnectWsCount = 0;

static void clearDeviceWsClients(void) {
    s_deviceWsCount = 0;
    memset(s_deviceWsFds, 0, sizeof(s_deviceWsFds));
    s_consoleWsCount = 0;
    memset(s_consoleWsFds, 0, sizeof(s_consoleWsFds));
    s_interconnectWsCount = 0;
    memset(s_interconnectWsFds, 0, sizeof(s_interconnectWsFds));
}

static int hexNibbleValue(char character) {
    if (character >= '0' && character <= '9') {
        return character - '0';
    }
    if (character >= 'a' && character <= 'f') {
        return character - 'a' + 10;
    }
    if (character >= 'A' && character <= 'F') {
        return character - 'A' + 10;
    }
    return -1;
}

static void urlDecodeInPlace(char *text) {
    if (text == nullptr) {
        return;
    }
    char *read = text;
    char *write = text;
    while (*read != '\0') {
        if (*read == '+') {
            *write++ = ' ';
            read++;
            continue;
        }
        if (*read == '%' && read[1] != '\0' && read[2] != '\0') {
            const int high = hexNibbleValue(read[1]);
            const int low = hexNibbleValue(read[2]);
            if (high >= 0 && low >= 0) {
                *write++ = (char)((high << 4) | low);
                read += 3;
                continue;
            }
        }
        *write++ = *read++;
    }
    *write = '\0';
}

bool hostHttpQueryParam(httpd_req_t *request, const char *key, char *out, size_t outSize) {
    if (request == nullptr || key == nullptr || out == nullptr || outSize == 0) {
        return false;
    }
    out[0] = '\0';
    char query[768];
    if (httpd_req_get_url_query_str(request, query, sizeof(query)) != ESP_OK) {
        return false;
    }
    if (httpd_query_key_value(query, key, out, outSize) != ESP_OK) {
        out[0] = '\0';
        return false;
    }
    urlDecodeInPlace(out);
    return true;
}

static void rememberWsClient(int *fds, int *count, int fd) {
    if (fd < 0 || fds == nullptr || count == nullptr) {
        return;
    }
    for (int i = 0; i < *count; i++) {
        if (fds[i] == fd) {
            return;
        }
    }
    if (*count >= kDeviceWsClientMax) {
        memmove(&fds[0], &fds[1], sizeof(fds[0]) * (size_t)(kDeviceWsClientMax - 1));
        *count = kDeviceWsClientMax - 1;
    }
    fds[(*count)++] = fd;
}

static void forgetWsClient(int *fds, int *count, int fd) {
    if (fds == nullptr || count == nullptr) {
        return;
    }
    for (int i = 0; i < *count; i++) {
        if (fds[i] != fd) {
            continue;
        }
        for (int j = i + 1; j < *count; j++) {
            fds[j - 1] = fds[j];
        }
        (*count)--;
        return;
    }
}

struct WsBatchBroadcastJob {
    httpd_handle_t server;
    bool devicesReload;
    bool consolesReload;
    bool interconnectUpdate;
};

static SemaphoreHandle_t s_wsBroadcastMutex = nullptr;
static bool s_pendingDevicesReload = false;
static bool s_pendingConsolesReload = false;
static bool s_pendingInterconnectUpdate = false;
static bool s_flushTimerScheduled = false;
static unsigned long s_lastWsFlushMs = 0;

static void wsEnsureMutex(void) {
    if (s_wsBroadcastMutex == nullptr) {
        s_wsBroadcastMutex = xSemaphoreCreateMutex();
    }
}

static uint16_t wsBroadcastRateLimitMs(void) {
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return DEFAULT_WS_BROADCAST_RATE_LIMIT_MS;
    }
    return settings->wsBroadcastRateLimitMs();
}

static void broadcastTextNow(httpd_handle_t server, const char *message, size_t length) {
    if (server == nullptr || message == nullptr || length == 0) {
        return;
    }
    int clientFds[16];
    size_t clientCount = sizeof(clientFds) / sizeof(clientFds[0]);
    if (httpd_get_client_list(server, &clientCount, clientFds) != ESP_OK) {
        return;
    }
    httpd_ws_frame_t frame = {};
    frame.final = true;
    frame.fragmented = false;
    frame.type = HTTPD_WS_TYPE_TEXT;
    frame.payload = reinterpret_cast<uint8_t *>(const_cast<char *>(message));
    frame.len = length;
    for (size_t i = 0; i < clientCount; i++) {
        const int fd = clientFds[i];
        if (httpd_ws_get_fd_info(server, fd) != HTTPD_WS_CLIENT_WEBSOCKET) {
            continue;
        }
        const esp_err_t err = httpd_ws_send_frame_async(server, fd, &frame);
        if (err != ESP_OK) {
            ESP_LOGD(kLogTag, "ws async send fd=%d failed: %s", fd, esp_err_to_name(err));
        }
    }
}

static void wsBatchBroadcastWork(void *arg) {
    WsBatchBroadcastJob *job = static_cast<WsBatchBroadcastJob *>(arg);
    if (job == nullptr) {
        return;
    }
    if (job->server != nullptr) {
        if (job->devicesReload) {
            static const char kReload[] = "{\"op\":\"reload\"}";
            broadcastTextNow(job->server, kReload, sizeof(kReload) - 1);
        }
        if (job->consolesReload) {
            static const char kReload[] = "{\"op\":\"reload\"}";
            broadcastTextNow(job->server, kReload, sizeof(kReload) - 1);
        }
        if (job->interconnectUpdate) {
            InterconnectStore *store = hostProductInterconnectStore();
            if (store != nullptr) {
                PsramJsonBuffer status = store->statusJson(hostInterconnectPairingWaitRemainingMs());
                if (status.ok()) {
                    PsramJsonBuffer message;
                    message += "{\"op\":\"update\",\"interconnect\":";
                    message += status.c_str();
                    message += "}";
                    if (message.ok()) {
                        broadcastTextNow(job->server, message.c_str(), message.length());
                    }
                }
            }
        }
    }
    free(job);
}

static void scheduleWsBatchFlushLocked(void);

static void wsBatchFlushDelayTask(void *param) {
    uint32_t delayMs = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(param));
    if (delayMs > 0) {
        vTaskDelay(pdMS_TO_TICKS(delayMs));
    }
    wsEnsureMutex();
    if (s_wsBroadcastMutex == nullptr) {
        vTaskDelete(nullptr);
        return;
    }
    bool devicesReload = false;
    bool consolesReload = false;
    bool interconnectUpdate = false;
    if (xSemaphoreTake(s_wsBroadcastMutex, portMAX_DELAY) == pdTRUE) {
        devicesReload = s_pendingDevicesReload;
        consolesReload = s_pendingConsolesReload;
        interconnectUpdate = s_pendingInterconnectUpdate;
        s_pendingDevicesReload = false;
        s_pendingConsolesReload = false;
        s_pendingInterconnectUpdate = false;
        s_flushTimerScheduled = false;
        xSemaphoreGive(s_wsBroadcastMutex);
    }
    if (!(devicesReload || consolesReload || interconnectUpdate) || s_server == nullptr) {
        vTaskDelete(nullptr);
        return;
    }
    WsBatchBroadcastJob *job = static_cast<WsBatchBroadcastJob *>(calloc(1, sizeof(WsBatchBroadcastJob)));
    if (job == nullptr) {
        if (xSemaphoreTake(s_wsBroadcastMutex, portMAX_DELAY) == pdTRUE) {
            s_pendingDevicesReload = s_pendingDevicesReload || devicesReload;
            s_pendingConsolesReload = s_pendingConsolesReload || consolesReload;
            s_pendingInterconnectUpdate = s_pendingInterconnectUpdate || interconnectUpdate;
            scheduleWsBatchFlushLocked();
            xSemaphoreGive(s_wsBroadcastMutex);
        }
        vTaskDelete(nullptr);
        return;
    }
    job->server = s_server;
    job->devicesReload = devicesReload;
    job->consolesReload = consolesReload;
    job->interconnectUpdate = interconnectUpdate;
    if (httpd_queue_work(s_server, wsBatchBroadcastWork, job) != ESP_OK) {
        free(job);
        if (xSemaphoreTake(s_wsBroadcastMutex, portMAX_DELAY) == pdTRUE) {
            s_pendingDevicesReload = s_pendingDevicesReload || devicesReload;
            s_pendingConsolesReload = s_pendingConsolesReload || consolesReload;
            s_pendingInterconnectUpdate = s_pendingInterconnectUpdate || interconnectUpdate;
            scheduleWsBatchFlushLocked();
            xSemaphoreGive(s_wsBroadcastMutex);
        }
        vTaskDelete(nullptr);
        return;
    }
    s_lastWsFlushMs = millis();
    vTaskDelete(nullptr);
}

static void scheduleWsBatchFlushLocked(void) {
    if (s_flushTimerScheduled) {
        return;
    }
    if (!(s_pendingDevicesReload || s_pendingConsolesReload || s_pendingInterconnectUpdate)) {
        return;
    }
    const uint16_t limitMs = wsBroadcastRateLimitMs();
    const unsigned long elapsedMs = millis() - s_lastWsFlushMs;
    uint32_t delayMs = 0;
    if (elapsedMs < limitMs) {
        delayMs = (uint32_t)(limitMs - elapsedMs);
    }
    s_flushTimerScheduled = true;
    BaseType_t created = xTaskCreatePinnedToCore(
        wsBatchFlushDelayTask,
        "ws_flush",
        4096 / sizeof(StackType_t),
        reinterpret_cast<void *>(static_cast<uintptr_t>(delayMs)),
        1,
        nullptr,
        0
    );
    if (created != pdPASS) {
        s_flushTimerScheduled = false;
    }
}

static void markWsBatchPending(bool devicesReload, bool consolesReload, bool interconnectUpdate) {
    if (s_server == nullptr) {
        return;
    }
    wsEnsureMutex();
    if (s_wsBroadcastMutex == nullptr) {
        return;
    }
    if (xSemaphoreTake(s_wsBroadcastMutex, portMAX_DELAY) != pdTRUE) {
        return;
    }
    s_pendingDevicesReload = s_pendingDevicesReload || devicesReload;
    s_pendingConsolesReload = s_pendingConsolesReload || consolesReload;
    s_pendingInterconnectUpdate = s_pendingInterconnectUpdate || interconnectUpdate;
    scheduleWsBatchFlushLocked();
    xSemaphoreGive(s_wsBroadcastMutex);
}

static esp_err_t sendGzipAsset(
    httpd_req_t *request,
    const uint8_t *payload,
    size_t payloadLen,
    const char *mime
) {
    httpd_resp_set_type(request, mime);
    httpd_resp_set_hdr(request, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(request, "Cache-Control", "no-cache");
    return httpd_resp_send(request, reinterpret_cast<const char *>(payload), payloadLen);
}

static esp_err_t handleRootGet(httpd_req_t *request) {
    return sendGzipAsset(
        request,
        kEmbeddedIndexHtmlGz,
        kEmbeddedIndexHtmlGzLen,
        kEmbeddedIndexHtmlGzMime
    );
}

static esp_err_t handleUserGet(httpd_req_t *request) {
    return sendGzipAsset(
        request,
        kEmbeddedUserHtmlGz,
        kEmbeddedUserHtmlGzLen,
        kEmbeddedUserHtmlGzMime
    );
}

static esp_err_t handleCssGet(httpd_req_t *request) {
    return sendGzipAsset(
        request,
        kEmbeddedAllCssGz,
        kEmbeddedAllCssGzLen,
        kEmbeddedAllCssGzMime
    );
}

static esp_err_t handleSceneJsGet(httpd_req_t *request) {
    return sendGzipAsset(
        request,
        kEmbeddedSceneJsGz,
        kEmbeddedSceneJsGzLen,
        kEmbeddedSceneJsGzMime
    );
}

static esp_err_t handleThreeMinJsGet(httpd_req_t *request) {
    return sendGzipAsset(
        request,
        kEmbeddedThreeMinJsGz,
        kEmbeddedThreeMinJsGzLen,
        kEmbeddedThreeMinJsGzMime
    );
}

static esp_err_t handleFaviconGet(httpd_req_t *request) {
    httpd_resp_set_status(request, "204 No Content");
    return httpd_resp_send(request, nullptr, 0);
}

static esp_err_t handleAuthTouchPost(httpd_req_t *request) {
    size_t cookieLen = httpd_req_get_hdr_value_len(request, "Cookie") + 1;
    char *cookieHeader = nullptr;
    if (cookieLen > 1) {
        cookieHeader = static_cast<char *>(malloc(cookieLen));
        if (cookieHeader != nullptr
            && httpd_req_get_hdr_value_str(request, "Cookie", cookieHeader, cookieLen) != ESP_OK) {
            free(cookieHeader);
            cookieHeader = nullptr;
        }
    }
    char userName[USER_NAME_MAX] = {};
    bool isAdmin = false;
    const bool ok = hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin, true);
    free(cookieHeader);
    if (!ok) {
        httpd_resp_set_status(request, "401 Unauthorized");
        return httpd_resp_send(request, "Unauthorized", HTTPD_RESP_USE_STRLEN);
    }
    return httpd_resp_send(request, "Touched", HTTPD_RESP_USE_STRLEN);
}

static bool extractJsonString(const char *json, const char *key, char *out, size_t outSize) {
    if (json == nullptr || key == nullptr || out == nullptr || outSize == 0) {
        return false;
    }
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *found = strstr(json, pattern);
    if (found == nullptr) {
        return false;
    }
    found = strchr(found + strlen(pattern), ':');
    if (found == nullptr) {
        return false;
    }
    found++;
    while (*found == ' ' || *found == '\t') {
        found++;
    }
    if (*found != '"') {
        return false;
    }
    found++;
    size_t index = 0;
    while (*found != '\0' && *found != '"' && index + 1 < outSize) {
        if (*found == '\\' && found[1] != '\0') {
            found++;
        }
        out[index++] = *found++;
    }
    out[index] = '\0';
    return true;
}

static bool extractJsonBool(const char *json, const char *key, bool *out) {
    if (json == nullptr || key == nullptr || out == nullptr) {
        return false;
    }
    char pattern[64];
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char *found = strstr(json, pattern);
    if (found == nullptr) {
        return false;
    }
    found = strchr(found + strlen(pattern), ':');
    if (found == nullptr) {
        return false;
    }
    found++;
    while (*found == ' ' || *found == '\t') {
        found++;
    }
    if (strncmp(found, "true", 4) == 0) {
        *out = true;
        return true;
    }
    if (strncmp(found, "false", 5) == 0) {
        *out = false;
        return true;
    }
    return false;
}

static esp_err_t handleAuthLoginPost(httpd_req_t *request) {
    char body[512];
    const int received = httpd_req_recv(request, body, sizeof(body) - 1);
    if (received <= 0) {
        httpd_resp_set_status(request, "400 Bad Request");
        return httpd_resp_send(request, "Bad body", HTTPD_RESP_USE_STRLEN);
    }
    body[received] = '\0';

    char userName[USER_NAME_MAX] = {};
    char password[64] = {};
    bool rememberMe = false;
    extractJsonString(body, "userName", userName, sizeof(userName));
    extractJsonString(body, "password", password, sizeof(password));
    extractJsonBool(body, "rememberMe", &rememberMe);

    char tokenHex[AUTH_SESSION_COOKIE_MAX] = {};
    uint32_t maxAgeSec = 0;
    if (!hostAuthLogin(userName, password, rememberMe, tokenHex, sizeof(tokenHex), &maxAgeSec)) {
        httpd_resp_set_status(request, "401 Unauthorized");
        return httpd_resp_send(request, "Invalid user name or password", HTTPD_RESP_USE_STRLEN);
    }

    // Match WebConsole::sendAuthCookie: session cookies omit Max-Age.
    // Max-Age=0 would expire the cookie immediately (admin / non-remember login).
    char cookie[256];
    if (maxAgeSec > 0) {
        snprintf(
            cookie,
            sizeof(cookie),
            "%s=%s; Path=/; HttpOnly; SameSite=Lax; Max-Age=%u",
            AUTH_COOKIE_NAME,
            tokenHex,
            (unsigned)maxAgeSec
        );
    } else {
        snprintf(
            cookie,
            sizeof(cookie),
            "%s=%s; Path=/; HttpOnly; SameSite=Lax",
            AUTH_COOKIE_NAME,
            tokenHex
        );
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Set-Cookie", cookie);
    return httpd_resp_send(request, "{\"ok\":true}", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handleAuthMeGet(httpd_req_t *request) {
    size_t cookieLen = httpd_req_get_hdr_value_len(request, "Cookie") + 1;
    char *cookieHeader = nullptr;
    if (cookieLen > 1) {
        cookieHeader = static_cast<char *>(malloc(cookieLen));
        if (cookieHeader != nullptr) {
            if (httpd_req_get_hdr_value_str(request, "Cookie", cookieHeader, cookieLen) != ESP_OK) {
                free(cookieHeader);
                cookieHeader = nullptr;
            }
        }
    }

    char userName[USER_NAME_MAX] = {};
    bool isAdmin = false;
    const bool ok = hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin, false);
    free(cookieHeader);
    if (!ok) {
        httpd_resp_set_status(request, "401 Unauthorized");
        return httpd_resp_send(request, "Unauthorized", HTTPD_RESP_USE_STRLEN);
    }

    UserStore *users = hostProductUserStore();
    const UserRecord *user = users != nullptr ? users->findByName(userName) : nullptr;
    if (user == nullptr && isAdmin && users != nullptr) {
        user = users->findByName("admin");
    }
    if (user == nullptr) {
        httpd_resp_set_status(request, "401 Unauthorized");
        return httpd_resp_send(request, "Unauthorized", HTTPD_RESP_USE_STRLEN);
    }
    PsramJsonBuffer json;
    users->appendUserPublicJson(json, user);
    if (!json.ok()) {
        httpd_resp_set_status(request, "507 Insufficient Storage");
        return httpd_resp_send(request, "Out of memory", HTTPD_RESP_USE_STRLEN);
    }
    httpd_resp_set_type(request, "application/json");
    return httpd_resp_send(request, json.c_str(), json.length());
}

static esp_err_t handleAuthLogoutPost(httpd_req_t *request) {
    size_t cookieLen = httpd_req_get_hdr_value_len(request, "Cookie") + 1;
    if (cookieLen > 1) {
        char *cookieHeader = static_cast<char *>(malloc(cookieLen));
        if (cookieHeader != nullptr
            && httpd_req_get_hdr_value_str(request, "Cookie", cookieHeader, cookieLen) == ESP_OK) {
            char tokenHex[AUTH_SESSION_COOKIE_MAX] = {};
            const char *found = strstr(cookieHeader, AUTH_COOKIE_NAME "=");
            if (found != nullptr) {
                found += strlen(AUTH_COOKIE_NAME "=");
                size_t index = 0;
                while (index + 1 < sizeof(tokenHex) && found[index] != '\0' && found[index] != ';') {
                    tokenHex[index] = found[index];
                    index++;
                }
                tokenHex[index] = '\0';
                hostAuthLogout(tokenHex);
            }
        }
        free(cookieHeader);
    }
    char clearCookie[64];
    snprintf(clearCookie, sizeof(clearCookie), "%s=; Path=/; HttpOnly; Max-Age=0", AUTH_COOKIE_NAME);
    httpd_resp_set_hdr(request, "Set-Cookie", clearCookie);
    return httpd_resp_send(request, "Signed out", HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handleGatewayStatusGet(httpd_req_t *request) {
    PsramJsonBuffer json;
    if (!hostProductBuildGatewayStatusJson(&json) || !json.ok()) {
        httpd_resp_set_status(request, "507 Insufficient Storage");
        return httpd_resp_send(request, "Out of memory", HTTPD_RESP_USE_STRLEN);
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, json.c_str(), json.length());
}

static esp_err_t ledWrappedUriHandler(httpd_req_t *request) {
    auto *inner = reinterpret_cast<esp_err_t (*)(httpd_req_t *)>(request->user_ctx);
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

#if CONFIG_HTTPD_WS_SUPPORT
enum LiveWsKind : uintptr_t {
    LiveWsDevices = 1,
    LiveWsConsoles = 2,
    LiveWsInterconnect = 3,
};

static void rememberLiveWsByKind(LiveWsKind kind, int fd) {
    if (kind == LiveWsDevices) {
        rememberWsClient(s_deviceWsFds, &s_deviceWsCount, fd);
    } else if (kind == LiveWsConsoles) {
        rememberWsClient(s_consoleWsFds, &s_consoleWsCount, fd);
    } else if (kind == LiveWsInterconnect) {
        rememberWsClient(s_interconnectWsFds, &s_interconnectWsCount, fd);
    }
}

static void forgetLiveWsByKind(LiveWsKind kind, int fd) {
    if (kind == LiveWsDevices) {
        forgetWsClient(s_deviceWsFds, &s_deviceWsCount, fd);
    } else if (kind == LiveWsConsoles) {
        forgetWsClient(s_consoleWsFds, &s_consoleWsCount, fd);
    } else if (kind == LiveWsInterconnect) {
        forgetWsClient(s_interconnectWsFds, &s_interconnectWsCount, fd);
    }
}

#if CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT
// ESP-IDF does not invoke the WS handler on handshake — register the fd here.
static esp_err_t liveWsPostHandshake(httpd_req_t *request) {
    if (request == nullptr) {
        return ESP_OK;
    }
    const LiveWsKind kind = static_cast<LiveWsKind>(reinterpret_cast<uintptr_t>(request->user_ctx));
    rememberLiveWsByKind(kind, httpd_req_to_sockfd(request));
    return ESP_OK;
}
#endif

// Live sockets: UI sends {"op":"ping"}; reply {"op":"pong"}. /ws/devices also gets upserts.
static esp_err_t handleLiveWebSocket(httpd_req_t *request) {
    const LiveWsKind kind = static_cast<LiveWsKind>(reinterpret_cast<uintptr_t>(request->user_ctx));
    const int fd = httpd_req_to_sockfd(request);

    if (request->method == HTTP_GET) {
        // Handshake path usually never reaches here (ESP-IDF returns before handler).
        rememberLiveWsByKind(kind, fd);
        return ESP_OK;
    }

    rememberLiveWsByKind(kind, fd);

    httpd_ws_frame_t frame = {};
    uint8_t buffer[128] = {};
    frame.payload = buffer;
    esp_err_t err = httpd_ws_recv_frame(request, &frame, sizeof(buffer) - 1);
    if (err != ESP_OK) {
        forgetLiveWsByKind(kind, fd);
        ESP_LOGW(kLogTag, "ws recv failed: %s", esp_err_to_name(err));
        return err;
    }
    if (frame.type != HTTPD_WS_TYPE_TEXT || frame.len == 0) {
        return ESP_OK;
    }
    buffer[frame.len < sizeof(buffer) ? frame.len : sizeof(buffer) - 1] = '\0';
    if (strstr(reinterpret_cast<char *>(buffer), "\"ping\"") == nullptr) {
        return ESP_OK;
    }

    static const char kPong[] = "{\"op\":\"pong\"}";
    httpd_ws_frame_t reply = {};
    reply.final = true;
    reply.fragmented = false;
    reply.type = HTTPD_WS_TYPE_TEXT;
    reply.payload = reinterpret_cast<uint8_t *>(const_cast<char *>(kPong));
    reply.len = sizeof(kPong) - 1;
    err = httpd_ws_send_frame(request, &reply);
    if (err != ESP_OK) {
        ESP_LOGW(kLogTag, "ws pong send failed: %s", esp_err_to_name(err));
    }
    return err;
}

static void registerWebSocket(httpd_handle_t server, const char *uri, LiveWsKind kind) {
    httpd_uri_t route = {};
    route.uri = uri;
    route.method = HTTP_GET;
    route.handler = handleLiveWebSocket;
    route.user_ctx = reinterpret_cast<void *>(static_cast<uintptr_t>(kind));
    route.is_websocket = true;
#if CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT
    route.ws_post_handshake_cb = liveWsPostHandshake;
#endif
    ESP_ERROR_CHECK(httpd_register_uri_handler(server, &route));
}
#endif

static bool startServerOnce(void) {
    if (s_server != nullptr) {
        return true;
    }
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.server_port = kListenPort;
    config.lru_purge_enable = true;
    // Master WebConsole surface is ~100+ method/path registrations (settings + CRUD + WS).
    config.max_uri_handlers = 160;
    // Extra sockets so status/WS stay alive while a long /update or full-restore holds one.
    config.max_open_sockets = 16;
    config.stack_size = 16384;
    config.send_wait_timeout = 30;
    // Joined firmware ZIP upload can take minutes on slow SoftAP links.
    config.recv_wait_timeout = 300;
    // Keep HTTP workers off CPU1 (SMTP core isolation intent from smtp-send).
    config.core_id = 0;

    const esp_err_t err = httpd_start(&s_server, &config);
    if (err != ESP_OK) {
        ESP_LOGW(kLogTag, "httpd_start failed: %s", esp_err_to_name(err));
        s_server = nullptr;
        return false;
    }

    registerUri(s_server, "/", HTTP_GET, handleRootGet);
    registerUri(s_server, "/index.html", HTTP_GET, handleRootGet);
    registerUri(s_server, "/user.html", HTTP_GET, handleUserGet);
    registerUri(s_server, "/css/all.css", HTTP_GET, handleCssGet);
    registerUri(s_server, "/js/scene.js", HTTP_GET, handleSceneJsGet);
    registerUri(s_server, "/js/three.min.js", HTTP_GET, handleThreeMinJsGet);
    registerUri(s_server, "/favicon.ico", HTTP_GET, handleFaviconGet);
    registerUri(s_server, "/api/auth/login", HTTP_POST, handleAuthLoginPost);
    registerUri(s_server, "/api/auth/me", HTTP_GET, handleAuthMeGet);
    registerUri(s_server, "/api/auth/logout", HTTP_POST, handleAuthLogoutPost);
    registerUri(s_server, "/api/auth/touch", HTTP_POST, handleAuthTouchPost);
    registerUri(s_server, "/api/status", HTTP_GET, handleGatewayStatusGet);
    registerUri(s_server, "/api/gateway/status", HTTP_GET, handleGatewayStatusGet);
    hostProductRegisterRoutes(s_server);
#if CONFIG_HTTPD_WS_SUPPORT
    registerWebSocket(s_server, "/ws/devices", LiveWsDevices);
    registerWebSocket(s_server, "/ws/consoles", LiveWsConsoles);
    registerWebSocket(s_server, "/ws/interconnect", LiveWsInterconnect);
#endif

    ESP_LOGI(kLogTag, "HTTP console listening on port %d", kListenPort);
    return true;
}

bool hostHttpBegin(void) {
    hostAuthBegin();
    return startServerOnce();
}

void hostHttpEnd(void) {
    if (s_server == nullptr) {
        return;
    }
    clearDeviceWsClients();
    if (s_wsBroadcastMutex != nullptr && xSemaphoreTake(s_wsBroadcastMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
        s_pendingDevicesReload = false;
        s_pendingConsolesReload = false;
        s_pendingInterconnectUpdate = false;
        s_flushTimerScheduled = false;
        xSemaphoreGive(s_wsBroadcastMutex);
    }
    httpd_stop(s_server);
    s_server = nullptr;
    ESP_LOGI(kLogTag, "HTTP console stopped");
}

void hostHttpNotifyDeviceLiveChanged(const uint8_t ieee[8]) {
#if CONFIG_HTTPD_WS_SUPPORT
    if (ieee == nullptr) {
        return;
    }
    markWsBatchPending(true, false, false);
#else
    (void)ieee;
#endif
}


void hostHttpBroadcastDevicesReload(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    markWsBatchPending(true, false, false);
#endif
}

void hostHttpBroadcastConsolesReload(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    markWsBatchPending(false, true, false);
#endif
}

void hostHttpBroadcastDeviceRemoved(const uint8_t ieee[8]) {
#if CONFIG_HTTPD_WS_SUPPORT
    (void)ieee;
    markWsBatchPending(true, false, false);
#else
    (void)ieee;
#endif
}

void hostHttpBroadcastInterconnectLive(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    markWsBatchPending(false, false, true);
#endif
}

int hostHttpActiveWebSocketCount(void) {
    return s_deviceWsCount + s_consoleWsCount + s_interconnectWsCount;
}

bool hostHttpRebind(void) {
    ESP_LOGI(kLogTag, "Rebinding web console");
    hostHttpEnd();
    for (int attempt = 0; attempt < kBindRetries; ++attempt) {
        vTaskDelay(pdMS_TO_TICKS(50u * (uint32_t)(attempt + 1)));
        if (startServerOnce()) {
            ESP_LOGI(kLogTag, "Web console rebound on port %d", kListenPort);
            return true;
        }
        ESP_LOGW(kLogTag, "Bind retry %d/%d failed", attempt + 1, kBindRetries);
    }
    ESP_LOGE(kLogTag, "Web console rebind failed on port %d", kListenPort);
    return false;
}

bool hostHttpIsRunning(void) {
    return s_server != nullptr;
}

#endif
