#include "HostHttpServer.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "DeviceTopicMap.h"
#include "HostAuth.h"
#include "HostBootId.h"
#include "HostCrashForensics.h"
#include "HostDeviceCommand.h"
#include "HostProductApi.h"
#include "HostServices.h"
#include "PsramJsonBuffer.h"
#include "SettingsManager.h"
#include "StatusRgb.h"
#include "UserStore.h"
#include "InterconnectStore.h"
#include "WsDeviceLiveRateLimit.h"
#include "generated/EmbeddedWebAssetsIdf.h"

#include "esp_http_server.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/socket.h>

static const char *kLogTag = "host_http";
static httpd_handle_t s_server = nullptr;
static constexpr int kListenPort = 80;
static constexpr int kBindRetries = 5;
// One browser tab opens devices + consoles (+ interconnect) sockets; keep headroom
// under httpd max_open_sockets (55) so Status "Web active" can track live consoles.
static constexpr int kDeviceWsClientMax = 32;

static int s_deviceWsFds[kDeviceWsClientMax];
static int s_deviceWsCount = 0;
static int s_consoleWsFds[kDeviceWsClientMax];
static int s_consoleWsCount = 0;
static int s_interconnectWsFds[kDeviceWsClientMax];
static int s_interconnectWsCount = 0;
static WsDeviceLiveRateLimit s_deviceLiveRateLimit;
static SemaphoreHandle_t s_deviceLiveLock = nullptr;
static esp_timer_handle_t s_deviceLiveFlushTimer = nullptr;

static void broadcastToTrackedWs(
    httpd_handle_t server,
    int *fds,
    int *count,
    const char *message,
    size_t length
);
static void hostHttpFlushDeviceLiveIfDue(void);
static void hostHttpArmDeviceLiveFlushTimer(void);
static void statusWsClearAll(void);
static void statusWsForgetClient(int fd);
static int statusWsActiveClientCount(void);
// 1 = cached snapshot copied, 0 = snapshot not built yet, -1 = allocation failure.
static int hostHttpStatusCopyCached(PsramJsonBuffer *out);

struct WebActivityLedHold {
    WebActivityLedHold() {
        STATUS_RGB.beginWebRequest();
    }
    ~WebActivityLedHold() {
        STATUS_RGB.endWebRequest();
    }
    WebActivityLedHold(const WebActivityLedHold &) = delete;
    WebActivityLedHold &operator=(const WebActivityLedHold &) = delete;
};

static void hostHttpDeviceLiveLock(void) {
    if (s_deviceLiveLock == nullptr) {
        s_deviceLiveLock = xSemaphoreCreateMutex();
    }
    if (s_deviceLiveLock != nullptr) {
        xSemaphoreTake(s_deviceLiveLock, portMAX_DELAY);
    }
}

static void hostHttpDeviceLiveUnlock(void) {
    if (s_deviceLiveLock != nullptr) {
        xSemaphoreGive(s_deviceLiveLock);
    }
}

static void clearDeviceWsClients(void) {
    s_deviceWsCount = 0;
    memset(s_deviceWsFds, 0, sizeof(s_deviceWsFds));
    s_consoleWsCount = 0;
    memset(s_consoleWsFds, 0, sizeof(s_consoleWsFds));
    s_interconnectWsCount = 0;
    memset(s_interconnectWsFds, 0, sizeof(s_interconnectWsFds));
    statusWsClearAll();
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

#if CONFIG_HTTPD_WS_SUPPORT
static void pruneTrackedWsClients(int *fds, int *count) {
    if (s_server == nullptr || fds == nullptr || count == nullptr) {
        return;
    }
    for (int i = 0; i < *count;) {
        if (httpd_ws_get_fd_info(s_server, fds[i]) != HTTPD_WS_CLIENT_WEBSOCKET) {
            forgetWsClient(fds, count, fds[i]);
            continue;
        }
        i++;
    }
}

static void forgetTrackedWsFd(int sockfd) {
    forgetWsClient(s_deviceWsFds, &s_deviceWsCount, sockfd);
    forgetWsClient(s_consoleWsFds, &s_consoleWsCount, sockfd);
    forgetWsClient(s_interconnectWsFds, &s_interconnectWsCount, sockfd);
    statusWsForgetClient(sockfd);
}

// httpd close_fn owns socket close; also drop our WS fd tables so Status counts
// and broadcast lists do not keep dead sockets (missed increments / stale slots).
static void onHttpdSessionClose(httpd_handle_t /*hd*/, int sockfd) {
    forgetTrackedWsFd(sockfd);
    if (sockfd >= 0) {
        close(sockfd);
    }
}
#endif

static void broadcastToTrackedWs(
    httpd_handle_t server,
    int *fds,
    int *count,
    const char *message,
    size_t length
) {
    if (server == nullptr || fds == nullptr || count == nullptr || message == nullptr || length == 0) {
        return;
    }
    httpd_ws_frame_t frame = {};
    frame.final = true;
    frame.fragmented = false;
    frame.type = HTTPD_WS_TYPE_TEXT;
    frame.payload = reinterpret_cast<uint8_t *>(const_cast<char *>(message));
    frame.len = length;
    for (int i = 0; i < *count;) {
        const int fd = fds[i];
        if (httpd_ws_get_fd_info(server, fd) != HTTPD_WS_CLIENT_WEBSOCKET) {
            forgetWsClient(fds, count, fd);
            continue;
        }
        esp_err_t err;
        {
            WebActivityLedHold webLed;
            err = httpd_ws_send_frame_async(server, fd, &frame);
        }
        if (err != ESP_OK) {
            ESP_LOGD(kLogTag, "ws async send fd=%d failed: %s", fd, esp_err_to_name(err));
            forgetWsClient(fds, count, fd);
            continue;
        }
        i++;
    }
}

static uint32_t hostHttpNowMs(void) {
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

#if CONFIG_HTTPD_WS_SUPPORT
static constexpr int kStatusWsClientMax = 16;
static constexpr int kStatusMaxJsonFields = 128;
static constexpr uint32_t kStatusCompatStaleMs = 2000;

struct StatusMemberSpan {
    uint16_t keyOff;
    uint16_t keyLen;
    uint16_t valueOff;
    uint16_t valueLen;
};

struct StatusWsClient {
    bool used;
    int fd;
    uint32_t generation;
    bool needsSnapshot;
    bool sendInFlight;
    bool pendingIsSnapshot;
    uint32_t pendingSeq;
    char *pendingData;
    size_t pendingLen;
};

struct StatusSendArg {
    int fd;
    uint32_t generation;
    char *payload;
};

static StatusWsClient s_statusClients[kStatusWsClientMax];
static SemaphoreHandle_t s_statusLock = nullptr;
static uint32_t s_statusNextGeneration = 1;
static uint32_t s_statusWebLedHolds = 0;
static char *s_statusSnapshot = nullptr;
static size_t s_statusSnapshotLen = 0;
static uint32_t s_statusSnapshotMs = 0;
static uint32_t s_statusSeq = 0;
static bool s_statusRefreshRequested = true;
static StatusMemberSpan s_statusMembersA[kStatusMaxJsonFields];
static StatusMemberSpan s_statusMembersB[kStatusMaxJsonFields];

static void statusEnsureLock(void) {
    if (s_statusLock == nullptr) {
        s_statusLock = xSemaphoreCreateMutex();
    }
}

static void statusLockTake(void) {
    statusEnsureLock();
    if (s_statusLock != nullptr) {
        xSemaphoreTake(s_statusLock, portMAX_DELAY);
    }
}

static void statusUnlock(void) {
    if (s_statusLock != nullptr) {
        xSemaphoreGive(s_statusLock);
    }
}

static StatusWsClient *statusFindClientLocked(int fd) {
    if (fd < 0) {
        return nullptr;
    }
    for (int i = 0; i < kStatusWsClientMax; i++) {
        if (s_statusClients[i].used && s_statusClients[i].fd == fd) {
            return &s_statusClients[i];
        }
    }
    return nullptr;
}

static void statusReleaseClientLocked(StatusWsClient *client) {
    if (client == nullptr) {
        return;
    }
    if (client->pendingData != nullptr) {
        free(client->pendingData);
        client->pendingData = nullptr;
    }
    memset(client, 0, sizeof(*client));
}

static void statusCloseFd(int fd) {
    if (s_server != nullptr && fd >= 0) {
        const esp_err_t err = httpd_sess_trigger_close(s_server, fd);
        if (err != ESP_OK) {
            ESP_LOGD(kLogTag, "status close trigger fd=%d failed: %s", fd, esp_err_to_name(err));
        }
    }
}

static char *statusDuplicateBytes(const char *data, size_t length) {
    if (data == nullptr || length == 0) {
        return nullptr;
    }
    char *copy = static_cast<char *>(malloc(length + 1));
    if (copy == nullptr) {
        return nullptr;
    }
    memcpy(copy, data, length);
    copy[length] = '\0';
    return copy;
}

static bool statusSetPendingLocked(
    StatusWsClient *client,
    bool snapshot,
    uint32_t seq,
    const char *data,
    size_t length
) {
    char *copy = statusDuplicateBytes(data, length);
    if (copy == nullptr) {
        return false;
    }
    if (client->pendingData != nullptr) {
        free(client->pendingData);
    }
    client->pendingData = copy;
    client->pendingLen = length;
    client->pendingIsSnapshot = snapshot;
    client->pendingSeq = seq;
    return true;
}

static bool statusJsonWhitespace(char character) {
    return character == ' ' || character == '\t' || character == '\r' || character == '\n';
}

static bool statusJsonStringEnd(const char *json, size_t length, size_t start, size_t *endOut) {
    if (json == nullptr || endOut == nullptr || start >= length || json[start] != '"') {
        return false;
    }
    size_t i = start + 1;
    while (i < length) {
        if (json[i] == '\\') {
            if (i + 1 >= length) {
                return false;
            }
            i += 2;
            continue;
        }
        if (json[i] == '"') {
            *endOut = i + 1;
            return true;
        }
        i++;
    }
    return false;
}

static int statusParseObjectMembers(
    const char *json,
    size_t length,
    StatusMemberSpan *out,
    int outMax
) {
    if (json == nullptr || out == nullptr || outMax <= 0 || length < 2 || length >= 65535
        || json[0] != '{') {
        return -1;
    }
    size_t i = 1;
    int count = 0;
    while (i < length) {
        while (i < length && statusJsonWhitespace(json[i])) {
            i++;
        }
        if (i >= length) {
            return -1;
        }
        if (json[i] == '}') {
            return count;
        }
        if (count >= outMax || json[i] != '"') {
            return -1;
        }
        const size_t keyStart = i;
        size_t keyEnd = 0;
        if (!statusJsonStringEnd(json, length, keyStart, &keyEnd)) {
            return -1;
        }
        i = keyEnd;
        while (i < length && statusJsonWhitespace(json[i])) {
            i++;
        }
        if (i >= length || json[i] != ':') {
            return -1;
        }
        i++;
        while (i < length && statusJsonWhitespace(json[i])) {
            i++;
        }
        if (i >= length) {
            return -1;
        }
        const size_t valueStart = i;
        if (json[i] == '"') {
            if (!statusJsonStringEnd(json, length, i, &i)) {
                return -1;
            }
        } else if (json[i] == '{' || json[i] == '[') {
            int depth = 0;
            bool closed = false;
            while (i < length) {
                const char character = json[i];
                if (character == '"') {
                    size_t stringEnd = 0;
                    if (!statusJsonStringEnd(json, length, i, &stringEnd)) {
                        return -1;
                    }
                    i = stringEnd;
                    continue;
                }
                if (character == '{' || character == '[') {
                    depth++;
                    i++;
                    continue;
                }
                if (character == '}' || character == ']') {
                    depth--;
                    i++;
                    if (depth == 0) {
                        closed = true;
                        break;
                    }
                    continue;
                }
                i++;
            }
            if (!closed || depth != 0) {
                return -1;
            }
        } else {
            while (i < length) {
                const char character = json[i];
                if (character == ',' || character == '}' || statusJsonWhitespace(character)) {
                    break;
                }
                i++;
            }
            if (i == valueStart) {
                return -1;
            }
        }
        size_t valueEnd = i;
        while (valueEnd > valueStart && statusJsonWhitespace(json[valueEnd - 1])) {
            valueEnd--;
        }
        if (valueEnd <= valueStart) {
            return -1;
        }
        out[count].keyOff = (uint16_t)keyStart;
        out[count].keyLen = (uint16_t)(keyEnd - keyStart);
        out[count].valueOff = (uint16_t)valueStart;
        out[count].valueLen = (uint16_t)(valueEnd - valueStart);
        count++;
        while (i < length && statusJsonWhitespace(json[i])) {
            i++;
        }
        if (i >= length) {
            return -1;
        }
        if (json[i] == ',') {
            i++;
            continue;
        }
        if (json[i] == '}') {
            return count;
        }
        return -1;
    }
    return -1;
}

static bool statusBuildPatchData(
    const char *oldJson,
    size_t oldLen,
    const char *newJson,
    size_t newLen,
    PsramJsonBuffer *patchData,
    bool *hasPatch
) {
    if (patchData == nullptr || hasPatch == nullptr) {
        return false;
    }
    patchData->clear();
    *hasPatch = false;
    const int newCount = statusParseObjectMembers(
        newJson,
        newLen,
        s_statusMembersA,
        kStatusMaxJsonFields
    );
    if (newCount < 0) {
        return false;
    }
    int oldCount = 0;
    if (oldJson != nullptr && oldLen > 0) {
        oldCount = statusParseObjectMembers(
            oldJson,
            oldLen,
            s_statusMembersB,
            kStatusMaxJsonFields
        );
        if (oldCount < 0) {
            return false;
        }
    }
    *patchData += "{";
    bool any = false;
    for (int i = 0; i < newCount; i++) {
        const StatusMemberSpan &member = s_statusMembersA[i];
        bool changed = true;
        for (int j = 0; j < oldCount; j++) {
            const StatusMemberSpan &oldMember = s_statusMembersB[j];
            if (oldMember.keyLen != member.keyLen
                || memcmp(oldJson + oldMember.keyOff, newJson + member.keyOff, member.keyLen) != 0) {
                continue;
            }
            changed = oldMember.valueLen != member.valueLen
                || memcmp(
                    oldJson + oldMember.valueOff,
                    newJson + member.valueOff,
                    member.valueLen
                ) != 0;
            break;
        }
        if (!changed) {
            continue;
        }
        if (any) {
            *patchData += ",";
        }
        const size_t memberLen =
            (size_t)member.valueOff + (size_t)member.valueLen - (size_t)member.keyOff;
        patchData->appendBytes(newJson + member.keyOff, memberLen);
        any = true;
    }
    *patchData += "}";
    if (!patchData->ok()) {
        return false;
    }
    *hasPatch = any;
    return true;
}

static bool statusMergeJsonObjects(
    const char *base,
    size_t baseLen,
    const char *overlay,
    size_t overlayLen,
    char **outBuf,
    size_t *outLen
) {
    if (base == nullptr || overlay == nullptr || outBuf == nullptr || outLen == nullptr) {
        return false;
    }
    *outBuf = nullptr;
    *outLen = 0;
    const int baseCount = statusParseObjectMembers(
        base,
        baseLen,
        s_statusMembersA,
        kStatusMaxJsonFields
    );
    const int overlayCount = statusParseObjectMembers(
        overlay,
        overlayLen,
        s_statusMembersB,
        kStatusMaxJsonFields
    );
    if (baseCount < 0 || overlayCount < 0) {
        return false;
    }
    char *out = static_cast<char *>(malloc(baseLen + overlayLen + 4));
    if (out == nullptr) {
        return false;
    }
    size_t used = 0;
    out[used++] = '{';
    bool first = true;
    for (int i = 0; i < overlayCount; i++) {
        const StatusMemberSpan &member = s_statusMembersB[i];
        if (!first) {
            out[used++] = ',';
        }
        const size_t memberLen =
            (size_t)member.valueOff + (size_t)member.valueLen - (size_t)member.keyOff;
        memcpy(out + used, overlay + member.keyOff, memberLen);
        used += memberLen;
        first = false;
    }
    for (int i = 0; i < baseCount; i++) {
        const StatusMemberSpan &member = s_statusMembersA[i];
        bool overridden = false;
        for (int j = 0; j < overlayCount; j++) {
            const StatusMemberSpan &overlayMember = s_statusMembersB[j];
            if (overlayMember.keyLen == member.keyLen
                && memcmp(
                    overlay + overlayMember.keyOff,
                    base + member.keyOff,
                    member.keyLen
                ) == 0) {
                overridden = true;
                break;
            }
        }
        if (overridden) {
            continue;
        }
        if (!first) {
            out[used++] = ',';
        }
        const size_t memberLen =
            (size_t)member.valueOff + (size_t)member.valueLen - (size_t)member.keyOff;
        memcpy(out + used, base + member.keyOff, memberLen);
        used += memberLen;
        first = false;
    }
    out[used++] = '}';
    out[used] = '\0';
    *outBuf = out;
    *outLen = used;
    return true;
}

static char *statusBuildEnvelope(
    bool snapshot,
    uint32_t seq,
    const char *data,
    size_t dataLen,
    size_t *outLen
) {
    if (data == nullptr || dataLen == 0) {
        return nullptr;
    }
    char prefix[64];
    const int prefixLen = snprintf(
        prefix,
        sizeof(prefix),
        "{\"op\":\"%s\",\"seq\":%lu,\"data\":",
        snapshot ? "snapshot" : "patch",
        (unsigned long)seq
    );
    if (prefixLen <= 0 || (size_t)prefixLen >= sizeof(prefix)) {
        return nullptr;
    }
    const size_t totalLen = (size_t)prefixLen + dataLen + 1;
    char *out = static_cast<char *>(malloc(totalLen + 1));
    if (out == nullptr) {
        return nullptr;
    }
    memcpy(out, prefix, (size_t)prefixLen);
    memcpy(out + prefixLen, data, dataLen);
    out[prefixLen + dataLen] = '}';
    out[totalLen] = '\0';
    if (outLen != nullptr) {
        *outLen = totalLen;
    }
    return out;
}

static void statusWsForgetClient(int fd) {
    if (fd < 0 || s_statusLock == nullptr) {
        return;
    }
    statusLockTake();
    StatusWsClient *client = statusFindClientLocked(fd);
    if (client != nullptr) {
        statusReleaseClientLocked(client);
    }
    statusUnlock();
}

static void statusWsClearAll(void) {
    if (s_statusLock == nullptr) {
        return;
    }
    statusLockTake();
    for (int i = 0; i < kStatusWsClientMax; i++) {
        statusReleaseClientLocked(&s_statusClients[i]);
    }
    statusUnlock();
}

static void statusWsRegister(int fd) {
    if (fd < 0) {
        return;
    }
    statusLockTake();
    StatusWsClient *existing = statusFindClientLocked(fd);
    if (existing == nullptr) {
        StatusWsClient *slot = nullptr;
        for (int i = 0; i < kStatusWsClientMax; i++) {
            if (!s_statusClients[i].used) {
                slot = &s_statusClients[i];
                break;
            }
        }
        if (slot == nullptr) {
            statusUnlock();
            statusCloseFd(fd);
            return;
        }
        memset(slot, 0, sizeof(*slot));
        slot->used = true;
        slot->fd = fd;
        slot->generation = s_statusNextGeneration++;
        if (slot->generation == 0) {
            slot->generation = s_statusNextGeneration++;
        }
        slot->needsSnapshot = true;
    }
    statusUnlock();
    struct timeval timeout = {};
    timeout.tv_sec = 2;
    timeout.tv_usec = 0;
    (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
}

static int statusWsActiveClientCount(void) {
    if (s_statusLock == nullptr) {
        return 0;
    }
    int count = 0;
    statusLockTake();
    for (int i = 0; i < kStatusWsClientMax; i++) {
        StatusWsClient *client = &s_statusClients[i];
        if (!client->used) {
            continue;
        }
        if (s_server != nullptr
            && httpd_ws_get_fd_info(s_server, client->fd) != HTTPD_WS_CLIENT_WEBSOCKET) {
            statusReleaseClientLocked(client);
            continue;
        }
        count++;
    }
    statusUnlock();
    return count;
}

static bool statusWsIsTrackedFd(int fd) {
    if (fd < 0 || s_statusLock == nullptr) {
        return false;
    }
    statusLockTake();
    const bool tracked = statusFindClientLocked(fd) != nullptr;
    statusUnlock();
    return tracked;
}

static void statusWebLedBegin(void) {
    statusLockTake();
    s_statusWebLedHolds++;
    statusUnlock();
    STATUS_RGB.beginWebRequest();
}

static void statusWebLedEnd(void) {
    bool release = false;
    statusLockTake();
    if (s_statusWebLedHolds > 0) {
        s_statusWebLedHolds--;
        release = true;
    }
    statusUnlock();
    if (release) {
        STATUS_RGB.endWebRequest();
    }
}

static void statusWebLedReleaseAll(void) {
    uint32_t remaining = 0;
    statusLockTake();
    remaining = s_statusWebLedHolds;
    s_statusWebLedHolds = 0;
    statusUnlock();
    for (uint32_t i = 0; i < remaining; i++) {
        STATUS_RGB.endWebRequest();
    }
}

static void statusWsTrySendClient(int fd, uint32_t generation);

static void statusWsSendComplete(esp_err_t err, int socket, void *arg) {
    (void)socket;
    StatusSendArg *sendArg = static_cast<StatusSendArg *>(arg);
    if (sendArg == nullptr) {
        return;
    }
    statusWebLedEnd();
    const int fd = sendArg->fd;
    const uint32_t generation = sendArg->generation;
    char *payload = sendArg->payload;
    free(sendArg);
    free(payload);
    const bool failed = err != ESP_OK;
    bool kick = false;
    if (s_statusLock != nullptr) {
        statusLockTake();
        StatusWsClient *client = statusFindClientLocked(fd);
        if (client != nullptr && client->generation == generation) {
            client->sendInFlight = false;
            if (failed) {
                statusReleaseClientLocked(client);
                statusCloseFd(fd);
            } else if (client->pendingData != nullptr) {
                kick = true;
            }
        }
        statusUnlock();
    }
    if (!failed && kick) {
        statusWsTrySendClient(fd, generation);
    }
}

static void statusWsTrySendClient(int fd, uint32_t generation) {
    if (s_server == nullptr) {
        return;
    }
    char *payload = nullptr;
    size_t payloadLen = 0;
    statusLockTake();
    StatusWsClient *client = statusFindClientLocked(fd);
    if (client == nullptr || client->generation != generation || client->sendInFlight
        || client->pendingData == nullptr) {
        statusUnlock();
        return;
    }
    payload = statusBuildEnvelope(
        client->pendingIsSnapshot,
        client->pendingSeq,
        client->pendingData,
        client->pendingLen,
        &payloadLen
    );
    if (payload == nullptr) {
        statusReleaseClientLocked(client);
        statusCloseFd(fd);
        statusUnlock();
        return;
    }
    free(client->pendingData);
    client->pendingData = nullptr;
    client->pendingLen = 0;
    client->pendingIsSnapshot = false;
    client->sendInFlight = true;
    const uint32_t clientGeneration = client->generation;
    statusUnlock();
    StatusSendArg *arg = static_cast<StatusSendArg *>(malloc(sizeof(StatusSendArg)));
    if (arg == nullptr) {
        free(payload);
        statusLockTake();
        client = statusFindClientLocked(fd);
        if (client != nullptr && client->generation == clientGeneration) {
            statusReleaseClientLocked(client);
            statusCloseFd(fd);
        }
        statusUnlock();
        return;
    }
    arg->fd = fd;
    arg->generation = clientGeneration;
    arg->payload = payload;
    httpd_ws_frame_t frame = {};
    frame.final = true;
    frame.fragmented = false;
    frame.type = HTTPD_WS_TYPE_TEXT;
    frame.payload = reinterpret_cast<uint8_t *>(payload);
    frame.len = payloadLen;
    statusWebLedBegin();
    const esp_err_t err = httpd_ws_send_data_async(
        s_server,
        fd,
        &frame,
        statusWsSendComplete,
        arg
    );
    if (err != ESP_OK) {
        statusWebLedEnd();
        free(arg);
        free(payload);
        statusLockTake();
        client = statusFindClientLocked(fd);
        if (client != nullptr && client->generation == clientGeneration) {
            statusReleaseClientLocked(client);
            statusCloseFd(fd);
        }
        statusUnlock();
    }
}

static int hostHttpStatusCopyCached(PsramJsonBuffer *out) {
    if (out == nullptr) {
        return -1;
    }
    const uint32_t nowMs = hostHttpNowMs();
    statusLockTake();
    if (s_statusSnapshot == nullptr || s_statusSnapshotLen == 0) {
        s_statusRefreshRequested = true;
        statusUnlock();
        return 0;
    }
    if ((uint32_t)(nowMs - s_statusSnapshotMs) >= kStatusCompatStaleMs) {
        s_statusRefreshRequested = true;
    }
    out->clear();
    out->requireExternalMemory();
    const bool ok = out->reserve(s_statusSnapshotLen + 1)
        && out->appendBytes(s_statusSnapshot, s_statusSnapshotLen);
    statusUnlock();
    return ok ? 1 : -1;
}

static uint32_t statusBroadcastIntervalMs() {
    SettingsManager *settings = hostProductSettingsManager();
    uint16_t intervalMs = settings != nullptr
        ? settings->statusBroadcastMinIntervalMs()
        : DEFAULT_STATUS_BROADCAST_MIN_INTERVAL_MS;
    if (intervalMs < STATUS_BROADCAST_MIN_INTERVAL_MS_MIN) {
        intervalMs = STATUS_BROADCAST_MIN_INTERVAL_MS_MIN;
    }
    if (intervalMs > STATUS_BROADCAST_MIN_INTERVAL_MS_MAX) {
        intervalMs = STATUS_BROADCAST_MIN_INTERVAL_MS_MAX;
    }
    return (uint32_t)intervalMs;
}
#endif

#if !CONFIG_HTTPD_WS_SUPPORT
static void statusWsClearAll(void) {
}

static void statusWsForgetClient(int fd) {
    (void)fd;
}

static int statusWsActiveClientCount(void) {
    return 0;
}

static int hostHttpStatusCopyCached(PsramJsonBuffer *out) {
    return hostProductBuildGatewayStatusJson(out) ? 1 : -1;
}
#endif

void hostHttpStatusServiceTick(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    if (s_server == nullptr || s_statusLock == nullptr) {
        return;
    }
    bool hasClients = false;
    bool anyNeedSnapshot = false;
    bool refreshRequested = false;
    statusLockTake();
    for (int i = 0; i < kStatusWsClientMax; i++) {
        if (!s_statusClients[i].used) {
            continue;
        }
        hasClients = true;
        if (s_statusClients[i].needsSnapshot) {
            anyNeedSnapshot = true;
        }
    }
    if (!hasClients) {
        // No subscribed Status card: avoid collecting/building status on idle ticks.
        statusUnlock();
        return;
    }
    const uint32_t nowMs = hostHttpNowMs();
    const uint32_t intervalMs = statusBroadcastIntervalMs();
    refreshRequested = s_statusRefreshRequested;
    const bool snapshotMissing = s_statusSnapshot == nullptr;
    const uint32_t snapshotAge = snapshotMissing
        ? 0xFFFFFFFFu
        : (uint32_t)(nowMs - s_statusSnapshotMs);
    const bool intervalElapsed = snapshotMissing || snapshotAge >= intervalMs;
    const bool due = intervalElapsed
        && (snapshotMissing || refreshRequested || anyNeedSnapshot || hasClients);
    if (!due) {
        if (anyNeedSnapshot && !snapshotMissing) {
            int kickFds[kStatusWsClientMax];
            uint32_t kickGens[kStatusWsClientMax];
            int kickCount = 0;
            int failFds[kStatusWsClientMax];
            int failCount = 0;
            for (int i = 0; i < kStatusWsClientMax; i++) {
                StatusWsClient *client = &s_statusClients[i];
                if (!client->used || !client->needsSnapshot) {
                    continue;
                }
                if (!statusSetPendingLocked(
                        client,
                        true,
                        s_statusSeq,
                        s_statusSnapshot,
                        s_statusSnapshotLen)) {
                    failFds[failCount++] = client->fd;
                    statusReleaseClientLocked(client);
                    continue;
                }
                client->needsSnapshot = false;
                if (!client->sendInFlight && kickCount < kStatusWsClientMax) {
                    kickFds[kickCount] = client->fd;
                    kickGens[kickCount] = client->generation;
                    kickCount++;
                }
            }
            statusUnlock();
            for (int i = 0; i < failCount; i++) {
                statusCloseFd(failFds[i]);
            }
            for (int i = 0; i < kickCount; i++) {
                statusWsTrySendClient(kickFds[i], kickGens[i]);
            }
            return;
        }
        statusUnlock();
        return;
    }
    s_statusRefreshRequested = false;
    char *diffBase = s_statusSnapshot;
    const size_t diffBaseLen = s_statusSnapshotLen;
    statusUnlock();

    PsramJsonBuffer next;
    if (!hostProductBuildGatewayStatusJson(&next) || !next.ok()) {
        statusLockTake();
        s_statusRefreshRequested = true;
        statusUnlock();
        ESP_LOGW(kLogTag, "status service snapshot build failed");
        return;
    }
    size_t nextLen = 0;
    char *nextStr = next.detach(&nextLen);
    if (nextStr == nullptr || nextLen == 0) {
        free(nextStr);
        statusLockTake();
        s_statusRefreshRequested = true;
        statusUnlock();
        return;
    }

    PsramJsonBuffer patchData;
    bool hasPatch = false;
    if (diffBase != nullptr && diffBaseLen > 0) {
        if (!statusBuildPatchData(diffBase, diffBaseLen, nextStr, nextLen, &patchData, &hasPatch)) {
            hasPatch = false;
        }
    }

    int kickFds[kStatusWsClientMax];
    uint32_t kickGens[kStatusWsClientMax];
    int kickCount = 0;
    int failFds[kStatusWsClientMax];
    int failCount = 0;
    char *oldSnapshot = nullptr;

    statusLockTake();
    const uint32_t broadcastMs = hostHttpNowMs();
    oldSnapshot = s_statusSnapshot;
    s_statusSnapshot = nextStr;
    s_statusSnapshotLen = nextLen;
    s_statusSnapshotMs = broadcastMs;
    s_statusSeq++;
    const uint32_t seq = s_statusSeq;
    for (int i = 0; i < kStatusWsClientMax; i++) {
        StatusWsClient *client = &s_statusClients[i];
        if (!client->used) {
            continue;
        }
        bool prepareFailed = false;
        if (client->needsSnapshot) {
            if (!statusSetPendingLocked(client, true, seq, nextStr, nextLen)) {
                prepareFailed = true;
            } else {
                client->needsSnapshot = false;
            }
        } else if (hasPatch) {
            if (client->pendingIsSnapshot) {
                if (!statusSetPendingLocked(client, true, seq, nextStr, nextLen)) {
                    prepareFailed = true;
                }
            } else if (client->pendingData != nullptr) {
                char *merged = nullptr;
                size_t mergedLen = 0;
                if (statusMergeJsonObjects(
                        client->pendingData,
                        client->pendingLen,
                        patchData.c_str(),
                        patchData.length(),
                        &merged,
                        &mergedLen)) {
                    free(client->pendingData);
                    client->pendingData = merged;
                    client->pendingLen = mergedLen;
                    client->pendingSeq = seq;
                } else if (!statusSetPendingLocked(client, true, seq, nextStr, nextLen)) {
                    prepareFailed = true;
                }
            } else if (!statusSetPendingLocked(
                           client,
                           false,
                           seq,
                           patchData.c_str(),
                           patchData.length())) {
                prepareFailed = true;
            }
        }
        if (prepareFailed) {
            failFds[failCount++] = client->fd;
            statusReleaseClientLocked(client);
            continue;
        }
        if (client->pendingData != nullptr && !client->sendInFlight
            && kickCount < kStatusWsClientMax) {
            kickFds[kickCount] = client->fd;
            kickGens[kickCount] = client->generation;
            kickCount++;
        }
    }
    statusUnlock();

    free(oldSnapshot);
    for (int i = 0; i < failCount; i++) {
        statusCloseFd(failFds[i]);
    }
    for (int i = 0; i < kickCount; i++) {
        statusWsTrySendClient(kickFds[i], kickGens[i]);
    }
#endif
}

static void hostHttpSendDeviceUpsertBatch(const uint8_t ieeeBatch[][8], int count) {
    if (s_server == nullptr || ieeeBatch == nullptr || count <= 0) {
        return;
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr || settings->deviceMap() == nullptr) {
        return;
    }
    // One WS frame per rate-limit window with all coalesced devices.
    // Per-IEEE upsert storms made the console look continuously updating.
    PsramJsonBuffer message;
    message += "{\"op\":\"upsert\",\"devices\":[";
    int written = 0;
    for (int i = 0; i < count; i++) {
        PsramJsonBuffer deviceJson = settings->deviceMap()->entryJson(
            ieeeBatch[i],
            hostDeviceIsOnline,
            hostDeviceLastRssiDbm,
            hostDeviceAppendListTelemetry
        );
        if (!deviceJson.ok() || deviceJson.length() == 0) {
            continue;
        }
        if (written > 0) {
            message += ",";
        }
        message += deviceJson.c_str();
        written++;
    }
    message += "]}";
    if (!message.ok() || written <= 0 || message.length() == 0) {
        return;
    }
    broadcastToTrackedWs(s_server, s_deviceWsFds, &s_deviceWsCount, message.c_str(), message.length());
}

static void hostHttpDeviceLiveFlushTimerCb(void * /*arg*/) {
    hostHttpFlushDeviceLiveIfDue();
}

static void hostHttpEnsureDeviceLiveFlushTimer(void) {
    if (s_deviceLiveFlushTimer != nullptr) {
        return;
    }
    esp_timer_create_args_t args = {};
    args.callback = &hostHttpDeviceLiveFlushTimerCb;
    args.arg = nullptr;
    args.dispatch_method = ESP_TIMER_TASK;
    args.name = "ws_dev_live";
    if (esp_timer_create(&args, &s_deviceLiveFlushTimer) != ESP_OK) {
        s_deviceLiveFlushTimer = nullptr;
        ESP_LOGW(kLogTag, "ws device live flush timer create failed");
    }
}

static void hostHttpStopDeviceLiveFlushTimer(void) {
    if (s_deviceLiveFlushTimer != nullptr) {
        esp_timer_stop(s_deviceLiveFlushTimer);
    }
}

static void hostHttpArmDeviceLiveFlushTimer(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return;
    }
    hostHttpEnsureDeviceLiveFlushTimer();
    if (s_deviceLiveFlushTimer == nullptr) {
        return;
    }
    hostHttpDeviceLiveLock();
    const uint32_t nowMs = hostHttpNowMs();
    const uint16_t intervalMs = settings->wsBroadcastRateLimitMs();
    const uint32_t waitMs = s_deviceLiveRateLimit.msUntilReady(nowMs, intervalMs);
    const bool arm = waitMs != UINT32_MAX && waitMs > 0;
    hostHttpDeviceLiveUnlock();
    hostHttpStopDeviceLiveFlushTimer();
    if (!arm) {
        return;
    }
    // Deadline flush: accumulated events fire when the rate window ends,
    // without waiting for another inbound device event.
    const esp_err_t err = esp_timer_start_once(
        s_deviceLiveFlushTimer,
        (uint64_t)waitMs * 1000ULL
    );
    if (err != ESP_OK) {
        ESP_LOGW(kLogTag, "ws device live flush timer arm failed: %s", esp_err_to_name(err));
    }
#endif
}

static void hostHttpFlushDeviceLiveIfDue(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    if (s_server == nullptr) {
        return;
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return;
    }
    uint8_t batch[WsDeviceLiveRateLimit::kMaxPending][8];
    int count = 0;
    hostHttpDeviceLiveLock();
    const uint32_t nowMs = hostHttpNowMs();
    const uint16_t intervalMs = settings->wsBroadcastRateLimitMs();
    count = s_deviceLiveRateLimit.harvestDue(
        nowMs,
        intervalMs,
        batch,
        WsDeviceLiveRateLimit::kMaxPending
    );
    const bool stillPending = s_deviceLiveRateLimit.anyPending();
    hostHttpDeviceLiveUnlock();
    if (count <= 0) {
        if (stillPending) {
            hostHttpArmDeviceLiveFlushTimer();
        } else {
            hostHttpStopDeviceLiveFlushTimer();
        }
        return;
    }
    hostHttpStopDeviceLiveFlushTimer();
    hostHttpSendDeviceUpsertBatch(batch, count);
    // If anything was re-noted during send, arm the next window deadline.
    hostHttpDeviceLiveLock();
    const bool needsArm = s_deviceLiveRateLimit.anyPending();
    hostHttpDeviceLiveUnlock();
    if (needsArm) {
        hostHttpArmDeviceLiveFlushTimer();
    }
#endif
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
#if defined(BOARD_HOST_S3)
    // S3 native Wi-Fi + small default TCP windows: one-shot httpd_resp_send of
    // ~180 KiB index.gz stalls mid-transfer (lab: curl 5s timeout at ~88 KiB;
    // /api/status OK). Chunked send yields between pieces so the Wi-Fi/TCP stack
    // can drain; P4 keeps the single-send path (Hosted Wi-Fi + 64 KiB windows).
    constexpr size_t kChunkBytes = 4096;
    size_t offset = 0;
    while (offset < payloadLen) {
        size_t chunk = payloadLen - offset;
        if (chunk > kChunkBytes) {
            chunk = kChunkBytes;
        }
        const esp_err_t err = httpd_resp_send_chunk(
            request,
            reinterpret_cast<const char *>(payload + offset),
            chunk
        );
        if (err != ESP_OK) {
            ESP_LOGW(
                kLogTag,
                "gzip asset chunk send failed at %u/%u: %s",
                (unsigned)offset,
                (unsigned)payloadLen,
                esp_err_to_name(err)
            );
            httpd_resp_send_chunk(request, nullptr, 0);
            return err;
        }
        offset += chunk;
        if (offset < payloadLen) {
            vTaskDelay(1);
        }
    }
    return httpd_resp_send_chunk(request, nullptr, 0);
#else
    return httpd_resp_send(request, reinterpret_cast<const char *>(payload), payloadLen);
#endif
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
    const bool ok = hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin, true);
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
    const int copied = hostHttpStatusCopyCached(&json);
    if (copied != 1 || !json.ok()) {
        if (copied == 0) {
            httpd_resp_set_status(request, "503 Service Unavailable");
            return httpd_resp_send(request, "Status warming up", HTTPD_RESP_USE_STRLEN);
        }
        hostLogJsonAllocOom("gateway_status");
        httpd_resp_set_status(request, "507 Insufficient Storage");
        return httpd_resp_send(request, "Out of memory", HTTPD_RESP_USE_STRLEN);
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, json.c_str(), json.length());
}

static esp_err_t handleDiagnosticsCoredumpGet(httpd_req_t *request) {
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
    const bool authorized =
        hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin, false);
    free(cookieHeader);
    if (!authorized) {
        httpd_resp_set_status(request, "403 Forbidden");
        return httpd_resp_send(request, "Forbidden", HTTPD_RESP_USE_STRLEN);
    }

    uint32_t dumpSize = 0;
    if (!hostForensicsCoredumpInfo(&dumpSize) || dumpSize == 0) {
        httpd_resp_set_status(request, "404 Not Found");
        return httpd_resp_send(request, "No coredump", HTTPD_RESP_USE_STRLEN);
    }

    char disposition[96];
    snprintf(
        disposition,
        sizeof(disposition),
        "attachment; filename=\"coredump-%s.bin\"",
        FIRMWARE_VERSION
    );
    httpd_resp_set_type(request, "application/octet-stream");
    httpd_resp_set_hdr(request, "Content-Disposition", disposition);
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");

    // Bounded chunks: the dump is up to the 64 KiB partition and must not need
    // a whole-image buffer. Read-only; nothing here erases the partition.
    uint8_t chunk[4096];
    uint32_t offset = 0;
    while (offset < dumpSize) {
        size_t wanted = dumpSize - offset;
        if (wanted > sizeof(chunk)) {
            wanted = sizeof(chunk);
        }
        if (!hostForensicsCoredumpRead(offset, chunk, wanted)) {
            httpd_resp_send_chunk(request, nullptr, 0);
            return ESP_FAIL;
        }
        const esp_err_t err = httpd_resp_send_chunk(
            request,
            reinterpret_cast<const char *>(chunk),
            wanted
        );
        if (err != ESP_OK) {
            httpd_resp_send_chunk(request, nullptr, 0);
            return err;
        }
        offset += static_cast<uint32_t>(wanted);
        vTaskDelay(1);
    }
    return httpd_resp_send_chunk(request, nullptr, 0);
}

static bool webConnectionsRequestSignedIn(httpd_req_t *request) {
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
    const bool authorized =
        hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin, false);
    free(cookieHeader);
    return authorized;
}

struct WebConnectionEntry {
    char ip[48];
    uint16_t port;
    char kind[12];
    char route[24];
};

static int compareWebConnections(const void *left, const void *right) {
    const WebConnectionEntry *a = static_cast<const WebConnectionEntry *>(left);
    const WebConnectionEntry *b = static_cast<const WebConnectionEntry *>(right);
    const int ipCmp = strcmp(a->ip, b->ip);
    if (ipCmp != 0) {
        return ipCmp;
    }
    if (a->port != b->port) {
        return a->port < b->port ? -1 : 1;
    }
    const int kindCmp = strcmp(a->kind, b->kind);
    if (kindCmp != 0) {
        return kindCmp;
    }
    return strcmp(a->route, b->route);
}

static bool fdListContains(const int *fds, int count, int fd) {
    if (fds == nullptr) {
        return false;
    }
    for (int i = 0; i < count; i++) {
        if (fds[i] == fd) {
            return true;
        }
    }
    return false;
}

static void classifyWebConnection(int fd, char *kindOut, size_t kindSize, char *routeOut, size_t routeSize) {
    snprintf(kindOut, kindSize, "http");
    snprintf(routeOut, routeSize, "/");
#if CONFIG_HTTPD_WS_SUPPORT
    if (fdListContains(s_deviceWsFds, s_deviceWsCount, fd)) {
        snprintf(kindOut, kindSize, "websocket");
        snprintf(routeOut, routeSize, "/ws/devices");
        return;
    }
    if (fdListContains(s_consoleWsFds, s_consoleWsCount, fd)) {
        snprintf(kindOut, kindSize, "websocket");
        snprintf(routeOut, routeSize, "/ws/consoles");
        return;
    }
    if (fdListContains(s_interconnectWsFds, s_interconnectWsCount, fd)) {
        snprintf(kindOut, kindSize, "websocket");
        snprintf(routeOut, routeSize, "/ws/interconnect");
        return;
    }
    if (statusWsIsTrackedFd(fd)) {
        snprintf(kindOut, kindSize, "websocket");
        snprintf(routeOut, routeSize, "/ws/status");
        return;
    }
    if (s_server != nullptr && httpd_ws_get_fd_info(s_server, fd) == HTTPD_WS_CLIENT_WEBSOCKET) {
        snprintf(kindOut, kindSize, "websocket");
        snprintf(routeOut, routeSize, "/ws/other");
    }
#else
    (void)fd;
#endif
}

static bool formatWebPeerEndpoint(
    const struct sockaddr_storage &addr,
    char *ipOut,
    size_t ipOutSize,
    uint16_t *portOut
) {
    if (addr.ss_family == AF_INET) {
        const struct sockaddr_in *in = reinterpret_cast<const struct sockaddr_in *>(&addr);
        if (inet_ntop(AF_INET, &in->sin_addr, ipOut, (socklen_t)ipOutSize) == nullptr) {
            return false;
        }
        *portOut = ntohs(in->sin_port);
        return true;
    }
    if (addr.ss_family == AF_INET6) {
        const struct sockaddr_in6 *in6 = reinterpret_cast<const struct sockaddr_in6 *>(&addr);
        const uint8_t *bytes = in6->sin6_addr.s6_addr;
        bool v4Mapped = bytes[10] == 0xFF && bytes[11] == 0xFF;
        for (int i = 0; i < 10 && v4Mapped; i++) {
            if (bytes[i] != 0) {
                v4Mapped = false;
            }
        }
        if (v4Mapped) {
            snprintf(
                ipOut,
                ipOutSize,
                "%u.%u.%u.%u",
                (unsigned)bytes[12],
                (unsigned)bytes[13],
                (unsigned)bytes[14],
                (unsigned)bytes[15]
            );
        } else if (inet_ntop(AF_INET6, &in6->sin6_addr, ipOut, (socklen_t)ipOutSize) == nullptr) {
            return false;
        }
        *portOut = ntohs(in6->sin6_port);
        return true;
    }
    return false;
}

static esp_err_t handleWebConnectionsGet(httpd_req_t *request) {
    if (!webConnectionsRequestSignedIn(request)) {
        httpd_resp_set_status(request, "401 Unauthorized");
        return httpd_resp_send(request, "Unauthorized", HTTPD_RESP_USE_STRLEN);
    }
    static constexpr int kWebConnectionListCap = 55;
    WebConnectionEntry entries[kWebConnectionListCap];
    int entryCount = 0;
    if (s_server != nullptr) {
#if CONFIG_HTTPD_WS_SUPPORT
        pruneTrackedWsClients(s_deviceWsFds, &s_deviceWsCount);
        pruneTrackedWsClients(s_consoleWsFds, &s_consoleWsCount);
        pruneTrackedWsClients(s_interconnectWsFds, &s_interconnectWsCount);
        (void)statusWsActiveClientCount();
#endif
        int clientFds[kWebConnectionListCap];
        size_t clientCount = kWebConnectionListCap;
        if (httpd_get_client_list(s_server, &clientCount, clientFds) == ESP_OK) {
            const int requestFd = httpd_req_to_sockfd(request);
            for (size_t i = 0; i < clientCount && entryCount < kWebConnectionListCap; i++) {
                const int fd = clientFds[i];
                if (fd < 0 || fd == requestFd) {
                    continue;
                }
                struct sockaddr_storage addr = {};
                socklen_t addrLen = sizeof(addr);
                if (getpeername(fd, reinterpret_cast<struct sockaddr *>(&addr), &addrLen) != 0) {
                    continue;
                }
                WebConnectionEntry *entry = &entries[entryCount];
                memset(entry, 0, sizeof(*entry));
                if (!formatWebPeerEndpoint(addr, entry->ip, sizeof(entry->ip), &entry->port)) {
                    continue;
                }
                classifyWebConnection(fd, entry->kind, sizeof(entry->kind), entry->route, sizeof(entry->route));
                entryCount++;
            }
        }
    }
    if (entryCount > 1) {
        qsort(entries, (size_t)entryCount, sizeof(entries[0]), compareWebConnections);
    }
    PsramJsonBuffer json;
    json += "{\"connections\":[";
    for (int i = 0; i < entryCount; i++) {
        if (i > 0) {
            json += ",";
        }
        const WebConnectionEntry *entry = &entries[i];
        char portText[12];
        snprintf(portText, sizeof(portText), "%u", (unsigned)entry->port);
        json += "{\"ip\":\"";
        json += entry->ip;
        json += "\",\"port\":";
        json += portText;
        json += ",\"kind\":\"";
        json += entry->kind;
        json += "\",\"route\":\"";
        json += entry->route;
        json += "\"}";
    }
    json += "]}";
    if (!json.ok()) {
        hostLogJsonAllocOom("web_connections");
        httpd_resp_set_status(request, "507 Insufficient Storage");
        return httpd_resp_send(request, "Out of memory", HTTPD_RESP_USE_STRLEN);
    }
    httpd_resp_set_type(request, "application/json");
    httpd_resp_set_hdr(request, "Cache-Control", "no-store");
    return httpd_resp_send(request, json.c_str(), json.length());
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

static esp_err_t hostHttpErrorHandler(httpd_req_t *request, httpd_err_code_t error) {
    if (request == nullptr) {
        return ESP_FAIL;
    }
    httpd_resp_set_hdr(request, "Connection", "close");
    httpd_resp_set_hdr(request, kHostBootIdHeader, hostBootId());
    return httpd_resp_send_err(request, error, nullptr);
}

#if CONFIG_HTTPD_WS_SUPPORT
enum LiveWsKind : uintptr_t {
    LiveWsDevices = 1,
    LiveWsConsoles = 2,
    LiveWsInterconnect = 3,
    LiveWsStatus = 4,
};

static void rememberLiveWsByKind(LiveWsKind kind, int fd) {
    if (kind == LiveWsDevices) {
        rememberWsClient(s_deviceWsFds, &s_deviceWsCount, fd);
    } else if (kind == LiveWsConsoles) {
        rememberWsClient(s_consoleWsFds, &s_consoleWsCount, fd);
    } else if (kind == LiveWsInterconnect) {
        rememberWsClient(s_interconnectWsFds, &s_interconnectWsCount, fd);
    } else if (kind == LiveWsStatus) {
        statusWsRegister(fd);
    }
}

static void forgetLiveWsByKind(LiveWsKind kind, int fd) {
    if (kind == LiveWsDevices) {
        forgetWsClient(s_deviceWsFds, &s_deviceWsCount, fd);
    } else if (kind == LiveWsConsoles) {
        forgetWsClient(s_consoleWsFds, &s_consoleWsCount, fd);
    } else if (kind == LiveWsInterconnect) {
        forgetWsClient(s_interconnectWsFds, &s_interconnectWsCount, fd);
    } else if (kind == LiveWsStatus) {
        statusWsForgetClient(fd);
    }
}

#if CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT
// ESP-IDF does not invoke the WS handler on handshake — register the fd here.
static esp_err_t liveWsPostHandshake(httpd_req_t *request) {
    if (request == nullptr) {
        return ESP_OK;
    }
    WebActivityLedHold webLed;
    const LiveWsKind kind = static_cast<LiveWsKind>(reinterpret_cast<uintptr_t>(request->user_ctx));
    rememberLiveWsByKind(kind, httpd_req_to_sockfd(request));
    return ESP_OK;
}
#endif

// Live sockets: UI sends {"op":"ping"}; reply {"op":"pong"}. /ws/devices also gets upserts.
static esp_err_t handleLiveWebSocket(httpd_req_t *request) {
    WebActivityLedHold webLed;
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
    // IDF httpd reserves 3 sockets internally; with CONFIG_LWIP_MAX_SOCKETS=58
    // the hard max is 55 (log: "max allowed 55").
    config.max_open_sockets = 55;
    config.stack_size = 16384;
    config.send_wait_timeout = 30;
    // Joined firmware ZIP upload can take minutes on slow SoftAP links.
    config.recv_wait_timeout = 300;
    // Keep HTTP workers off CPU1 (SMTP core isolation intent from smtp-send).
    config.core_id = 0;
#if CONFIG_HTTPD_WS_SUPPORT
    config.close_fn = onHttpdSessionClose;
#endif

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
    registerUri(s_server, "/api/web-connections", HTTP_GET, handleWebConnectionsGet);
    registerUri(
        s_server,
        "/api/diagnostics/coredump",
        HTTP_GET,
        handleDiagnosticsCoredumpGet
    );
    hostProductRegisterRoutes(s_server);
    for (httpd_err_code_t code = HTTPD_500_INTERNAL_SERVER_ERROR;
         code < HTTPD_ERR_CODE_MAX;
         code = static_cast<httpd_err_code_t>(code + 1)) {
        if (code != HTTPD_ERR_CODE_MAX) {
            (void)httpd_register_err_handler(s_server, code, hostHttpErrorHandler);
        }
    }
#if CONFIG_HTTPD_WS_SUPPORT
    registerWebSocket(s_server, "/ws/devices", LiveWsDevices);
    registerWebSocket(s_server, "/ws/consoles", LiveWsConsoles);
    registerWebSocket(s_server, "/ws/interconnect", LiveWsInterconnect);
    registerWebSocket(s_server, "/ws/status", LiveWsStatus);
#endif

    ESP_LOGI(kLogTag, "HTTP console listening on port %d", kListenPort);
    return true;
}

bool hostHttpBegin(void) {
    hostAuthBegin();
    hostHttpEnsureDeviceLiveFlushTimer();
#if CONFIG_HTTPD_WS_SUPPORT
    statusEnsureLock();
#endif
    return startServerOnce();
}

void hostHttpEnd(void) {
    hostHttpStopDeviceLiveFlushTimer();
    if (s_server == nullptr) {
        return;
    }
    clearDeviceWsClients();
    httpd_stop(s_server);
#if CONFIG_HTTPD_WS_SUPPORT
    statusWebLedReleaseAll();
#endif
    s_server = nullptr;
    ESP_LOGI(kLogTag, "HTTP console stopped");
}

void hostHttpNotifyDeviceLiveChanged(const uint8_t ieee[8]) {
#if CONFIG_HTTPD_WS_SUPPORT
    if (s_server == nullptr || ieee == nullptr || s_deviceWsCount <= 0) {
        return;
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr) {
        return;
    }
    hostHttpDeviceLiveLock();
    s_deviceLiveRateLimit.note(ieee);
    const uint32_t nowMs = hostHttpNowMs();
    const uint16_t intervalMs = settings->wsBroadcastRateLimitMs();
    const bool dueNow = s_deviceLiveRateLimit.ready(nowMs, intervalMs);
    hostHttpDeviceLiveUnlock();
    if (dueNow) {
        hostHttpFlushDeviceLiveIfDue();
    } else {
        // Window still open: keep collecting and guarantee a deadline flush.
        hostHttpArmDeviceLiveFlushTimer();
    }
#else
    (void)ieee;
#endif
}

void hostHttpPumpDeviceLiveBroadcasts(void) {
    // Backup path if the one-shot timer is unavailable; deadline timer is primary.
    hostHttpFlushDeviceLiveIfDue();
}

void hostHttpBroadcastDevicesReload(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    hostHttpStopDeviceLiveFlushTimer();
    hostHttpDeviceLiveLock();
    s_deviceLiveRateLimit.clearAll();
    hostHttpDeviceLiveUnlock();
    static const char kReload[] = "{\"op\":\"reload\"}";
    broadcastToTrackedWs(s_server, s_deviceWsFds, &s_deviceWsCount, kReload, sizeof(kReload) - 1);
#endif
}

void hostHttpBroadcastConsolesReload(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    static const char kReload[] = "{\"op\":\"reload\"}";
    broadcastToTrackedWs(s_server, s_consoleWsFds, &s_consoleWsCount, kReload, sizeof(kReload) - 1);
#endif
}

void hostHttpBroadcastDeviceRemoved(const uint8_t ieee[8]) {
#if CONFIG_HTTPD_WS_SUPPORT
    if (s_server == nullptr || ieee == nullptr) {
        return;
    }
    hostHttpDeviceLiveLock();
    s_deviceLiveRateLimit.clearIeee(ieee);
    const bool stillPending = s_deviceLiveRateLimit.anyPending();
    hostHttpDeviceLiveUnlock();
    if (!stillPending) {
        hostHttpStopDeviceLiveFlushTimer();
    }
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr || settings->deviceMap() == nullptr) {
        return;
    }
    String message = "{\"op\":\"remove\",\"ieee\":\"";
    message += settings->deviceMap()->formatIeee(ieee);
    message += "\"}";
    broadcastToTrackedWs(s_server, s_deviceWsFds, &s_deviceWsCount, message.c_str(), message.length());
#else
    (void)ieee;
#endif
}

void hostHttpBroadcastInterconnectLive(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    if (s_server == nullptr) {
        return;
    }
    InterconnectStore *store = hostProductInterconnectStore();
    if (store == nullptr) {
        return;
    }
    PsramJsonBuffer status = store->statusJson(hostInterconnectPairingWaitRemainingMs());
    if (!status.ok()) {
        return;
    }
    PsramJsonBuffer message;
    message += "{\"op\":\"update\",\"interconnect\":";
    message += status.c_str();
    message += "}";
    if (!message.ok()) {
        return;
    }
    broadcastToTrackedWs(
        s_server,
        s_interconnectWsFds,
        &s_interconnectWsCount,
        message.c_str(),
        message.length()
    );
#endif
}

int hostHttpActiveWebSocketCount(void) {
#if CONFIG_HTTPD_WS_SUPPORT
    if (s_server == nullptr) {
        return 0;
    }
    pruneTrackedWsClients(s_deviceWsFds, &s_deviceWsCount);
    pruneTrackedWsClients(s_consoleWsFds, &s_consoleWsCount);
    pruneTrackedWsClients(s_interconnectWsFds, &s_interconnectWsCount);
    const int statusWsCount = statusWsActiveClientCount();
    const int trackedLiveWs =
        s_deviceWsCount + s_consoleWsCount + s_interconnectWsCount + statusWsCount;

    // httpd_get_client_list + httpd_ws_get_fd_info is the transport view. Our
    // post-handshake tables are the route view (devices/consoles/interconnect).
    // Take the max so a missed register or a brief httpd classification miss
    // cannot under-report live WebSocket consoles.
    static constexpr size_t kClientFdCap = 55;
    int clientFds[kClientFdCap];
    size_t clientCount = kClientFdCap;
    if (httpd_get_client_list(s_server, &clientCount, clientFds) != ESP_OK) {
        return trackedLiveWs;
    }
    int httpdLiveWs = 0;
    for (size_t i = 0; i < clientCount; i++) {
        if (httpd_ws_get_fd_info(s_server, clientFds[i]) == HTTPD_WS_CLIENT_WEBSOCKET) {
            httpdLiveWs++;
        }
    }
    return httpdLiveWs > trackedLiveWs ? httpdLiveWs : trackedLiveWs;
#else
    return 0;
#endif
}

int hostHttpActiveConnectionCount(void) {
    if (s_server == nullptr) {
        return 0;
    }
    pruneTrackedWsClients(s_deviceWsFds, &s_deviceWsCount);
    pruneTrackedWsClients(s_consoleWsFds, &s_consoleWsCount);
    pruneTrackedWsClients(s_interconnectWsFds, &s_interconnectWsCount);
    (void)statusWsActiveClientCount();
    static constexpr size_t kClientFdCap = 55;
    int clientFds[kClientFdCap];
    size_t clientCount = kClientFdCap;
    if (httpd_get_client_list(s_server, &clientCount, clientFds) != ESP_OK) {
        return hostHttpActiveWebSocketCount();
    }
    return (int)clientCount;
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
