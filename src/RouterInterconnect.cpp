#if defined(BOARD_ROLE_HOST)

#include <esp_wifi.h>
#define WIFI_MODE_T_DEFINED_BY_ESP_WIFI 1

#include "RouterInterconnect.h"
#include "HostDeviceSearch.h"
#include "Logger.h"
#include "StatusRgb.h"
#include "ZigbeeSpiProxy.h"

#include <esp_heap_caps.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <mbedtls/gcm.h>
#include <string.h>

namespace {

constexpr size_t kNonceLen = 12;
constexpr size_t kTagLen = 16;
constexpr size_t kHeaderLen = 1 + 1 + 2 + kNonceLen;  // ver type len nonce
constexpr uint32_t kIoTimeoutMs = 3000;
// Incoming exchanges are served on the host service/tick context; keep a stalled
// connection from freezing search sequencing/product work for the full 3 s.
constexpr uint32_t kListenerIoTimeoutMs = 1000;
constexpr uint8_t kSearchDeliveryRetries = 2;
constexpr uint32_t kSearchRetryDelayMs = 1000;

void u16Be(uint8_t out[2], uint16_t value) {
    out[0] = (uint8_t)((value >> 8) & 0xFF);
    out[1] = (uint8_t)(value & 0xFF);
}

uint16_t u16FromBe(const uint8_t in[2]) {
    return (uint16_t)(((uint16_t)in[0] << 8) | in[1]);
}

void formatMacText(const uint8_t mac[6], char out[18]) {
    snprintf(
        out,
        18,
        "%02x:%02x:%02x:%02x:%02x:%02x",
        mac[0],
        mac[1],
        mac[2],
        mac[3],
        mac[4],
        mac[5]
    );
}

void formatClientRemoteIp(WiFiClient &client, char out[16]) {
    IPAddress remote = client.remoteIP();
    if (remote == IPAddress((uint32_t)0)) {
        out[0] = '\0';
        return;
    }
    snprintf(out, 16, "%u.%u.%u.%u", remote[0], remote[1], remote[2], remote[3]);
}

const char *interconnectMsgTypeName(uint8_t type) {
    switch (type) {
        case InterconnectMsgJustBooted:
            return "just_booted";
        case InterconnectMsgVariable:
            return "variable";
        case InterconnectMsgCheckAlive:
            return "check_alive";
        case InterconnectMsgZigbeePacket:
            return "zigbee_packet";
        case InterconnectMsgSearchStart:
            return "search_start";
        case InterconnectMsgSearchStop:
            return "search_stop";
        case InterconnectMsgRebind:
            return "rebind";
        case InterconnectMsgRebindResult:
            return "rebind_result";
        default:
            return "unknown";
    }
}

void formatMsgType(uint8_t type, char *out, size_t outSize) {
    const char *name = interconnectMsgTypeName(type);
    if (strcmp(name, "unknown") == 0) {
        snprintf(out, outSize, "unknown(%u)", (unsigned)type);
    } else {
        snprintf(out, outSize, "%s", name);
    }
}

size_t buildIdentityPayload(
    const char *name,
    const uint8_t mac[6],
    const char *version,
    uint8_t *out,
    size_t outCap
) {
    if (out == nullptr || outCap == 0) {
        return 0;
    }
    const size_t nameLen = strnlen(name != nullptr ? name : "", INTERCONNECT_NAME_MAX);
    const size_t versionLen = strnlen(version != nullptr ? version : "", INTERCONNECT_FW_VERSION_MAX);
    const size_t total = 1 + nameLen + 6 + 1 + versionLen;
    if (total > outCap) {
        return 0;
    }
    size_t pos = 0;
    out[pos++] = (uint8_t)nameLen;
    if (nameLen > 0) {
        memcpy(out + pos, name, nameLen);
        pos += nameLen;
    }
    memcpy(out + pos, mac, 6);
    pos += 6;
    out[pos++] = (uint8_t)versionLen;
    if (versionLen > 0) {
        memcpy(out + pos, version, versionLen);
        pos += versionLen;
    }
    return pos;
}

void appendLogText(char *buffer, size_t capacity, size_t *pos, const char *text) {
    if (text == nullptr || *pos >= capacity - 1) {
        return;
    }
    const size_t len = strlen(text);
    const size_t room = capacity - 1 - *pos;
    const size_t copyLen = len < room ? len : room;
    memcpy(buffer + *pos, text, copyLen);
    *pos += copyLen;
    buffer[*pos] = '\0';
}

bool isPrintableTrafficByte(uint8_t byte) {
    return byte >= 0x20 && byte <= 0x7E;
}

void appendQuotedPrintable(
    char *buffer,
    size_t capacity,
    size_t *pos,
    const uint8_t *bytes,
    size_t len,
    bool truncated
) {
    appendLogText(buffer, capacity, pos, "\"");
    for (size_t i = 0; i < len && *pos + 3 < capacity; i++) {
        const char c = (char)bytes[i];
        if (c == '"' || c == '\\') {
            appendLogText(buffer, capacity, pos, "\\");
        }
        char one[2] = {c, '\0'};
        appendLogText(buffer, capacity, pos, one);
    }
    if (truncated) {
        appendLogText(buffer, capacity, pos, "...");
    }
    appendLogText(buffer, capacity, pos, "\"");
}

size_t buildReadablePayload(
    const uint8_t *payload,
    size_t len,
    char *out,
    size_t outCap
) {
    if (payload == nullptr || len == 0 || out == nullptr || outCap == 0) {
        return 0;
    }
    bool allPrintable = true;
    for (size_t i = 0; i < len; i++) {
        if (!isPrintableTrafficByte(payload[i])) {
            allPrintable = false;
            break;
        }
    }
    if (allPrintable) {
        const size_t copyLen = len < outCap - 1 ? len : outCap - 1;
        memcpy(out, payload, copyLen);
        out[copyLen] = '\0';
        return copyLen;
    }
    size_t outPos = 0;
    out[0] = '\0';
    bool haveRun = false;
    size_t i = 0;
    while (i < len && outPos + 8 < outCap) {
        while (i < len && !isPrintableTrafficByte(payload[i])) {
            i++;
        }
        const size_t start = i;
        while (i < len && isPrintableTrafficByte(payload[i])) {
            i++;
        }
        const size_t runLen = i - start;
        if (runLen < 4) {
            continue;
        }
        if (haveRun && outPos + 1 < outCap - 1) {
            out[outPos++] = '|';
        }
        for (size_t j = start; j < i && outPos + 1 < outCap - 1; j++) {
            out[outPos++] = (char)payload[j];
        }
        out[outPos] = '\0';
        haveRun = true;
    }
    return haveRun ? outPos : 0;
}

}  // namespace

RouterInterconnect::RouterInterconnect(InterconnectStore *store) : interconnectStore(store) {}

void RouterInterconnect::noteLiveUiChanged() {
    if (liveChangedHandler != nullptr) {
        liveChangedHandler();
    }
}

bool RouterInterconnect::trafficLogEnabled(const uint8_t peerMac[6], const char *peerIp) const {
    if (interconnectStore == nullptr) {
        return false;
    }
    const InterconnectSettings &settings = interconnectStore->settings();
    if (settings.role == InterconnectRoleExtender) {
        return settings.logTraffic && settings.hasMain;
    }
    if (peerMac != nullptr) {
        for (int i = 0; i < INTERCONNECT_MAX_REPEATERS; i++) {
            const InterconnectPeer *peer = interconnectStore->peerAt(i);
            if (peer != nullptr && peer->used && memcmp(peer->mac, peerMac, 6) == 0) {
                return peer->logTraffic;
            }
        }
    }
    if (peerIp != nullptr && peerIp[0] != '\0') {
        for (int i = 0; i < INTERCONNECT_MAX_REPEATERS; i++) {
            const InterconnectPeer *peer = interconnectStore->peerAt(i);
            if (peer != nullptr && peer->used && peer->logTraffic && strcmp(peer->ip, peerIp) == 0) {
                return true;
            }
        }
    }
    return false;
}

void RouterInterconnect::formatTrafficPeerLabel(
    const uint8_t peerMac[6],
    const char *peerIp,
    char *out,
    size_t outSize
) const {
    if (out == nullptr || outSize == 0) {
        return;
    }
    out[0] = '\0';
    if (interconnectStore == nullptr) {
        snprintf(out, outSize, "unknown");
        return;
    }
    const InterconnectSettings &settings = interconnectStore->settings();
    if (settings.role == InterconnectRoleExtender) {
        if (!settings.hasMain) {
            snprintf(out, outSize, "Main");
            return;
        }
        if (settings.mainName[0] != '\0') {
            snprintf(out, outSize, "%s", settings.mainName);
        } else {
            char macText[18];
            formatMacText(settings.mainMac, macText);
            snprintf(out, outSize, "%s", macText);
        }
        return;
    }
    const InterconnectPeer *peer = nullptr;
    if (peerMac != nullptr) {
        for (int i = 0; i < INTERCONNECT_MAX_REPEATERS; i++) {
            const InterconnectPeer *candidate = interconnectStore->peerAt(i);
            if (candidate != nullptr && candidate->used
                && memcmp(candidate->mac, peerMac, 6) == 0) {
                peer = candidate;
                break;
            }
        }
    }
    if (peer == nullptr && peerIp != nullptr && peerIp[0] != '\0') {
        for (int i = 0; i < INTERCONNECT_MAX_REPEATERS; i++) {
            const InterconnectPeer *candidate = interconnectStore->peerAt(i);
            if (candidate != nullptr && candidate->used
                && strcmp(candidate->ip, peerIp) == 0) {
                peer = candidate;
                break;
            }
        }
    }
    if (peer != nullptr) {
        if (peer->name[0] != '\0') {
            snprintf(out, outSize, "%s", peer->name);
        } else {
            char macText[18];
            formatMacText(peer->mac, macText);
            snprintf(out, outSize, "%s", macText);
        }
        return;
    }
    if (peerIp != nullptr && peerIp[0] != '\0') {
        snprintf(out, outSize, "%s", peerIp);
    } else {
        snprintf(out, outSize, "unknown");
    }
}

void RouterInterconnect::logTrafficPacket(
    const char *direction,
    const uint8_t peerMac[6],
    const char *peerIp,
    const char *proto,
    const char *typeName,
    const uint8_t *payload,
    uint16_t payloadLen,
    uint16_t hexLimit,
    bool accepted,
    const char *reason,
    const char *extra
) {
    if (!trafficLogEnabled(peerMac, peerIp)) {
        return;
    }
    char peerLabel[INTERCONNECT_NAME_MAX + 1];
    formatTrafficPeerLabel(peerMac, peerIp, peerLabel, sizeof(peerLabel));
    char line[1024];
    size_t pos = 0;
    char head[256];
    snprintf(
        head,
        sizeof(head),
        "Interconnect traffic dir=%s peer=%s proto=%s type=%s len=%u payload=",
        direction != nullptr ? direction : "-",
        peerLabel,
        proto != nullptr ? proto : "-",
        typeName != nullptr ? typeName : "-",
        (unsigned)payloadLen
    );
    appendLogText(line, sizeof(line), &pos, head);
    if (payload != nullptr && payloadLen > 0) {
        size_t limit = payloadLen;
        if (hexLimit > 0 && limit > hexLimit) {
            limit = hexLimit;
        }
        if (limit > INTERCONNECT_AEAD_MAX_PAYLOAD) {
            limit = INTERCONNECT_AEAD_MAX_PAYLOAD;
        }
        char readable[512];
        const size_t readableLen = buildReadablePayload(payload, limit, readable, sizeof(readable));
        if (readableLen > 0) {
            appendQuotedPrintable(
                line,
                sizeof(line),
                &pos,
                (const uint8_t *)readable,
                readableLen,
                limit < payloadLen
            );
        } else {
            static const char *hex = "0123456789abcdef";
            for (size_t i = 0; i < limit && pos + 2 < sizeof(line) - 1; i++) {
                line[pos++] = hex[(payload[i] >> 4) & 0xF];
                line[pos++] = hex[payload[i] & 0xF];
            }
            if (limit < payloadLen && pos + 3 < sizeof(line) - 1) {
                line[pos++] = '.';
                line[pos++] = '.';
                line[pos++] = '.';
            }
        }
    } else {
        appendLogText(line, sizeof(line), &pos, "-");
    }
    if (peerIp != nullptr && peerIp[0] != '\0') {
        appendLogText(line, sizeof(line), &pos, " remote=");
        appendLogText(line, sizeof(line), &pos, peerIp);
    }
    appendLogText(line, sizeof(line), &pos, " result=");
    appendLogText(line, sizeof(line), &pos, accepted ? "ok" : "rejected");
    if (reason != nullptr && reason[0] != '\0') {
        appendLogText(line, sizeof(line), &pos, " reason=");
        appendLogText(line, sizeof(line), &pos, reason);
    }
    if (extra != nullptr && extra[0] != '\0') {
        appendLogText(line, sizeof(line), &pos, " ");
        appendLogText(line, sizeof(line), &pos, extra);
    }
    line[pos] = '\0';
    LOGGER.infoRingOnly(line);
}

void RouterInterconnect::logRejectedRemoteExchange(
    uint32_t routerId,
    InterconnectMsgType type,
    const uint8_t *payload,
    uint16_t payloadLen,
    const char *reason
) {
    if (interconnectStore == nullptr) {
        return;
    }
    const InterconnectPeer *peer = interconnectStore->findByRouterId(routerId);
    if (peer == nullptr || !peer->used) {
        return;
    }
    char typeBuf[32];
    formatMsgType((uint8_t)type, typeBuf, sizeof(typeBuf));
    logTrafficPacket(
        "TX",
        peer->mac,
        peer->ip,
        "exchange",
        typeBuf,
        payload,
        payloadLen,
        0,
        false,
        reason
    );
}

bool RouterInterconnect::localWifiMac(uint8_t macOut[6]) {
    if (macOut == nullptr) {
        return false;
    }
    WiFi.macAddress(macOut);
    for (int i = 0; i < 6; i++) {
        if (macOut[i] != 0) {
            return true;
        }
    }
    if (esp_wifi_get_mac(WIFI_IF_STA, macOut) == ESP_OK) {
        for (int i = 0; i < 6; i++) {
            if (macOut[i] != 0) {
                return true;
            }
        }
    }
    if (esp_wifi_get_mac(WIFI_IF_AP, macOut) == ESP_OK) {
        for (int i = 0; i < 6; i++) {
            if (macOut[i] != 0) {
                return true;
            }
        }
    }
    return false;
}

void RouterInterconnect::ensureWorkerStarted() {
    if (workerTask != nullptr) {
        return;
    }
    if (queueMutex == nullptr) {
        queueMutex = xSemaphoreCreateMutex();
        if (queueMutex == nullptr) {
            LOGGER.error("Interconnect queue mutex alloc failed");
            return;
        }
    }
    const BaseType_t created = xTaskCreate(
        workerEntry,
        "icQueue",
        8192,
        this,
        1,
        &workerTask
    );
    if (created != pdPASS) {
        workerTask = nullptr;
        LOGGER.error("Interconnect queue worker create failed");
        return;
    }
    LOGGER.info("Interconnect outbound worker started (async checkAlive/exchanges)");
}

void RouterInterconnect::workerEntry(void *argument) {
    RouterInterconnect *self = static_cast<RouterInterconnect *>(argument);
    if (self != nullptr) {
        self->workerLoop();
    }
    vTaskDelete(nullptr);
}

void RouterInterconnect::workerLoop() {
    for (;;) {
        pumpQueue();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

void RouterInterconnect::ensureInboundPayloadQueue() {
    if (inboundPayloadMutex == nullptr) {
        inboundPayloadMutex = xSemaphoreCreateMutex();
    }
    if (inboundPayloadQueue == nullptr) {
        inboundPayloadQueue = (PendingInboundPayload *)heap_caps_calloc(
            kInboundPayloadDepth,
            sizeof(PendingInboundPayload),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
        );
        if (inboundPayloadQueue == nullptr) {
            inboundPayloadQueue = (PendingInboundPayload *)heap_caps_calloc(
                kInboundPayloadDepth,
                sizeof(PendingInboundPayload),
                MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT
            );
        }
        if (inboundPayloadQueue == nullptr) {
            LOGGER.error("Interconnect inbound payload queue alloc failed");
        }
    }
}

void RouterInterconnect::ensureInboundWorkerStarted() {
    if (inboundTask != nullptr) {
        return;
    }
    if (serverMutex == nullptr) {
        serverMutex = xSemaphoreCreateMutex();
        if (serverMutex == nullptr) {
            LOGGER.error("Interconnect server mutex alloc failed");
            return;
        }
    }
    ensureInboundPayloadQueue();
    if (inboundPayloadQueue == nullptr || inboundPayloadMutex == nullptr) {
        return;
    }
    const BaseType_t created = xTaskCreate(
        inboundEntry,
        "icInbound",
        8192,
        this,
        2,
        &inboundTask
    );
    if (created != pdPASS) {
        inboundTask = nullptr;
        LOGGER.error("Interconnect inbound worker create failed");
        return;
    }
    LOGGER.info("Interconnect inbound worker started (off host tick)");
}

void RouterInterconnect::inboundEntry(void *argument) {
    RouterInterconnect *self = static_cast<RouterInterconnect *>(argument);
    if (self != nullptr) {
        self->inboundLoop();
    }
    vTaskDelete(nullptr);
}

void RouterInterconnect::inboundLoop() {
    for (;;) {
        acceptClients();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

bool RouterInterconnect::enqueueInboundPayload(
    uint8_t type,
    const uint8_t *payload,
    uint16_t len,
    const uint8_t peerMac[6],
    const char *remoteIp
) {
    if (inboundPayloadQueue == nullptr || inboundPayloadMutex == nullptr) {
        return false;
    }
    if (len > INTERCONNECT_AEAD_MAX_PAYLOAD || (len > 0 && payload == nullptr)) {
        return false;
    }
    if (xSemaphoreTake(inboundPayloadMutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return false;
    }
    bool queued = false;
    if (inboundPayloadCount < kInboundPayloadDepth) {
        const int tail = (inboundPayloadHead + inboundPayloadCount) % kInboundPayloadDepth;
        PendingInboundPayload &slot = inboundPayloadQueue[tail];
        slot.type = type;
        slot.len = len;
        memset(slot.peerMac, 0, sizeof(slot.peerMac));
        if (peerMac != nullptr) {
            memcpy(slot.peerMac, peerMac, 6);
        }
        memset(slot.remoteIp, 0, sizeof(slot.remoteIp));
        if (remoteIp != nullptr) {
            strncpy(slot.remoteIp, remoteIp, sizeof(slot.remoteIp) - 1);
        }
        if (len > 0) {
            memcpy(slot.payload, payload, len);
        }
        inboundPayloadCount++;
        queued = true;
    }
    xSemaphoreGive(inboundPayloadMutex);
    return queued;
}

void RouterInterconnect::drainInboundPayloads() {
    if (inboundPayloadQueue == nullptr || inboundPayloadMutex == nullptr) {
        return;
    }
    // Application callbacks run on hostServiceTask again (serialized with HTTP/tick/store
    // work), while the icInbound task only performs TCP/AEAD I/O.
    for (int drained = 0; drained < 64; drained++) {
        PendingInboundPayload item{};
        bool haveItem = false;
        if (xSemaphoreTake(inboundPayloadMutex, pdMS_TO_TICKS(20)) != pdTRUE) {
            return;
        }
        if (inboundPayloadCount > 0) {
            item = inboundPayloadQueue[inboundPayloadHead];
            inboundPayloadHead = (inboundPayloadHead + 1) % kInboundPayloadDepth;
            inboundPayloadCount--;
            haveItem = true;
        }
        xSemaphoreGive(inboundPayloadMutex);
        if (!haveItem) {
            return;
        }
        const char *reason = handleExchangePayload(
            item.type,
            item.payload,
            item.len,
            item.peerMac,
            item.remoteIp[0] != '\0' ? item.remoteIp : nullptr
        );
        char typeBuf[32];
        formatMsgType(item.type, typeBuf, sizeof(typeBuf));
        logTrafficPacket(
            "RX",
            item.peerMac,
            item.remoteIp,
            "exchange",
            typeBuf,
            item.payload,
            item.len,
            reason != nullptr ? 64 : 0,
            reason == nullptr,
            reason
        );
    }
}

void RouterInterconnect::begin() {
    if (interconnectStore == nullptr) {
        return;
    }
    if (jobQueue == nullptr) {
        jobQueue = (InterconnectJob *)heap_caps_calloc(
            INTERCONNECT_QUEUE_DEPTH,
            sizeof(InterconnectJob),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
        );
        if (jobQueue == nullptr) {
            LOGGER.error("Interconnect queue alloc failed");
            return;
        }
    }
    ensureWorkerStarted();
    ensureInboundWorkerStarted();
    const uint16_t port = interconnectStore->settings().port;
    if (serverMutex != nullptr) {
        xSemaphoreTake(serverMutex, portMAX_DELAY);
    }
    if (server != nullptr) {
        server->stop();
        delete server;
        server = nullptr;
    }
    server = new WiFiServer(port);
    server->begin();
    server->setNoDelay(true);
    if (serverMutex != nullptr) {
        xSemaphoreGive(serverMutex);
    }
    LOGGER.info("Interconnect listening on " + String(port));
    justBootedSent = false;
    mainBootPushDone = false;
    if (interconnectStore->settings().role == InterconnectRoleExtender
        && interconnectStore->settings().hasMain
        && interconnectStore->settings().mainLastAliveMs == 0) {
        // Grace window after boot until Main's first checkAlive arrives.
        interconnectStore->settingsMutable().mainLastAliveMs = millis();
        interconnectStore->settingsMutable().mainOnline = true;
        noteLiveUiChanged();
    }
}

void RouterInterconnect::loop() {
    if (interconnectStore == nullptr) {
        return;
    }
    drainInboundPayloads();
    interconnectStore->persistIfDue();
    if (pairingWaitActiveFlag && (int32_t)(millis() - pairingWaitDeadlineMs) >= 0) {
        cancelPairingWait();
        LOGGER.info("Interconnect pairing wait timed out");
    }
    maybeRefreshMainLiveness();
    // Outbound exchanges (including checkAlive) run on icQueue worker — not here.
    pumpSubnetScan();
    maybeSendJustBooted();
    maybePushSharedOnMainBoot();
    maybeSendCheckAlive();
}

PsramJsonBuffer RouterInterconnect::statusJson() const {
    PsramJsonBuffer json = interconnectStore != nullptr
        ? interconnectStore->statusJson(pairingWaitRemainingMs())
        : PsramJsonBuffer();
    if (!json.ok() || json.length() < 2) {
        return json;
    }
    // Replace trailing '}' with scan fields.
    char *bytes = json.detach(nullptr);
    if (bytes == nullptr) {
        return json;
    }
    size_t len = strlen(bytes);
    if (len > 0 && bytes[len - 1] == '}') {
        bytes[len - 1] = '\0';
    }
    PsramJsonBuffer out;
    out += bytes;
    free(bytes);
    out += ",\"scanActive\":";
    out += scanActiveFlag ? "true" : "false";
    out += ",\"scanProgressPercent\":";
    out += String(scanProgressPercent());
    out += ",\"scanHasCandidate\":";
    out += scanCandidatePending ? "true" : "false";
    if (scanCandidatePending) {
        char macText[18];
        snprintf(
            macText,
            sizeof(macText),
            "%02x:%02x:%02x:%02x:%02x:%02x",
            scanCandidate.mac[0],
            scanCandidate.mac[1],
            scanCandidate.mac[2],
            scanCandidate.mac[3],
            scanCandidate.mac[4],
            scanCandidate.mac[5]
        );
        out += ",\"scanCandidate\":{\"ip\":\"";
        out += scanCandidate.ip;
        out += "\",\"name\":\"";
        out += scanCandidate.name;
        out += "\",\"mac\":\"";
        out += macText;
        out += "\",\"hostVersion\":\"";
        out += scanCandidate.hostVersion;
        out += "\",\"port\":";
        out += String(scanPortValue);
        out += "}";
    } else {
        out += ",\"scanCandidate\":null";
    }
    out += ",\"queueUsed\":";
    out += String(jobCount);
    out += ",\"queueDepth\":";
    out += String(INTERCONNECT_QUEUE_DEPTH);
    out += ",\"rePairStatus\":\"";
    out += rePairStatusText[0] != '\0' ? rePairStatusText : "idle";
    out += "\"}";
    return out;
}

void RouterInterconnect::setRePairStatus(const char *status) {
    if (status == nullptr) {
        rePairStatusText[0] = '\0';
        return;
    }
    strncpy(rePairStatusText, status, sizeof(rePairStatusText) - 1);
    rePairStatusText[sizeof(rePairStatusText) - 1] = '\0';
    noteLiveUiChanged();
}

void RouterInterconnect::clearRePairState() {
    rePairPhase = RePairPhaseIdle;
    memset(rePairExpectedMac, 0, sizeof(rePairExpectedMac));
    rePairKeepRouterId = 0;
    rePairKeepChannel = 0;
    scanMatchMacOnly = false;
    scanAutoPairOnMatch = false;
    memset(scanExpectedMac, 0, sizeof(scanExpectedMac));
    scanReplaceRouterId = 0;
}

bool RouterInterconnect::enqueueJob(const InterconnectJob &job) {
    if (jobQueue == nullptr) {
        return false;
    }
    if (queueMutex != nullptr
        && xSemaphoreTake(queueMutex, pdMS_TO_TICKS(200)) != pdTRUE) {
        LOGGER.warning("Interconnect enqueue mutex timeout");
        return false;
    }
    bool queued = false;
    if (jobCount >= INTERCONNECT_QUEUE_DEPTH) {
        LOGGER.warning("Interconnect queue full; rejecting new job");
    } else {
        for (int i = 0; i < INTERCONNECT_QUEUE_DEPTH; i++) {
            if (!jobQueue[i].used) {
                jobQueue[i] = job;
                jobQueue[i].used = true;
                jobCount++;
                queued = true;
                break;
            }
        }
    }
    if (queueMutex != nullptr) {
        xSemaphoreGive(queueMutex);
    }
    return queued;
}

bool RouterInterconnect::mainAllowsOutboundType(InterconnectMsgType type) const {
    // Search commands are user-initiated one-way attempts; do not drop them just
    // because the cached peer-online flag is stale. No timer resend is added.
    return type == InterconnectMsgCheckAlive || type == InterconnectMsgVariable
        || type == InterconnectMsgSearchStart || type == InterconnectMsgSearchStop;
}

bool RouterInterconnect::peerAllowsOutboundType(
    const InterconnectPeer *peer,
    InterconnectMsgType type
) const {
    if (peer == nullptr) {
        return false;
    }
    if (peer->online) {
        return true;
    }
    // Offline Extender: keep checkAlive/variable so recovery and settings can resume.
    return mainAllowsOutboundType(type);
}

bool RouterInterconnect::enqueueExchange(
    InterconnectMsgType type,
    const uint8_t peerMac[6],
    const char *peerIp,
    uint16_t peerPort,
    const uint8_t *payload,
    uint16_t payloadLen
) {
    char typeBuf[32];
    formatMsgType((uint8_t)type, typeBuf, sizeof(typeBuf));
    if (peerMac == nullptr || peerIp == nullptr || peerIp[0] == '\0' || peerPort == 0) {
        logTrafficPacket(
            "TX",
            peerMac,
            peerIp,
            "exchange",
            typeBuf,
            payload,
            payloadLen,
            64,
            false,
            "bad_peer_args"
        );
        return false;
    }
    if (payloadLen > INTERCONNECT_AEAD_MAX_PAYLOAD) {
        logTrafficPacket(
            "TX",
            peerMac,
            peerIp,
            "exchange",
            typeBuf,
            payload,
            payloadLen,
            64,
            false,
            "oversize_payload"
        );
        return false;
    }
    if (payloadLen > 0 && payload == nullptr) {
        logTrafficPacket(
            "TX",
            peerMac,
            peerIp,
            "exchange",
            typeBuf,
            nullptr,
            payloadLen,
            0,
            false,
            "missing_payload"
        );
        return false;
    }
    if (interconnectStore != nullptr
        && interconnectStore->settings().role == InterconnectRoleMain) {
        const InterconnectPeer *peer = interconnectStore->findByMac(peerMac);
        if (peer != nullptr && !peerAllowsOutboundType(peer, type)) {
            LOGGER.warning("Interconnect ignore outbound to offline Extender");
            logTrafficPacket(
                "TX",
                peerMac,
                peerIp,
                "exchange",
                typeBuf,
                payload,
                payloadLen,
                0,
                false,
                "peer_offline"
            );
            return false;
        }
    }
    InterconnectJob job{};
    job.kind = InterconnectJobExchange;
    job.type = type;
    memcpy(job.peerMac, peerMac, 6);
    strncpy(job.peerIp, peerIp, sizeof(job.peerIp) - 1);
    job.peerPort = peerPort;
    job.payloadLen = payloadLen;
    if (payloadLen > 0) {
        memcpy(job.payload, payload, payloadLen);
    }
    if (!enqueueJob(job)) {
        logTrafficPacket(
            "TX",
            peerMac,
            peerIp,
            "exchange",
            typeBuf,
            payload,
            payloadLen,
            0,
            false,
            "queue_full"
        );
        return false;
    }
    return true;
}

bool RouterInterconnect::startPairingWait() {
    if (interconnectStore == nullptr) {
        return false;
    }
    pairingWaitActiveFlag = true;
    pairingWaitDeadlineMs = millis() + (INTERCONNECT_PAIR_WAIT_SEC * 1000UL);
    STATUS_RGB.setInterconnectPairingBlink(true);
    return true;
}

void RouterInterconnect::cancelPairingWait() {
    pairingWaitActiveFlag = false;
    pairingWaitDeadlineMs = 0;
    STATUS_RGB.setInterconnectPairingBlink(false);
}

uint32_t RouterInterconnect::pairingWaitRemainingMs() const {
    if (!pairingWaitActiveFlag) {
        return 0;
    }
    const int32_t left = (int32_t)(pairingWaitDeadlineMs - millis());
    return left > 0 ? (uint32_t)left : 0;
}

bool RouterInterconnect::startPairTo(const char *ip, uint16_t port) {
    if (ip == nullptr || ip[0] == '\0' || port == 0 || interconnectStore == nullptr) {
        return false;
    }
    InterconnectJob job{};
    job.kind = InterconnectJobPairConnect;
    strncpy(job.peerIp, ip, sizeof(job.peerIp) - 1);
    job.peerPort = port;
    if (scanReplaceRouterId != 0) {
        // Encode replace target in job.peerMac as all-zero; replace id kept in scanReplaceRouterId.
        memset(job.peerMac, 0, sizeof(job.peerMac));
    }
    return enqueueJob(job);
}

bool RouterInterconnect::startRePair(const uint8_t expectedMac[6]) {
    if (expectedMac == nullptr || interconnectStore == nullptr) {
        return false;
    }
    if (interconnectStore->settings().role != InterconnectRoleMain) {
        return false;
    }
    InterconnectPeer *peer = interconnectStore->findByMac(expectedMac);
    if (peer == nullptr || !peer->used) {
        return false;
    }
    if (scanActiveFlag || scanCandidatePending || rePairPhase != RePairPhaseIdle) {
        return false;
    }
    clearRePairState();
    memcpy(rePairExpectedMac, expectedMac, 6);
    rePairKeepRouterId = peer->routerId;
    rePairKeepChannel = peer->zigbeeChannel;
    rePairPhase = RePairPhaseTryIp;
    setRePairStatus("trying");
    if (peer->ip[0] == '\0' || peer->port == 0) {
        rePairPhase = RePairPhaseScanMac;
        setRePairStatus("scanning");
        return startSubnetScanForMac(expectedMac, interconnectStore->settings().port);
    }
    InterconnectJob job{};
    job.kind = InterconnectJobPairConnect;
    strncpy(job.peerIp, peer->ip, sizeof(job.peerIp) - 1);
    job.peerPort = peer->port;
    memcpy(job.peerMac, expectedMac, 6);
    if (!enqueueJob(job)) {
        clearRePairState();
        setRePairStatus("failed");
        return false;
    }
    LOGGER.info("Interconnect re-pair trying stored IP " + String(peer->ip));
    return true;
}

bool RouterInterconnect::startPairReplace(const char *ip, uint16_t port, uint32_t keepRouterId) {
    if (interconnectStore == nullptr || keepRouterId == 0 || port == 0) {
        return false;
    }
    if (interconnectStore->settings().role != InterconnectRoleMain) {
        return false;
    }
    InterconnectPeer *peer = interconnectStore->findByRouterId(keepRouterId);
    if (peer == nullptr || !peer->used) {
        return false;
    }
    if (scanActiveFlag || scanCandidatePending || rePairPhase != RePairPhaseIdle) {
        return false;
    }
    clearRePairState();
    scanReplaceRouterId = keepRouterId;
    rePairKeepRouterId = keepRouterId;
    rePairKeepChannel = peer->zigbeeChannel;
    setRePairStatus("pairing");
    if (ip == nullptr || ip[0] == '\0') {
        return startSubnetScan(port);
    }
    return startPairTo(ip, port);
}

bool RouterInterconnect::startSubnetScan(uint16_t port) {
    if (interconnectStore == nullptr || port == 0) {
        return false;
    }
    if (interconnectStore->settings().role != InterconnectRoleMain) {
        return false;
    }
    if (scanActiveFlag || scanCandidatePending) {
        return false;
    }
    IPAddress local = WiFi.localIP();
    if (local == IPAddress((uint32_t)0)) {
        return false;
    }
    scanBase[0] = local[0];
    scanBase[1] = local[1];
    scanBase[2] = local[2];
    scanSelfHost = local[3];
    scanHost = 1;
    scanTried = 0;
    scanPortValue = port;
    scanCandidatePending = false;
    scanProbeInFlight = false;
    scanMatchMacOnly = false;
    scanAutoPairOnMatch = false;
    memset(scanExpectedMac, 0, sizeof(scanExpectedMac));
    memset(&scanCandidate, 0, sizeof(scanCandidate));
    scanActiveFlag = true;
    LOGGER.info("Interconnect subnet scan started on port " + String(port));
    return true;
}

bool RouterInterconnect::startSubnetScanForMac(const uint8_t expectedMac[6], uint16_t port) {
    if (expectedMac == nullptr || port == 0) {
        return false;
    }
    if (!startSubnetScan(port)) {
        return false;
    }
    memcpy(scanExpectedMac, expectedMac, 6);
    scanMatchMacOnly = true;
    scanAutoPairOnMatch = true;
    rePairPhase = RePairPhaseScanMac;
    setRePairStatus("scanning");
    LOGGER.info("Interconnect MAC-targeted re-pair scan started");
    return true;
}

void RouterInterconnect::cancelSubnetScan() {
    scanActiveFlag = false;
    scanCandidatePending = false;
    scanProbeInFlight = false;
    memset(&scanCandidate, 0, sizeof(scanCandidate));
    scanTried = 0;
    scanMatchMacOnly = false;
    scanAutoPairOnMatch = false;
    memset(scanExpectedMac, 0, sizeof(scanExpectedMac));
    if (rePairPhase != RePairPhaseIdle && strcmp(rePairStatusText, "ok") != 0) {
        setRePairStatus("failed");
        clearRePairState();
    }
    scanReplaceRouterId = 0;
}

uint8_t RouterInterconnect::scanProgressPercent() const {
    if (!scanActiveFlag && !scanCandidatePending) {
        return scanTried >= 254 ? 100 : 0;
    }
    const uint8_t tried = scanTried > 254 ? 254 : scanTried;
    return (uint8_t)((tried * 100u) / 254u);
}

bool RouterInterconnect::acceptScanCandidate() {
    if (!scanCandidatePending || scanCandidate.ip[0] == '\0') {
        return false;
    }
    const bool queued = startPairTo(scanCandidate.ip, scanPortValue);
    scanCandidatePending = false;
    memset(&scanCandidate, 0, sizeof(scanCandidate));
    if (queued) {
        // Continue scanning remaining hosts after this pair queues (normal Pair only).
        if (scanReplaceRouterId == 0 && rePairPhase == RePairPhaseIdle) {
            scanActiveFlag = true;
        }
    }
    return queued;
}

void RouterInterconnect::rejectScanCandidate() {
    scanCandidatePending = false;
    memset(&scanCandidate, 0, sizeof(scanCandidate));
    scanActiveFlag = true;
}

bool RouterInterconnect::writeLocalIdentityReply(
    WiFiClient &client,
    uint8_t *payloadOut,
    uint16_t *payloadLenOut
) {
    if (payloadLenOut != nullptr) {
        *payloadLenOut = 0;
    }
    if (interconnectStore == nullptr) {
        return false;
    }
    uint8_t localMac[6];
    if (!localWifiMac(localMac)) {
        return false;
    }
    const char *localName = interconnectStore->settings().routerName;
    const uint8_t nameLen = (uint8_t)strnlen(localName, INTERCONNECT_NAME_MAX);
    const char *version = FIRMWARE_VERSION_HOST;
    const uint8_t versionLen = (uint8_t)strnlen(version, INTERCONNECT_FW_VERSION_MAX);
    uint8_t identityPayload[64];
    const size_t identityLen =
        buildIdentityPayload(localName, localMac, version, identityPayload, sizeof(identityPayload));
    if (payloadOut != nullptr && payloadLenOut != nullptr) {
        memcpy(payloadOut, identityPayload, identityLen);
        *payloadLenOut = (uint16_t)identityLen;
    }
    return writeAll(client, &nameLen, 1)
        && writeAll(client, (const uint8_t *)localName, nameLen)
        && writeAll(client, localMac, 6)
        && writeAll(client, &versionLen, 1)
        && writeAll(client, (const uint8_t *)version, versionLen);
}

bool RouterInterconnect::readPeerIdentityReply(
    WiFiClient &client,
    char *nameOut,
    size_t nameMax,
    uint8_t macOut[6],
    char *versionOut,
    size_t versionMax
) {
    if (nameOut == nullptr || macOut == nullptr || nameMax == 0) {
        return false;
    }
    uint8_t peerNameLen = 0;
    if (!readExact(client, &peerNameLen, 1, kIoTimeoutMs) || peerNameLen == 0
        || peerNameLen > INTERCONNECT_NAME_MAX || peerNameLen >= nameMax) {
        return false;
    }
    memset(nameOut, 0, nameMax);
    if (!readExact(client, (uint8_t *)nameOut, peerNameLen, kIoTimeoutMs)) {
        return false;
    }
    if (!readExact(client, macOut, 6, kIoTimeoutMs)) {
        return false;
    }
    uint8_t versionLen = 0;
    if (!readExact(client, &versionLen, 1, kIoTimeoutMs)
        || versionLen > INTERCONNECT_FW_VERSION_MAX) {
        return false;
    }
    if (versionOut != nullptr && versionMax > 0) {
        memset(versionOut, 0, versionMax);
        if (versionLen >= versionMax) {
            return false;
        }
        if (versionLen > 0 && !readExact(client, (uint8_t *)versionOut, versionLen, kIoTimeoutMs)) {
            return false;
        }
    } else if (versionLen > 0) {
        uint8_t skip[INTERCONNECT_FW_VERSION_MAX];
        if (!readExact(client, skip, versionLen, kIoTimeoutMs)) {
            return false;
        }
    }
    return true;
}

bool RouterInterconnect::discoverIdentityAsInitiator(
    const char *ip,
    uint16_t port,
    const uint8_t *expectedMacOrNull,
    char *nameOut,
    size_t nameMax,
    uint8_t macOut[6],
    char *versionOut,
    size_t versionMax
) {
    if (ip == nullptr || nameOut == nullptr || macOut == nullptr || nameMax == 0 || port == 0) {
        return false;
    }
    auto logProbe = [&](bool accepted, const char *reason, const uint8_t *payload, uint16_t len) {
        const uint8_t *gateMac = expectedMacOrNull != nullptr
            ? expectedMacOrNull
            : (accepted ? macOut : nullptr);
        logTrafficPacket(
            "TX",
            gateMac,
            ip,
            "ask",
            "identity",
            payload,
            len,
            0,
            accepted,
            reason
        );
    };
    WiFiClient client;
    if (!client.connect(ip, port, 250)) {
        logProbe(false, "connect_failed", nullptr, 0);
        return false;
    }
    client.setTimeout(kIoTimeoutMs);
    if (!handshakeAsInitiator(client)) {
        client.stop();
        logProbe(false, "handshake_failed", nullptr, 0);
        return false;
    }
    if (!writeAll(client, (const uint8_t *)"ask", 3)) {
        client.stop();
        logProbe(false, "write_failed", nullptr, 0);
        return false;
    }
    const bool ok = readPeerIdentityReply(
        client,
        nameOut,
        nameMax,
        macOut,
        versionOut,
        versionMax
    );
    uint8_t identityPayload[64];
    size_t identityLen = 0;
    if (ok) {
        identityLen = buildIdentityPayload(
            nameOut,
            macOut,
            versionOut != nullptr ? versionOut : "",
            identityPayload,
            sizeof(identityPayload)
        );
    }
    client.stop();
    logProbe(
        ok,
        ok ? nullptr : "identity_read_failed",
        ok ? identityPayload : nullptr,
        (uint16_t)identityLen
    );
    return ok;
}

bool RouterInterconnect::enqueueScanProbe(const char *ip, uint16_t port) {
    if (ip == nullptr || ip[0] == '\0' || port == 0) {
        return false;
    }
    InterconnectJob job{};
    job.kind = InterconnectJobScanProbe;
    strncpy(job.peerIp, ip, sizeof(job.peerIp) - 1);
    job.peerPort = port;
    return enqueueJob(job);
}

void RouterInterconnect::runScanProbeJob(const InterconnectJob &job) {
    scanProbeInFlight = false;
    if (!scanActiveFlag || scanCandidatePending || interconnectStore == nullptr) {
        return;
    }
    char name[INTERCONNECT_NAME_MAX + 1];
    char version[INTERCONNECT_FW_VERSION_MAX + 1];
    uint8_t mac[6];
    if (!discoverIdentityAsInitiator(
            job.peerIp,
            job.peerPort,
            scanMatchMacOnly ? scanExpectedMac : nullptr,
            name,
            sizeof(name),
            mac,
            version,
            sizeof(version)
        )) {
        return;
    }
    if (!scanActiveFlag || scanCandidatePending) {
        return;
    }
    if (scanMatchMacOnly) {
        if (memcmp(mac, scanExpectedMac, 6) != 0) {
            return;
        }
        LOGGER.info(String("Interconnect re-pair scan matched MAC @") + job.peerIp);
        scanActiveFlag = false;
        InterconnectJob pairJob{};
        pairJob.kind = InterconnectJobPairConnect;
        strncpy(pairJob.peerIp, job.peerIp, sizeof(pairJob.peerIp) - 1);
        pairJob.peerPort = job.peerPort;
        memcpy(pairJob.peerMac, scanExpectedMac, 6);
        if (!enqueueJob(pairJob)) {
            setRePairStatus("failed");
            clearRePairState();
            LOGGER.warning("Interconnect re-pair queue full after MAC match");
        } else {
            setRePairStatus("pairing");
        }
        return;
    }
    strncpy(scanCandidate.ip, job.peerIp, sizeof(scanCandidate.ip) - 1);
    strncpy(scanCandidate.name, name, INTERCONNECT_NAME_MAX);
    strncpy(scanCandidate.hostVersion, version, INTERCONNECT_FW_VERSION_MAX);
    scanCandidate.hostVersion[INTERCONNECT_FW_VERSION_MAX] = '\0';
    memcpy(scanCandidate.mac, mac, 6);
    scanCandidatePending = true;
    scanActiveFlag = false;
    LOGGER.info(String("Interconnect scan found ") + name + " @" + job.peerIp);
}

void RouterInterconnect::pumpSubnetScan() {
    if (!scanActiveFlag || scanCandidatePending || scanProbeInFlight || interconnectStore == nullptr) {
        return;
    }
    while (scanHost <= 254) {
        const uint8_t host = scanHost++;
        scanTried++;
        if (host == 0 || host == scanSelfHost) {
            continue;
        }
        char ipText[16];
        snprintf(
            ipText,
            sizeof(ipText),
            "%u.%u.%u.%u",
            (unsigned)scanBase[0],
            (unsigned)scanBase[1],
            (unsigned)scanBase[2],
            (unsigned)host
        );
        // MAC-targeted re-pair must probe stored peer IP too (device may have moved).
        if (!scanMatchMacOnly && interconnectStore->findByIp(ipText) != nullptr) {
            continue;
        }
        if (!enqueueScanProbe(ipText, scanPortValue)) {
            // Queue full: retry same host next tick.
            scanHost--;
            if (scanTried > 0) {
                scanTried--;
            }
            return;
        }
        scanProbeInFlight = true;
        return;
    }
    scanActiveFlag = false;
    LOGGER.info("Interconnect subnet scan finished");
    if (scanMatchMacOnly || rePairPhase == RePairPhaseScanMac) {
        setRePairStatus("failed");
        clearRePairState();
        LOGGER.warning("Interconnect re-pair failed: MAC not found on subnet");
    }
}

bool RouterInterconnect::aeadSeal(
    const uint8_t secret[INTERCONNECT_SECRET_LEN],
    const uint8_t peerMac[6],
    uint8_t type,
    const uint8_t *payload,
    uint16_t payloadLen,
    uint8_t *outFrame,
    size_t outMax,
    size_t *outLen
) const {
    if (secret == nullptr || peerMac == nullptr || outFrame == nullptr || outLen == nullptr) {
        return false;
    }
    if (payloadLen > INTERCONNECT_AEAD_MAX_PAYLOAD) {
        return false;
    }
    if (payloadLen > 0 && payload == nullptr) {
        return false;
    }
    const size_t need = kHeaderLen + payloadLen + kTagLen;
    if (outMax < need) {
        return false;
    }
    uint8_t nonce[kNonceLen];
    uint64_t counter = nonceCounter++;
    memset(nonce, 0, sizeof(nonce));
    memcpy(nonce, &counter, sizeof(counter));
    esp_fill_random(nonce + 8, 4);

    outFrame[0] = INTERCONNECT_PROTOCOL_VERSION;
    outFrame[1] = type;
    u16Be(outFrame + 2, payloadLen);
    memcpy(outFrame + 4, nonce, kNonceLen);

    uint8_t aad[6 + 4];
    memcpy(aad, peerMac, 6);
    memcpy(aad + 6, outFrame, 4);

    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    int rc = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, secret, INTERCONNECT_SECRET_LEN * 8);
    if (rc != 0) {
        mbedtls_gcm_free(&gcm);
        return false;
    }
    uint8_t *cipher = outFrame + kHeaderLen;
    uint8_t *tag = cipher + payloadLen;
    rc = mbedtls_gcm_crypt_and_tag(
        &gcm,
        MBEDTLS_GCM_ENCRYPT,
        payloadLen,
        nonce,
        kNonceLen,
        aad,
        sizeof(aad),
        payload == nullptr ? (const uint8_t *)"" : payload,
        cipher,
        kTagLen,
        tag
    );
    mbedtls_gcm_free(&gcm);
    if (rc != 0) {
        return false;
    }
    *outLen = need;
    return true;
}

bool RouterInterconnect::aeadOpen(
    const uint8_t secret[INTERCONNECT_SECRET_LEN],
    const uint8_t peerMac[6],
    const uint8_t *frame,
    size_t frameLen,
    uint8_t *typeOut,
    uint8_t *payloadOut,
    uint16_t payloadMax,
    uint16_t *payloadLenOut
) const {
    if (secret == nullptr || peerMac == nullptr || frame == nullptr || typeOut == nullptr
        || payloadLenOut == nullptr) {
        return false;
    }
    if (frameLen < kHeaderLen + kTagLen) {
        return false;
    }
    if (frame[0] != INTERCONNECT_PROTOCOL_VERSION) {
        return false;
    }
    const uint16_t payloadLen = u16FromBe(frame + 2);
    if (payloadLen > INTERCONNECT_AEAD_MAX_PAYLOAD || payloadLen > payloadMax) {
        return false;
    }
    if (frameLen < kHeaderLen + payloadLen + kTagLen) {
        return false;
    }
    const uint8_t *nonce = frame + 4;
    const uint8_t *cipher = frame + kHeaderLen;
    const uint8_t *tag = cipher + payloadLen;
    uint8_t aad[6 + 4];
    memcpy(aad, peerMac, 6);
    memcpy(aad + 6, frame, 4);

    mbedtls_gcm_context gcm;
    mbedtls_gcm_init(&gcm);
    int rc = mbedtls_gcm_setkey(&gcm, MBEDTLS_CIPHER_ID_AES, secret, INTERCONNECT_SECRET_LEN * 8);
    if (rc != 0) {
        mbedtls_gcm_free(&gcm);
        return false;
    }
    uint8_t plain[INTERCONNECT_AEAD_MAX_PAYLOAD];
    rc = mbedtls_gcm_auth_decrypt(
        &gcm,
        payloadLen,
        nonce,
        kNonceLen,
        aad,
        sizeof(aad),
        tag,
        kTagLen,
        cipher,
        plain
    );
    mbedtls_gcm_free(&gcm);
    if (rc != 0) {
        return false;
    }
    *typeOut = frame[1];
    *payloadLenOut = payloadLen;
    if (payloadLen > 0 && payloadOut != nullptr) {
        memcpy(payloadOut, plain, payloadLen);
    }
    return true;
}

bool RouterInterconnect::readExact(WiFiClient &client, uint8_t *buf, size_t len, uint32_t timeoutMs) {
    size_t got = 0;
    const uint32_t startMs = millis();
    while (got < len) {
        if (!client.connected()) {
            return false;
        }
        const int available = client.available();
        if (available > 0) {
            const int n = client.read(buf + got, len - got);
            if (n <= 0) {
                return false;
            }
            got += (size_t)n;
            continue;
        }
        if ((uint32_t)(millis() - startMs) > timeoutMs) {
            return false;
        }
        delay(1);
    }
    return true;
}

bool RouterInterconnect::writeAll(WiFiClient &client, const uint8_t *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const size_t n = client.write(buf + sent, len - sent);
        if (n == 0) {
            return false;
        }
        sent += n;
    }
    return true;
}

bool RouterInterconnect::handshakeAsInitiator(WiFiClient &client) {
    const char *hello = "ImHere";
    const char *expect = "copy";
    if (!writeAll(client, (const uint8_t *)hello, 6)) {
        return false;
    }
    uint8_t reply[4];
    if (!readExact(client, reply, 4, kIoTimeoutMs)) {
        return false;
    }
    return memcmp(reply, expect, 4) == 0;
}

bool RouterInterconnect::handshakeAsListener(WiFiClient &client, uint8_t *helloOut) {
    uint8_t hello[6] = {0};
    const bool gotHello = readExact(client, hello, 6, kListenerIoTimeoutMs);
    if (helloOut != nullptr) {
        memcpy(helloOut, hello, 6);
    }
    if (!gotHello) {
        return false;
    }
    if (memcmp(hello, "ImHere", 6) != 0) {
        return false;
    }
    return writeAll(client, (const uint8_t *)"copy", 4);
}

bool RouterInterconnect::runUniversalExchangeAsClient(
    const char *ip,
    uint16_t port,
    const uint8_t secret[INTERCONNECT_SECRET_LEN],
    const uint8_t peerMac[6],
    InterconnectMsgType type,
    const uint8_t *payload,
    uint16_t payloadLen
) {
    char typeBuf[32];
    formatMsgType((uint8_t)type, typeBuf, sizeof(typeBuf));
    auto logCycle = [&](bool accepted, const char *reason) {
        logTrafficPacket(
            "TX",
            peerMac,
            ip,
            "exchange",
            typeBuf,
            payload,
            payloadLen,
            accepted ? 0 : 64,
            accepted,
            reason
        );
    };
    WiFiClient client;
    if (!client.connect(ip, port, kIoTimeoutMs)) {
        logCycle(false, "connect_failed");
        return false;
    }
    client.setTimeout(kIoTimeoutMs);
    if (!handshakeAsInitiator(client)) {
        client.stop();
        logCycle(false, "handshake_failed");
        return false;
    }
    uint8_t frame[kHeaderLen + INTERCONNECT_AEAD_MAX_PAYLOAD + kTagLen];
    size_t frameLen = 0;
    if (!aeadSeal(secret, peerMac, (uint8_t)type, payload, payloadLen, frame, sizeof(frame), &frameLen)) {
        client.stop();
        logCycle(false, "seal_failed");
        return false;
    }
    if (!writeAll(client, frame, frameLen)) {
        client.stop();
        logCycle(false, "write_failed");
        return false;
    }
    uint8_t ok[2];
    const bool gotOk = readExact(client, ok, 2, kIoTimeoutMs) && ok[0] == 'O' && ok[1] == 'K';
    client.stop();
    logCycle(gotOk, gotOk ? nullptr : "ok_timeout");
    return gotOk;
}

void RouterInterconnect::pushVariablesToPeer(
    const uint8_t peerMac[6],
    const char *peerIp,
    uint16_t peerPort
) {
    if (peerMac == nullptr || peerIp == nullptr || peerPort == 0 || interconnectStore == nullptr) {
        return;
    }
    InterconnectPeer *peer = interconnectStore->findByMac(peerMac);
    const uint8_t channel =
        peer != nullptr && peer->zigbeeChannel >= 11 && peer->zigbeeChannel <= 26
            ? peer->zigbeeChannel
            : (localZigbeeChannelProvider != nullptr ? localZigbeeChannelProvider() : (uint8_t)11);
    char channelText[48];
    snprintf(channelText, sizeof(channelText), "zigbeeChannel=%u", (unsigned)channel);
    enqueueExchange(
        InterconnectMsgVariable,
        peerMac,
        peerIp,
        peerPort,
        (const uint8_t *)channelText,
        (uint16_t)strlen(channelText)
    );
    char aliveText[48];
    snprintf(
        aliveText,
        sizeof(aliveText),
        "checkAliveSec=%u",
        (unsigned)interconnectStore->settings().checkAliveSec
    );
    enqueueExchange(
        InterconnectMsgVariable,
        peerMac,
        peerIp,
        peerPort,
        (const uint8_t *)aliveText,
        (uint16_t)strlen(aliveText)
    );
    char logTrafficText[32];
    snprintf(
        logTrafficText,
        sizeof(logTrafficText),
        "logTraffic=%u",
        peer != nullptr && peer->logTraffic ? 1u : 0u
    );
    enqueueExchange(
        InterconnectMsgVariable,
        peerMac,
        peerIp,
        peerPort,
        (const uint8_t *)logTrafficText,
        (uint16_t)strlen(logTrafficText)
    );
    const uint8_t permitJoinSec = localPermitJoinSecProvider != nullptr
        ? localPermitJoinSecProvider()
        : (uint8_t)DEFAULT_PERMIT_JOIN_SEC;
    char permitText[48];
    snprintf(
        permitText,
        sizeof(permitText),
        "permitJoinOnBootSec=%u",
        (unsigned)permitJoinSec
    );
    enqueueExchange(
        InterconnectMsgVariable,
        peerMac,
        peerIp,
        peerPort,
        (const uint8_t *)permitText,
        (uint16_t)strlen(permitText)
    );
    const int16_t timeZoneUtcOffsetMin = localTimeZoneUtcOffsetMinProvider != nullptr
        ? localTimeZoneUtcOffsetMinProvider()
        : (int16_t)DEFAULT_TIME_ZONE_UTC_OFFSET_MIN;
    char timeZoneText[48];
    snprintf(
        timeZoneText,
        sizeof(timeZoneText),
        "timeZoneUtcOffsetMin=%d",
        (int)timeZoneUtcOffsetMin
    );
    enqueueExchange(
        InterconnectMsgVariable,
        peerMac,
        peerIp,
        peerPort,
        (const uint8_t *)timeZoneText,
        (uint16_t)strlen(timeZoneText)
    );
}

void RouterInterconnect::pushSharedVariablesToAllPeers() {
    if (interconnectStore == nullptr
        || interconnectStore->settings().role != InterconnectRoleMain) {
        return;
    }
    for (int peerIndex = 0; peerIndex < INTERCONNECT_MAX_REPEATERS; peerIndex++) {
        InterconnectPeer *peer = interconnectStore->peerAt(peerIndex);
        if (peer == nullptr || !peer->used || !peer->hasSecret) {
            continue;
        }
        if (peer->ip[0] == '\0' || peer->port == 0) {
            continue;
        }
        pushVariablesToPeer(peer->mac, peer->ip, peer->port);
    }
}

bool RouterInterconnect::pushSharedVariablesToPeer(const uint8_t peerMac[6]) {
    if (peerMac == nullptr || interconnectStore == nullptr
        || interconnectStore->settings().role != InterconnectRoleMain) {
        return false;
    }
    InterconnectPeer *peer = interconnectStore->findByMac(peerMac);
    if (peer == nullptr || !peer->used || !peer->hasSecret) {
        return false;
    }
    if (peer->ip[0] == '\0' || peer->port == 0) {
        return false;
    }
    pushVariablesToPeer(peer->mac, peer->ip, peer->port);
    return true;
}

void RouterInterconnect::broadcastSearch(uint8_t seconds, bool start) {
    if (interconnectStore == nullptr
        || interconnectStore->settings().role != InterconnectRoleMain) {
        return;
    }
    uint8_t payload[1] = {seconds};
    for (int peerIndex = 0; peerIndex < INTERCONNECT_MAX_REPEATERS; peerIndex++) {
        InterconnectPeer *peer = interconnectStore->peerAt(peerIndex);
        if (peer == nullptr || !peer->used) {
            continue;
        }
        enqueueExchange(
            start ? InterconnectMsgSearchStart : InterconnectMsgSearchStop,
            peer->mac,
            peer->ip,
            peer->port,
            start ? payload : nullptr,
            start ? (uint16_t)1 : (uint16_t)0
        );
    }
}

bool RouterInterconnect::stopSearchOnRouter(uint32_t routerId) {
    if (routerId == 0 || interconnectStore == nullptr
        || interconnectStore->settings().role != InterconnectRoleMain) {
        return false;
    }
    InterconnectPeer *peer = interconnectStore->findByRouterId(routerId);
    if (peer == nullptr || !peer->used) {
        return false;
    }
    return enqueueExchange(
        InterconnectMsgSearchStop,
        peer->mac,
        peer->ip,
        peer->port,
        nullptr,
        0
    );
}

void RouterInterconnect::onJustBootedFromPeer(
    const uint8_t peerMac[6],
    const uint8_t *payload,
    uint16_t len
) {
    if (peerMac == nullptr || interconnectStore == nullptr) {
        return;
    }
    if (interconnectStore->settings().role != InterconnectRoleMain) {
        return;
    }
    InterconnectPeer *peer = interconnectStore->findByMac(peerMac);
    if (peer == nullptr) {
        return;
    }
    peer->online = true;
    peer->lastAliveMs = millis();
    if (payload != nullptr && len > 0) {
        const size_t copyLen =
            len > INTERCONNECT_FW_VERSION_MAX ? INTERCONNECT_FW_VERSION_MAX : (size_t)len;
        memcpy(peer->hostVersion, payload, copyLen);
        peer->hostVersion[copyLen] = '\0';
        interconnectStore->requestPersist();
    }
    noteLiveUiChanged();
    pushVariablesToPeer(peer->mac, peer->ip, peer->port);
    // Request VERSION via ask after Extender reboot (table column).
    if (peer->ip[0] != '\0' && peer->port != 0) {
        enqueueVersionProbe(peer->ip, peer->port, peer->mac);
    }
}

bool RouterInterconnect::enqueueVersionProbe(
    const char *ip,
    uint16_t port,
    const uint8_t expectedMac[6]
) {
    if (ip == nullptr || ip[0] == '\0' || port == 0) {
        return false;
    }
    InterconnectJob job{};
    job.kind = InterconnectJobVersionProbe;
    strncpy(job.peerIp, ip, sizeof(job.peerIp) - 1);
    job.peerPort = port;
    if (expectedMac != nullptr) {
        memcpy(job.peerMac, expectedMac, 6);
    }
    return enqueueJob(job);
}

void RouterInterconnect::requestVersionsFromAllPeers() {
    if (interconnectStore == nullptr
        || interconnectStore->settings().role != InterconnectRoleMain) {
        return;
    }
    int queued = 0;
    for (int peerIndex = 0; peerIndex < INTERCONNECT_MAX_REPEATERS; peerIndex++) {
        InterconnectPeer *peer = interconnectStore->peerAt(peerIndex);
        if (peer == nullptr || !peer->used || peer->ip[0] == '\0' || peer->port == 0) {
            continue;
        }
        if (enqueueVersionProbe(peer->ip, peer->port, peer->mac)) {
            queued++;
        }
    }
    if (queued > 0) {
        LOGGER.info(
            "Interconnect Main: requesting VERSION from " + String(queued) + " Extender(s)"
        );
    }
}

void RouterInterconnect::runVersionProbeJob(const InterconnectJob &job) {
    if (interconnectStore == nullptr
        || interconnectStore->settings().role != InterconnectRoleMain) {
        return;
    }
    char name[INTERCONNECT_NAME_MAX + 1];
    char version[INTERCONNECT_FW_VERSION_MAX + 1];
    uint8_t mac[6];
    bool jobMacNonZero = false;
    for (int i = 0; i < 6; i++) {
        if (job.peerMac[i] != 0) {
            jobMacNonZero = true;
            break;
        }
    }
    if (!discoverIdentityAsInitiator(
            job.peerIp,
            job.peerPort,
            jobMacNonZero ? job.peerMac : nullptr,
            name,
            sizeof(name),
            mac,
            version,
            sizeof(version)
        )) {
        LOGGER.warning(
            String("Interconnect VERSION probe failed @") + job.peerIp + ":" + String(job.peerPort)
        );
        return;
    }
    InterconnectPeer *peer = interconnectStore->findByMac(mac);
    if (peer == nullptr) {
        // Prefer MAC from ask reply; fall back to job's expected MAC.
        bool macZero = true;
        for (int i = 0; i < 6; i++) {
            if (job.peerMac[i] != 0) {
                macZero = false;
                break;
            }
        }
        if (!macZero) {
            peer = interconnectStore->findByMac(job.peerMac);
        }
    }
    if (peer == nullptr) {
        LOGGER.warning(
            String("Interconnect VERSION probe: no paired peer for ") + name + " @" + job.peerIp
        );
        return;
    }
    strncpy(peer->hostVersion, version, INTERCONNECT_FW_VERSION_MAX);
    peer->hostVersion[INTERCONNECT_FW_VERSION_MAX] = '\0';
    peer->online = true;
    peer->lastAliveMs = millis();
    interconnectStore->requestPersist();
    noteLiveUiChanged();
    LOGGER.info(
        String("Interconnect VERSION ") + peer->name + "=" + peer->hostVersion
    );
}

void RouterInterconnect::maybePushSharedOnMainBoot() {
    if (mainBootPushDone || interconnectStore == nullptr) {
        return;
    }
    if (interconnectStore->settings().role != InterconnectRoleMain) {
        mainBootPushDone = true;
        return;
    }
    if (WiFi.localIP() == IPAddress((uint32_t)0)) {
        return;
    }
    if (interconnectStore->peerCount() > 0) {
        pushSharedVariablesToAllPeers();
        requestVersionsFromAllPeers();
        LOGGER.info("Interconnect Main boot: pushed shared settings to paired Extenders");
    }
    mainBootPushDone = true;
}

const char *RouterInterconnect::handleExchangePayload(
    uint8_t type,
    const uint8_t *payload,
    uint16_t len,
    const uint8_t peerMac[6],
    const char *peerIp
) {
    (void)peerIp;
    if (type == InterconnectMsgCheckAlive) {
        return nullptr;
    }
    if (type == InterconnectMsgJustBooted) {
        onJustBootedFromPeer(peerMac, payload, len);
        return nullptr;
    }
    if (type == InterconnectMsgVariable) {
        if (variableApplyHandler == nullptr || payload == nullptr || len == 0) {
            return "malformed_variable";
        }
        char text[INTERCONNECT_AEAD_MAX_PAYLOAD + 1];
        memcpy(text, payload, len);
        text[len] = '\0';
        char *eq = strchr(text, '=');
        if (eq == nullptr) {
            return "malformed_variable";
        }
        *eq = '\0';
        variableApplyHandler(text, eq + 1);
        return nullptr;
    }
    if (type == InterconnectMsgZigbeePacket) {
        if (zigbeeInjectHandler == nullptr || payload == nullptr || len < 1) {
            return "malformed_zigbee_packet";
        }
        SpiFrame frame{};
        frame.cmd = payload[0];
        frame.length = (uint16_t)(len - 1);
        if (frame.length > SPI_MAX_PAYLOAD) {
            return "oversize_zigbee_packet";
        }
        if (frame.length > 0) {
            memcpy(frame.payload, payload + 1, frame.length);
        }
        uint32_t routerId = 0;
        InterconnectPeer *peer = interconnectStore->findByMac(peerMac);
        if (peer != nullptr) {
            routerId = peer->routerId;
            peer->lastAliveMs = millis();
            peer->online = true;
            noteLiveUiChanged();
        }
        zigbeeInjectHandler(frame, routerId);
        return nullptr;
    }
    if (type == InterconnectMsgSearchStart) {
        uint8_t seconds = DEFAULT_PERMIT_JOIN_SEC;
        if (payload != nullptr && len >= 1 && payload[0] > 0) {
            seconds = payload[0];
        }
        // Obey locally with the host close -> 0.5 s pause -> open sequence. Never
        // report Extender search state back to Main.
        hostDeviceSearchRequestLocalOpen(seconds);
        return nullptr;
    }
    if (type == InterconnectMsgSearchStop) {
        hostDeviceSearchRequestLocalClose();
        return nullptr;
    }
    if (type == InterconnectMsgRebind) {
        if (payload == nullptr || len < 8 || interconnectStore == nullptr) {
            return "malformed_rebind";
        }
        if (interconnectStore->settings().role != InterconnectRoleExtender
            || !interconnectStore->settings().hasMain) {
            return "wrong_role";
        }
        handleRebindRequest(payload, len);
        return nullptr;
    }
    if (type == InterconnectMsgRebindResult) {
        if (payload == nullptr || len < 9) {
            return "malformed_rebind_result";
        }
        if (!rebindWaitActive) {
            return "rebind_not_active";
        }
        if (memcmp(payload, rebindWaitIeee, 8) != 0) {
            return "rebind_ieee_mismatch";
        }
        handleRebindResult(payload, len);
        return nullptr;
    }
    return "unknown_type";
}

void RouterInterconnect::handleRebindRequest(const uint8_t *payload, uint16_t len) {
    if (payload == nullptr || len < 8 || interconnectStore == nullptr) {
        return;
    }
    if (interconnectStore->settings().role != InterconnectRoleExtender
        || !interconnectStore->settings().hasMain) {
        return;
    }
    uint8_t outcome = SPI_REBIND_OUTCOME_FAILED;
    ZIGBEE_SPI_PROXY.rebindDevice(payload, &outcome, INTERCONNECT_REBIND_WAIT_MS);
    uint8_t result[9];
    memcpy(result, payload, 8);
    result[8] = outcome;
    enqueueExchange(
        InterconnectMsgRebindResult,
        interconnectStore->settings().mainMac,
        interconnectStore->settings().mainIp,
        interconnectStore->settings().mainPort,
        result,
        9
    );
}

void RouterInterconnect::handleRebindResult(const uint8_t *payload, uint16_t len) {
    if (payload == nullptr || len < 9 || !rebindWaitActive) {
        return;
    }
    if (memcmp(payload, rebindWaitIeee, 8) != 0) {
        return;
    }
    rebindWaitOutcome = payload[8];
    rebindWaitDone = true;
}

bool RouterInterconnect::rebindRemote(
    uint32_t routerId,
    const uint8_t ieee[8],
    uint8_t *outcomeOut,
    uint32_t timeoutMs
) {
    if (outcomeOut == nullptr || ieee == nullptr || interconnectStore == nullptr) {
        return false;
    }
    InterconnectPeer *peer = interconnectStore->findByRouterId(routerId);
    if (peer == nullptr || !peer->used) {
        *outcomeOut = SPI_REBIND_OUTCOME_FAILED;
        return false;
    }
    if (!peer->online) {
        LOGGER.warning("Remote rebind blocked: Extender offline");
        char typeBuf[32];
        formatMsgType((uint8_t)InterconnectMsgRebind, typeBuf, sizeof(typeBuf));
        logTrafficPacket(
            "TX",
            peer->mac,
            peer->ip,
            "exchange",
            typeBuf,
            ieee,
            8,
            0,
            false,
            "peer_offline"
        );
        *outcomeOut = SPI_REBIND_OUTCOME_FAILED;
        return false;
    }
    rebindWaitActive = true;
    rebindWaitDone = false;
    memcpy(rebindWaitIeee, ieee, 8);
    rebindWaitOutcome = SPI_REBIND_OUTCOME_FAILED;
    rebindWaitRouterId = routerId;
    if (!enqueueExchange(
            InterconnectMsgRebind,
            peer->mac,
            peer->ip,
            peer->port,
            ieee,
            8
        )) {
        rebindWaitActive = false;
        *outcomeOut = SPI_REBIND_OUTCOME_FAILED;
        return false;
    }
    // Rebind command is queued for the async outbound worker; wait only for
    // result delivered by the dedicated inbound worker.
    const uint32_t startedMs = millis();
    while (!rebindWaitDone && (uint32_t)(millis() - startedMs) < timeoutMs) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    rebindWaitActive = false;
    *outcomeOut = rebindWaitOutcome;
    return rebindWaitDone;
}

void RouterInterconnect::handleAcceptedClient(WiFiClient &client) {
    char remoteIp[16];
    formatClientRemoteIp(client, remoteIp);
    uint8_t helloBytes[6] = {0};
    if (!handshakeAsListener(client, helloBytes)) {
        logTrafficPacket(
            "RX",
            nullptr,
            remoteIp,
            "exchange",
            "handshake",
            helloBytes,
            6,
            0,
            false,
            "handshake_failed"
        );
        client.stop();
        return;
    }
    // Peek: pairing cleartext vs AEAD version byte.
    uint32_t waitStart = millis();
    while (client.available() < 1 && (uint32_t)(millis() - waitStart) < kListenerIoTimeoutMs) {
        delay(1);
    }
    if (client.available() < 1) {
        logTrafficPacket(
            "RX",
            nullptr,
            remoteIp,
            "exchange",
            "header",
            nullptr,
            0,
            0,
            false,
            "read_timeout"
        );
        client.stop();
        return;
    }
    const int first = client.peek();
    if (first == INTERCONNECT_PROTOCOL_VERSION) {
        uint8_t header[kHeaderLen] = {0};
        if (!readExact(client, header, kHeaderLen, kListenerIoTimeoutMs)) {
            logTrafficPacket(
                "RX",
                nullptr,
                remoteIp,
                "exchange",
                "header",
                header,
                kHeaderLen,
                64,
                false,
                "header_read_failed"
            );
            client.stop();
            return;
        }
        const uint16_t payloadLen = u16FromBe(header + 2);
        char typeBuf[32];
        formatMsgType(header[1], typeBuf, sizeof(typeBuf));
        if (payloadLen > INTERCONNECT_AEAD_MAX_PAYLOAD) {
            logTrafficPacket(
                "RX",
                nullptr,
                remoteIp,
                "exchange",
                typeBuf,
                header,
                kHeaderLen,
                64,
                false,
                "oversize_payload"
            );
            client.stop();
            return;
        }
        uint8_t body[INTERCONNECT_AEAD_MAX_PAYLOAD + kTagLen];
        if (!readExact(client, body, payloadLen + kTagLen, kListenerIoTimeoutMs)) {
            logTrafficPacket(
                "RX",
                nullptr,
                remoteIp,
                "exchange",
                typeBuf,
                header,
                kHeaderLen,
                64,
                false,
                "body_read_failed"
            );
            client.stop();
            return;
        }
        uint8_t frame[kHeaderLen + INTERCONNECT_AEAD_MAX_PAYLOAD + kTagLen];
        memcpy(frame, header, kHeaderLen);
        memcpy(frame + kHeaderLen, body, payloadLen + kTagLen);
        const size_t frameLen = kHeaderLen + payloadLen + kTagLen;

        uint8_t localMac[6];
        if (!localWifiMac(localMac)) {
            logTrafficPacket(
                "RX",
                nullptr,
                remoteIp,
                "exchange",
                typeBuf,
                frame,
                (uint16_t)frameLen,
                64,
                false,
                "no_local_mac"
            );
            client.stop();
            return;
        }
        // Try Main secret (we are Extender) or each peer secret (we are Main).
        uint8_t type = 0;
        uint8_t plain[INTERCONNECT_AEAD_MAX_PAYLOAD];
        uint16_t plainLen = 0;
        uint8_t matchedMac[6] = {0};
        bool opened = false;
        if (interconnectStore->settings().role == InterconnectRoleExtender
            && interconnectStore->settings().hasMain) {
            if (aeadOpen(
                    interconnectStore->settings().mainSecret,
                    localMac,
                    frame,
                    frameLen,
                    &type,
                    plain,
                    sizeof(plain),
                    &plainLen
                )) {
                opened = true;
                memcpy(matchedMac, interconnectStore->settings().mainMac, 6);
                interconnectStore->settingsMutable().mainOnline = true;
                interconnectStore->settingsMutable().mainLastAliveMs = millis();
                interconnectStore->settingsMutable().mainPacketsIn++;
                noteLiveUiChanged();
            }
        } else {
            for (int peerIndex = 0; peerIndex < INTERCONNECT_MAX_REPEATERS && !opened; peerIndex++) {
                InterconnectPeer *peer = interconnectStore->peerAt(peerIndex);
                if (peer == nullptr || !peer->hasSecret) {
                    continue;
                }
                if (aeadOpen(
                        peer->secret,
                        localMac,
                        frame,
                        frameLen,
                        &type,
                        plain,
                        sizeof(plain),
                        &plainLen
                    )) {
                    opened = true;
                    memcpy(matchedMac, peer->mac, 6);
                    peer->online = true;
                    peer->lastAliveMs = millis();
                    peer->packetsIn++;
                    noteLiveUiChanged();
                }
            }
        }
        if (!opened) {
            logTrafficPacket(
                "RX",
                nullptr,
                remoteIp,
                "exchange",
                typeBuf,
                frame,
                (uint16_t)frameLen,
                64,
                false,
                "bad_aead"
            );
            client.stop();
            return;
        }
        writeAll(client, (const uint8_t *)"OK", 2);
        client.stop();
        if (!enqueueInboundPayload(type, plain, plainLen, matchedMac, remoteIp)) {
            logTrafficPacket(
                "RX",
                matchedMac,
                remoteIp,
                "exchange",
                typeBuf,
                plain,
                plainLen,
                64,
                false,
                "inbound_queue_full"
            );
        }
        return;
    }

    // Cleartext "ask": identity + FW version.
    if (first == 'a') {
        if (pairingWaitActiveFlag) {
            handlePairingAsListener(client);
            client.stop();
            return;
        }
        // Not pairing: answer ask so Main can refresh Extender VERSION anytime.
        uint8_t askBuf[3] = {0};
        const bool askOk = readExact(client, askBuf, 3, kIoTimeoutMs)
            && memcmp(askBuf, "ask", 3) == 0;
        if (!askOk) {
            logTrafficPacket(
                "RX",
                nullptr,
                remoteIp,
                "ask",
                "identity",
                nullptr,
                0,
                0,
                false,
                "bad_ask"
            );
            client.stop();
            return;
        }
        uint8_t identityPayload[64];
        uint16_t identityLen = 0;
        const bool ok = writeLocalIdentityReply(client, identityPayload, &identityLen);
        logTrafficPacket(
            "RX",
            nullptr,
            remoteIp,
            "ask",
            "identity",
            ok ? identityPayload : nullptr,
            ok ? identityLen : 0,
            0,
            ok,
            ok ? nullptr : "identity_reply_failed"
        );
        client.stop();
        return;
    }

    const uint8_t badFirst = (uint8_t)first;
    logTrafficPacket(
        "RX",
        nullptr,
        remoteIp,
        "exchange",
        "header",
        &badFirst,
        1,
        0,
        false,
        "bad_first_byte"
    );
    client.stop();
}

bool RouterInterconnect::handlePairingAsListener(WiFiClient &client) {
    char remoteIp[16];
    formatClientRemoteIp(client, remoteIp);
    auto logPairCycle = [&](bool accepted, const char *reason, const char *extra) {
        logTrafficPacket(
            "RX",
            nullptr,
            remoteIp,
            "pair",
            "pair_request",
            nullptr,
            0,
            0,
            accepted,
            reason,
            extra
        );
    };
    uint8_t askBuf[3] = {0};
    const bool askOk = readExact(client, askBuf, 3, kIoTimeoutMs)
        && memcmp(askBuf, "ask", 3) == 0;
    if (!askOk) {
        logPairCycle(false, "bad_ask", nullptr);
        return false;
    }
    if (!writeLocalIdentityReply(client)) {
        logPairCycle(false, "identity_reply_failed", nullptr);
        return false;
    }

    uint8_t peerNameLen = 0;
    if (!readExact(client, &peerNameLen, 1, kIoTimeoutMs) || peerNameLen == 0
        || peerNameLen > INTERCONNECT_NAME_MAX) {
        logPairCycle(false, "pair_read_failed", nullptr);
        return false;
    }
    char peerName[INTERCONNECT_NAME_MAX + 1];
    memset(peerName, 0, sizeof(peerName));
    if (!readExact(client, (uint8_t *)peerName, peerNameLen, kIoTimeoutMs)) {
        logPairCycle(false, "pair_read_failed", nullptr);
        return false;
    }
    uint8_t peerMac[6];
    uint8_t portBe[2];
    uint8_t secret[INTERCONNECT_SECRET_LEN];
    uint8_t routerIdBe[4];
    uint8_t channel = 0;
    if (!readExact(client, peerMac, 6, kIoTimeoutMs) || !readExact(client, portBe, 2, kIoTimeoutMs)
        || !readExact(client, secret, INTERCONNECT_SECRET_LEN, kIoTimeoutMs)
        || !readExact(client, routerIdBe, 4, kIoTimeoutMs) || !readExact(client, &channel, 1, kIoTimeoutMs)) {
        logPairCycle(false, "pair_read_failed", nullptr);
        return false;
    }
    const uint16_t peerPort = u16FromBe(portBe);
    const uint32_t peerRouterId = ((uint32_t)routerIdBe[0] << 24)
        | ((uint32_t)routerIdBe[1] << 16) | ((uint32_t)routerIdBe[2] << 8)
        | (uint32_t)routerIdBe[3];
    char peerIp[16];
    peerIp[0] = '\0';
    IPAddress remote = client.remoteIP();
    if (remote != IPAddress((uint32_t)0)) {
        snprintf(
            peerIp,
            sizeof(peerIp),
            "%u.%u.%u.%u",
            remote[0],
            remote[1],
            remote[2],
            remote[3]
        );
    }
    char peerMacText[18];
    formatMacText(peerMac, peerMacText);
    char pairExtra[192];
    snprintf(
        pairExtra,
        sizeof(pairExtra),
        "name=%s mac=%s port=%u id=%lu ch=%u secret=<redacted>",
        peerName,
        peerMacText,
        (unsigned)peerPort,
        (unsigned long)peerRouterId,
        (unsigned)channel
    );
    if (!writeAll(client, (const uint8_t *)"OK", 2)) {
        logPairCycle(false, "write_failed", pairExtra);
        return false;
    }
    uint8_t finalOk[2] = {0};
    if (!readExact(client, finalOk, 2, kIoTimeoutMs)
        || finalOk[0] != 'O' || finalOk[1] != 'K') {
        logPairCycle(false, "final_ok_failed", pairExtra);
        return false;
    }
    if (!interconnectStore->setMainPeer(peerName, peerMac, peerIp, peerPort, secret)) {
        logPairCycle(false, "set_main_failed", pairExtra);
        return false;
    }
    logPairCycle(true, nullptr, pairExtra);
    if (channel >= 11 && channel <= 26 && applyZigbeeChannelHandler != nullptr) {
        applyZigbeeChannelHandler(channel);
    }
    cancelPairingWait();
    LOGGER.info(String("Interconnect paired to Main ") + peerName + " @" + peerIp);
    justBootedSent = false;
    return true;
}

bool RouterInterconnect::runPairingAsInitiator(
    const char *ip,
    uint16_t port,
    const uint8_t *expectedMacOrNull,
    uint32_t replaceRouterIdOrZero
) {
    if (ip == nullptr || port == 0 || interconnectStore == nullptr) {
        return false;
    }
    if (interconnectStore->settings().role != InterconnectRoleMain) {
        return false;
    }
    const uint32_t replaceRouterId =
        replaceRouterIdOrZero != 0 ? replaceRouterIdOrZero : scanReplaceRouterId;
    InterconnectPeer *earlyReplacePeer =
        replaceRouterId != 0 ? interconnectStore->findByRouterId(replaceRouterId) : nullptr;
    const uint8_t *logMac = expectedMacOrNull != nullptr
        ? expectedMacOrNull
        : (earlyReplacePeer != nullptr ? earlyReplacePeer->mac : nullptr);
    auto logPair = [&](const uint8_t *gateMac, bool accepted, const char *reason, const char *extra) {
        logTrafficPacket(
            "TX",
            gateMac,
            ip,
            "pair",
            "pair_request",
            nullptr,
            0,
            0,
            accepted,
            reason,
            extra
        );
    };

    WiFiClient client;
    if (!client.connect(ip, port, kIoTimeoutMs)) {
        LOGGER.warning(String("Interconnect pair connect failed to ") + ip);
        logPair(logMac, false, "connect_failed", nullptr);
        return false;
    }
    client.setTimeout(kIoTimeoutMs);
    if (!handshakeAsInitiator(client)) {
        client.stop();
        logPair(logMac, false, "handshake_failed", nullptr);
        return false;
    }
    if (!writeAll(client, (const uint8_t *)"ask", 3)) {
        client.stop();
        logPair(logMac, false, "write_failed", nullptr);
        return false;
    }

    char peerName[INTERCONNECT_NAME_MAX + 1];
    char peerVersion[INTERCONNECT_FW_VERSION_MAX + 1];
    uint8_t peerMac[6];
    const bool identityOk = readPeerIdentityReply(
        client,
        peerName,
        sizeof(peerName),
        peerMac,
        peerVersion,
        sizeof(peerVersion)
    );
    if (!identityOk) {
        client.stop();
        logPair(logMac, false, "identity_read_failed", nullptr);
        return false;
    }

    if (expectedMacOrNull != nullptr && memcmp(peerMac, expectedMacOrNull, 6) != 0) {
        LOGGER.warning("Interconnect pair MAC mismatch at " + String(ip));
        client.stop();
        logPair(logMac, false, "mac_mismatch", nullptr);
        return false;
    }

    InterconnectPeer *existing = interconnectStore->findByMac(peerMac);
    InterconnectPeer *replacePeer =
        replaceRouterId != 0 ? interconnectStore->findByRouterId(replaceRouterId) : nullptr;
    if (replaceRouterId != 0 && replacePeer == nullptr) {
        LOGGER.warning("Interconnect replace target routerId missing");
        client.stop();
        logPair(logMac, false, "replace_target_missing", nullptr);
        return false;
    }
    if (existing == nullptr && replacePeer == nullptr
        && interconnectStore->peerCount() >= INTERCONNECT_MAX_REPEATERS) {
        LOGGER.warning("Interconnect peer table full");
        client.stop();
        logPair(logMac, false, "peer_table_full", nullptr);
        return false;
    }

    uint8_t localMac[6];
    if (!localWifiMac(localMac)) {
        client.stop();
        logPair(logMac, false, "no_local_mac", nullptr);
        return false;
    }
    const uint8_t mainChannel =
        localZigbeeChannelProvider != nullptr ? localZigbeeChannelProvider() : (uint8_t)11;
    // Same-MAC re-pair and replace-with-new keep routerId + channel so device binds stay.
    uint32_t routerId = 0;
    uint8_t zigbeeChannel = 0;
    if (existing != nullptr) {
        routerId = existing->routerId;
        zigbeeChannel = existing->zigbeeChannel;
    } else if (replacePeer != nullptr) {
        routerId = replacePeer->routerId;
        zigbeeChannel = replacePeer->zigbeeChannel;
    } else {
        routerId = interconnectStore->allocateRouterId();
        zigbeeChannel = interconnectStore->allocateZigbeeChannel(mainChannel);
    }
    if (routerId == 0 || zigbeeChannel == 0) {
        LOGGER.warning("Interconnect cannot allocate routerId/channel");
        client.stop();
        logPair(logMac, false, "router_id_channel_unavailable", nullptr);
        return false;
    }
    uint8_t secret[INTERCONNECT_SECRET_LEN];
    esp_fill_random(secret, sizeof(secret));

    const char *localName = interconnectStore->settings().routerName;
    const uint8_t nameLen = (uint8_t)strnlen(localName, INTERCONNECT_NAME_MAX);
    const uint16_t localPort = interconnectStore->settings().port;
    uint8_t portBe[2];
    u16Be(portBe, localPort);
    uint8_t routerIdBe[4];
    routerIdBe[0] = (uint8_t)((routerId >> 24) & 0xFF);
    routerIdBe[1] = (uint8_t)((routerId >> 16) & 0xFF);
    routerIdBe[2] = (uint8_t)((routerId >> 8) & 0xFF);
    routerIdBe[3] = (uint8_t)(routerId & 0xFF);
    char localMacText[18];
    formatMacText(localMac, localMacText);
    char pairExtra[192];
    snprintf(
        pairExtra,
        sizeof(pairExtra),
        "name=%s mac=%s port=%u id=%lu ch=%u secret=<redacted>",
        localName,
        localMacText,
        (unsigned)localPort,
        (unsigned long)routerId,
        (unsigned)zigbeeChannel
    );

    const bool requestOk = writeAll(client, &nameLen, 1)
        && writeAll(client, (const uint8_t *)localName, nameLen)
        && writeAll(client, localMac, 6) && writeAll(client, portBe, 2)
        && writeAll(client, secret, INTERCONNECT_SECRET_LEN) && writeAll(client, routerIdBe, 4)
        && writeAll(client, &zigbeeChannel, 1);
    if (!requestOk) {
        client.stop();
        logPair(logMac, false, "write_failed", pairExtra);
        return false;
    }

    uint8_t ok[2] = {0};
    const bool okReply = readExact(client, ok, 2, kIoTimeoutMs)
        && ok[0] == 'O' && ok[1] == 'K';
    if (!okReply) {
        client.stop();
        logPair(logMac, false, "ok_failed", pairExtra);
        return false;
    }
    const bool finalOkSent = writeAll(client, (const uint8_t *)"OK", 2);
    if (!finalOkSent) {
        client.stop();
        logPair(logMac, false, "write_failed", pairExtra);
        return false;
    }
    client.stop();

    InterconnectPeer *peer = existing;
    if (peer == nullptr && replacePeer != nullptr) {
        if (!interconnectStore->replacePeerEndpoint(
                routerId,
                peerName,
                peerMac,
                ip,
                port,
                secret
            )) {
            LOGGER.warning("Interconnect replacePeerEndpoint failed after pairing OK");
            logPair(logMac, false, "peer_store_failed", pairExtra);
            return false;
        }
        peer = interconnectStore->findByRouterId(routerId);
    } else if (peer == nullptr) {
        peer = interconnectStore->addPeer(
            peerName,
            peerMac,
            ip,
            port,
            routerId,
            zigbeeChannel,
            secret
        );
        if (peer == nullptr) {
            LOGGER.warning("Interconnect addPeer failed after pairing OK");
            logPair(logMac, false, "peer_store_failed", pairExtra);
            return false;
        }
    } else {
        strncpy(peer->name, peerName, INTERCONNECT_NAME_MAX);
        peer->name[INTERCONNECT_NAME_MAX] = '\0';
        strncpy(peer->ip, ip, sizeof(peer->ip) - 1);
        peer->ip[sizeof(peer->ip) - 1] = '\0';
        peer->port = port;
        memcpy(peer->secret, secret, INTERCONNECT_SECRET_LEN);
        peer->hasSecret = true;
    }
    if (peer == nullptr) {
        logPair(logMac, false, "peer_store_failed", pairExtra);
        return false;
    }
    strncpy(peer->hostVersion, peerVersion, INTERCONNECT_FW_VERSION_MAX);
    peer->hostVersion[INTERCONNECT_FW_VERSION_MAX] = '\0';
    peer->online = true;
    peer->lastAliveMs = millis();
    interconnectStore->requestPersist();
    noteLiveUiChanged();
    logPair(peer->mac, true, nullptr, pairExtra);
    // Push current Main-owned settings immediately after pairing/re-pair.
    pushVariablesToPeer(peer->mac, peer->ip, peer->port);
    const char *label = existing != nullptr
        ? "Interconnect re-paired Extender "
        : (replacePeer != nullptr ? "Interconnect replaced Extender " : "Interconnect paired Extender ");
    LOGGER.info(
        String(label)
        + peerName + " id=" + String((unsigned long)routerId)
        + " ch=" + String(zigbeeChannel)
        + " ver=" + peerVersion
    );
    if (rePairPhase != RePairPhaseIdle || scanReplaceRouterId != 0) {
        setRePairStatus("ok");
        clearRePairState();
        scanReplaceRouterId = 0;
    }
    return true;
}

void RouterInterconnect::acceptClients() {
    // Runs on the dedicated inbound task. Only the listen-socket swap in begin()
    // shares serverMutex; per-client exchange handling is independent per connection.
    for (int drained = 0; drained < 8; drained++) {
        WiFiClient client;
        bool haveListener = false;
        if (serverMutex != nullptr) {
            if (xSemaphoreTake(serverMutex, pdMS_TO_TICKS(20)) != pdTRUE) {
                return;
            }
            haveListener = server != nullptr;
            if (haveListener) {
                client = server->available();
            }
            xSemaphoreGive(serverMutex);
        } else {
            haveListener = server != nullptr;
            if (haveListener) {
                client = server->available();
            }
        }
        if (!haveListener || !client) {
            return;
        }
        client.setTimeout(kListenerIoTimeoutMs);
        handleAcceptedClient(client);
    }
}

void RouterInterconnect::maybeRefreshMainLiveness() {
    if (interconnectStore == nullptr) {
        return;
    }
    if (interconnectStore->settings().role != InterconnectRoleExtender
        || !interconnectStore->settings().hasMain) {
        return;
    }
    const uint32_t lastAliveMs = interconnectStore->settings().mainLastAliveMs;
    if (lastAliveMs == 0) {
        return;
    }
    const uint32_t timeoutMs =
        ((uint32_t)interconnectStore->settings().checkAliveSec + INTERCONNECT_MAIN_DEAD_GRACE_SEC)
        * 1000UL;
    if ((uint32_t)(millis() - lastAliveMs) > timeoutMs) {
        if (interconnectStore->settings().mainOnline) {
            interconnectStore->settingsMutable().mainOnline = false;
            noteLiveUiChanged();
            LOGGER.warning("Interconnect Main marked dead; holding outbound queue");
        }
    }
}

void RouterInterconnect::pumpQueue() {
    if (jobQueue == nullptr || interconnectStore == nullptr) {
        return;
    }
    if (queueMutex != nullptr
        && xSemaphoreTake(queueMutex, pdMS_TO_TICKS(50)) != pdTRUE) {
        return;
    }
    const bool extenderHoldForDeadMain =
        interconnectStore->settings().role == InterconnectRoleExtender
        && interconnectStore->settings().hasMain
        && !interconnectStore->settings().mainOnline;
    int selected = -1;
    bool droppedOffline = false;
    InterconnectJob job{};
    InterconnectJob droppedJob{};
    const uint32_t nowMs = millis();
    auto isSearchExchange = [](const InterconnectJob &candidate) -> bool {
        return candidate.kind == InterconnectJobExchange
            && (candidate.type == InterconnectMsgSearchStart
                || candidate.type == InterconnectMsgSearchStop);
    };
    auto readyToSend = [&nowMs, &isSearchExchange](const InterconnectJob &candidate) -> bool {
        if (!isSearchExchange(candidate) || candidate.notBeforeMs == 0) {
            return true;
        }
        return (int32_t)(nowMs - candidate.notBeforeMs) >= 0;
    };
    // Two passes: user search commands go ahead of queued telemetry/commands.
    for (int pass = 0; pass < 2 && selected < 0 && !droppedOffline; pass++) {
        const bool wantSearch = pass == 0;
        for (int i = 0; i < INTERCONNECT_QUEUE_DEPTH; i++) {
            if (!jobQueue[i].used) {
                continue;
            }
            if (extenderHoldForDeadMain && jobQueue[i].kind == InterconnectJobExchange) {
                // Keep collecting/holding outbound traffic until Main checkAlive resumes.
                continue;
            }
            if (isSearchExchange(jobQueue[i]) != wantSearch) {
                continue;
            }
            if (!readyToSend(jobQueue[i])) {
                continue;
            }
            job = jobQueue[i];
            if (job.kind == InterconnectJobExchange
                && interconnectStore->settings().role == InterconnectRoleMain) {
                InterconnectPeer *peer = interconnectStore->findByMac(job.peerMac);
                if (peer != nullptr && !peerAllowsOutboundType(peer, job.type)) {
                    droppedJob = job;
                    droppedOffline = true;
                    jobQueue[i].used = false;
                    jobCount--;
                    break;
                }
            }
            jobQueue[i].used = false;
            jobCount--;
            selected = i;
            break;
        }
    }
    if (queueMutex != nullptr) {
        xSemaphoreGive(queueMutex);
    }
    if (droppedOffline) {
        char typeBuf[32];
        formatMsgType((uint8_t)droppedJob.type, typeBuf, sizeof(typeBuf));
        logTrafficPacket(
            "TX",
            droppedJob.peerMac,
            droppedJob.peerIp,
            "exchange",
            typeBuf,
            droppedJob.payload,
            droppedJob.payloadLen,
            0,
            false,
            "peer_offline"
        );
        return;
    }
    if (selected < 0) {
        return;
    }

    if (job.kind == InterconnectJobExchange) {
        char typeBuf[32];
        formatMsgType((uint8_t)job.type, typeBuf, sizeof(typeBuf));
        uint8_t secretCopy[INTERCONNECT_SECRET_LEN];
        const uint8_t *secret = nullptr;
        if (interconnectStore->settings().role == InterconnectRoleExtender) {
            if (!interconnectStore->settings().hasMain) {
                logTrafficPacket(
                    "TX",
                    job.peerMac,
                    job.peerIp,
                    "exchange",
                    typeBuf,
                    job.payload,
                    job.payloadLen,
                    0,
                    false,
                    "main_not_paired"
                );
                return;
            }
            memcpy(secretCopy, interconnectStore->settings().mainSecret, INTERCONNECT_SECRET_LEN);
            secret = secretCopy;
        } else {
            InterconnectPeer *peer = interconnectStore->findByMac(job.peerMac);
            if (peer == nullptr) {
                logTrafficPacket(
                    "TX",
                    job.peerMac,
                    job.peerIp,
                    "exchange",
                    typeBuf,
                    job.payload,
                    job.payloadLen,
                    0,
                    false,
                    "peer_missing"
                );
                return;
            }
            if (!peer->hasSecret) {
                logTrafficPacket(
                    "TX",
                    job.peerMac,
                    job.peerIp,
                    "exchange",
                    typeBuf,
                    job.payload,
                    job.payloadLen,
                    0,
                    false,
                    "peer_secret_missing"
                );
                return;
            }
            memcpy(secretCopy, peer->secret, INTERCONNECT_SECRET_LEN);
            secret = secretCopy;
        }
        uint8_t localMac[6];
        if (!localWifiMac(localMac)) {
            logTrafficPacket(
                "TX",
                job.peerMac,
                job.peerIp,
                "exchange",
                typeBuf,
                job.payload,
                job.payloadLen,
                0,
                false,
                "no_local_mac"
            );
            return;
        }
        // Blocking TCP/AEAD runs on the icQueue worker, not the Arduino loop.
        const bool ok = runUniversalExchangeAsClient(
            job.peerIp,
            job.peerPort,
            secret,
            job.peerMac,
            job.type,
            job.payload,
            job.payloadLen
        );
        if (ok) {
            InterconnectPeer *peer = interconnectStore->findByMac(job.peerMac);
            if (peer != nullptr) {
                peer->packetsOut++;
                peer->lastAliveMs = millis();
                peer->online = true;
                noteLiveUiChanged();
            } else if (interconnectStore->settings().role == InterconnectRoleExtender) {
                interconnectStore->settingsMutable().mainOnline = true;
                interconnectStore->settingsMutable().mainLastAliveMs = millis();
                interconnectStore->settingsMutable().mainPacketsOut++;
                noteLiveUiChanged();
            }
        } else if (interconnectStore->settings().role == InterconnectRoleExtender
                   && interconnectStore->settings().hasMain) {
            // Failed delivery while Main was thought online: keep the job for later.
            if (queueMutex == nullptr
                || xSemaphoreTake(queueMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
                if (jobCount < INTERCONNECT_QUEUE_DEPTH) {
                    for (int i = 0; i < INTERCONNECT_QUEUE_DEPTH; i++) {
                        if (!jobQueue[i].used) {
                            jobQueue[i] = job;
                            jobQueue[i].used = true;
                            jobCount++;
                            break;
                        }
                    }
                }
                interconnectStore->settingsMutable().mainOnline = false;
                noteLiveUiChanged();
                if (queueMutex != nullptr) {
                    xSemaphoreGive(queueMutex);
                }
            }
            LOGGER.warning("Interconnect send to Main failed; holding queue");
        } else if (interconnectStore->settings().role == InterconnectRoleMain
                   && (job.type == InterconnectMsgSearchStart
                       || job.type == InterconnectMsgSearchStop)) {
            // Search is a one-way control command. Retry only failed deliveries, with a
            // bounded count and spaced delay — never a periodic search packet stream.
            if (job.searchRetries < kSearchDeliveryRetries) {
                InterconnectJob retryJob = job;
                retryJob.searchRetries = (uint8_t)(job.searchRetries + 1);
                retryJob.notBeforeMs = millis() + kSearchRetryDelayMs;
                if (enqueueJob(retryJob)) {
                    LOGGER.warning(
                        String("Interconnect search command failed; retry ")
                        + String((unsigned)retryJob.searchRetries) + "/"
                        + String((unsigned)kSearchDeliveryRetries)
                    );
                }
            }
        }
    } else if (job.kind == InterconnectJobPairConnect) {
        bool macExpected = false;
        for (int i = 0; i < 6; i++) {
            if (job.peerMac[i] != 0) {
                macExpected = true;
                break;
            }
        }
        const uint32_t replaceId = scanReplaceRouterId;
        const bool ok = runPairingAsInitiator(
            job.peerIp,
            job.peerPort,
            macExpected ? job.peerMac : nullptr,
            replaceId
        );
        if (!ok) {
            LOGGER.warning(
                String("Interconnect pair failed to ") + job.peerIp + ":" + String(job.peerPort)
            );
            if (rePairPhase == RePairPhaseTryIp && macExpected) {
                LOGGER.info("Interconnect re-pair falling back to MAC scan");
                if (!startSubnetScanForMac(job.peerMac, interconnectStore->settings().port)) {
                    setRePairStatus("failed");
                    clearRePairState();
                }
            } else if (rePairPhase != RePairPhaseIdle || replaceId != 0) {
                setRePairStatus("failed");
                clearRePairState();
                scanReplaceRouterId = 0;
            }
        }
    } else if (job.kind == InterconnectJobScanProbe) {
        runScanProbeJob(job);
    } else if (job.kind == InterconnectJobVersionProbe) {
        runVersionProbeJob(job);
    }
}

void RouterInterconnect::maybeSendCheckAlive() {
    if (interconnectStore == nullptr) {
        return;
    }
    if (interconnectStore->settings().role != InterconnectRoleMain) {
        return;
    }
    const uint32_t intervalMs = (uint32_t)interconnectStore->settings().checkAliveSec * 1000UL;
    if ((uint32_t)(millis() - lastCheckAliveMs) < intervalMs) {
        return;
    }
    lastCheckAliveMs = millis();
    for (uint32_t routerId = 1; routerId <= INTERCONNECT_MAX_REPEATERS + 8; routerId++) {
        InterconnectPeer *peer = interconnectStore->findByRouterId(routerId);
        if (peer == nullptr || !peer->used) {
            continue;
        }
        enqueueExchange(
            InterconnectMsgCheckAlive,
            peer->mac,
            peer->ip,
            peer->port,
            nullptr,
            0
        );
        if (peer->lastAliveMs != 0
            && (uint32_t)(millis() - peer->lastAliveMs) > intervalMs * 2) {
            if (peer->online) {
                peer->online = false;
                noteLiveUiChanged();
            }
        }
    }
}

bool RouterInterconnect::maybeSendJustBooted(bool force) {
    if (interconnectStore == nullptr) {
        return false;
    }
    if (justBootedSent && !force) {
        return true;
    }
    if (interconnectStore->settings().role != InterconnectRoleExtender
        || !interconnectStore->settings().hasMain) {
        return false;
    }
    if (WiFi.localIP() == IPAddress((uint32_t)0)) {
        return false;
    }
    const char *version = FIRMWARE_VERSION_HOST;
    const bool queued = enqueueExchange(
        InterconnectMsgJustBooted,
        interconnectStore->settings().mainMac,
        interconnectStore->settings().mainIp,
        interconnectStore->settings().mainPort,
        (const uint8_t *)version,
        (uint16_t)strlen(version)
    );
    if (!queued) {
        // Queue full: retry on the next loop instead of dropping the hello.
        return false;
    }
    justBootedSent = true;
    LOGGER.info("Interconnect hello just_booted sent to Main");
    return true;
}

bool RouterInterconnect::maybeForwardLocalSpiEvent(const SpiFrame &frame) {
    if (interconnectStore == nullptr) {
        return false;
    }
    if (interconnectStore->settings().role != InterconnectRoleExtender
        || !interconnectStore->settings().hasMain) {
        return false;
    }
    switch (frame.cmd) {
        case SpiEvtDeviceJoin:
        case SpiEvtDeviceLeave:
        case SpiEvtAttrReport:
        case SpiEvtCmdResult:
        case SpiEvtJoinClosed:
        case SpiEvtRebindResult:
        case SpiEvtConfigRequest:
            break;
        default:
            return false;
    }
    // Retranslate every packet; do not filter duplicates.
    if (1u + frame.length > INTERCONNECT_AEAD_MAX_PAYLOAD) {
        logTrafficPacket(
            "TX",
            interconnectStore->settings().mainMac,
            interconnectStore->settings().mainIp,
            "exchange",
            "zigbee_packet",
            nullptr,
            (uint16_t)(1u + frame.length),
            0,
            false,
            "oversize_payload"
        );
        return false;
    }
    uint8_t payload[INTERCONNECT_AEAD_MAX_PAYLOAD];
    payload[0] = frame.cmd;
    if (frame.length > 0) {
        memcpy(payload + 1, frame.payload, frame.length);
    }
    return enqueueExchange(
        InterconnectMsgZigbeePacket,
        interconnectStore->settings().mainMac,
        interconnectStore->settings().mainIp,
        interconnectStore->settings().mainPort,
        payload,
        (uint16_t)(1u + frame.length)
    );
}

#endif
