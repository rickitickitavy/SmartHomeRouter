#include "HostProductApi.h"

#if defined(BOARD_ROLE_HOST)

#include "FirmwareOta.h"
#include "HostAuth.h"
#include "Logger.h"
#include "UserStore.h"

#include "esp_heap_caps.h"
#include "esp_http_server.h"

#include <stdlib.h>
#include <string.h>

// Multipart POST /update — same contract as WebConsole handleOtaUpload + handleOtaDone.
// Browser sends FormData field "firmware" with the joined ZIP.

static bool sessionIsAdmin(httpd_req_t *request) {
    const size_t cookieLen = httpd_req_get_hdr_value_len(request, "Cookie") + 1;
    if (cookieLen <= 1) {
        return false;
    }
    char *cookieHeader = (char *)malloc(cookieLen);
    if (cookieHeader == nullptr) {
        return false;
    }
    if (httpd_req_get_hdr_value_str(request, "Cookie", cookieHeader, cookieLen) != ESP_OK) {
        free(cookieHeader);
        return false;
    }
    char userName[USER_NAME_MAX] = {};
    bool isAdmin = false;
    const bool ok = hostAuthSessionUser(cookieHeader, userName, sizeof(userName), &isAdmin);
    free(cookieHeader);
    if (!ok) {
        return false;
    }
    if (isAdmin) {
        return true;
    }
    UserStore *users = hostProductUserStore();
    const UserRecord *actor = users != nullptr ? users->findByName(userName) : nullptr;
    return actor != nullptr && actor->isAdmin;
}

static esp_err_t sendText(httpd_req_t *request, const char *status, const char *type, const char *body) {
    httpd_resp_set_status(request, status);
    httpd_resp_set_type(request, type);
    return httpd_resp_send(request, body, HTTPD_RESP_USE_STRLEN);
}

static bool extractBoundary(httpd_req_t *request, char *boundaryOut, size_t boundaryOutSize) {
    if (boundaryOut == nullptr || boundaryOutSize < 8) {
        return false;
    }
    boundaryOut[0] = '\0';
    const size_t typeLen = httpd_req_get_hdr_value_len(request, "Content-Type") + 1;
    if (typeLen <= 1) {
        return false;
    }
    char *typeHeader = (char *)malloc(typeLen);
    if (typeHeader == nullptr) {
        return false;
    }
    if (httpd_req_get_hdr_value_str(request, "Content-Type", typeHeader, typeLen) != ESP_OK) {
        free(typeHeader);
        return false;
    }
    const char *marker = strstr(typeHeader, "boundary=");
    if (marker == nullptr) {
        free(typeHeader);
        return false;
    }
    marker += 9;
    if (*marker == '"') {
        marker++;
    }
    size_t len = 0;
    while (marker[len] != '\0' && marker[len] != '"' && marker[len] != ';' && marker[len] != ' '
           && len + 1 < boundaryOutSize) {
        boundaryOut[len] = marker[len];
        len++;
    }
    boundaryOut[len] = '\0';
    free(typeHeader);
    return len > 0;
}

static bool findFirmwarePart(
    const uint8_t *blob,
    size_t blobLen,
    const char *dashBoundary,
    size_t dashLen,
    const uint8_t **partOut,
    size_t *partLenOut
) {
    if (blob == nullptr || partOut == nullptr || partLenOut == nullptr || dashBoundary == nullptr) {
        return false;
    }
    *partOut = nullptr;
    *partLenOut = 0;
    // Scan for name="firmware" then header/body separator.
    size_t nameAt = blobLen;
    for (size_t i = 0; i + 15 <= blobLen; i++) {
        if (memcmp(blob + i, "name=\"firmware\"", 15) == 0) {
            nameAt = i;
            break;
        }
    }
    if (nameAt >= blobLen) {
        return false;
    }
    size_t bodyAt = blobLen;
    for (size_t i = nameAt; i + 4 <= blobLen; i++) {
        if (blob[i] == '\r' && blob[i + 1] == '\n' && blob[i + 2] == '\r' && blob[i + 3] == '\n') {
            bodyAt = i + 4;
            break;
        }
    }
    if (bodyAt >= blobLen) {
        return false;
    }
    // End at \r\n--boundary (preferred) or --boundary.
    size_t endAt = blobLen;
    for (size_t i = bodyAt; i + dashLen <= blobLen; i++) {
        if (memcmp(blob + i, dashBoundary, dashLen) == 0) {
            endAt = i;
            break;
        }
    }
    if (endAt == blobLen) {
        const size_t bareLen = dashLen >= 2 ? dashLen - 2 : 0;
        if (bareLen > 0) {
            for (size_t i = bodyAt; i + bareLen <= blobLen; i++) {
                if (memcmp(blob + i, dashBoundary + 2, bareLen) == 0) {
                    endAt = i;
                    break;
                }
            }
        }
    }
    if (endAt < bodyAt) {
        return false;
    }
    *partOut = blob + bodyAt;
    *partLenOut = endAt - bodyAt;
    return true;
}

static bool writeStagingChunks(const uint8_t *data, size_t length) {
    constexpr size_t kChunk = 128 * 1024;
    size_t offset = 0;
    while (offset < length) {
        const size_t n = (length - offset) > kChunk ? kChunk : (length - offset);
        if (!FIRMWARE_OTA.writeStaging(data + offset, n)) {
            return false;
        }
        offset += n;
    }
    return true;
}

static bool recvAllPsram(httpd_req_t *request, size_t total, uint8_t **outBlob) {
    *outBlob = nullptr;
    if (total == 0 || total > 12u * 1024u * 1024u) {
        return false;
    }
    uint8_t *blob = (uint8_t *)heap_caps_malloc(total, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (blob == nullptr) {
        return false;
    }
    size_t received = 0;
    while (received < total) {
        const size_t remaining = total - received;
        const size_t want = remaining > (48 * 1024) ? (48 * 1024) : remaining;
        const int got = httpd_req_recv(request, (char *)blob + received, want);
        if (got <= 0) {
            free(blob);
            return false;
        }
        received += (size_t)got;
    }
    *outBlob = blob;
    return true;
}

esp_err_t hostProductHandleFirmwareUploadPost(httpd_req_t *request) {
    if (!sessionIsAdmin(request)) {
        return sendText(request, "401 Unauthorized", "text/plain", "Unauthorized");
    }

    char boundary[72] = {};
    if (!extractBoundary(request, boundary, sizeof(boundary))) {
        return sendText(request, "400 Bad Request", "text/plain", "Need multipart firmware upload");
    }

    const size_t total = request->content_len;
    if (total == 0) {
        return sendText(request, "400 Bad Request", "text/plain", "Empty upload");
    }

    LOGGER.info("HTTP OTA firmware start");
    if (!FIRMWARE_OTA.beginStaging(total)) {
        return sendText(request, "500 Internal Server Error", "text/plain", "Staging begin failed");
    }

    char dashBoundary[80];
    snprintf(dashBoundary, sizeof(dashBoundary), "\r\n--%s", boundary);
    const size_t dashLen = strlen(dashBoundary);

    bool otaFailed = false;

    // Fast path: absorb the whole multipart into PSRAM first (network-bound), then
    // write LittleFS in large chunks. Interleaving flash writes with recv was the
    // main SoftAP upload stall vs Arduino AsyncWebServer.
    uint8_t *blob = nullptr;
    if (recvAllPsram(request, total, &blob) && blob != nullptr) {
        const uint8_t *part = nullptr;
        size_t partLen = 0;
        if (!findFirmwarePart(blob, total, dashBoundary, dashLen, &part, &partLen) || partLen == 0) {
            otaFailed = true;
        } else if (!writeStagingChunks(part, partLen)) {
            otaFailed = true;
        }
        free(blob);
    } else {
        // Fallback: stream with a large window if PSRAM cannot hold the body.
        constexpr size_t kWindowCap = 48 * 1024;
        char *window = (char *)heap_caps_malloc(kWindowCap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (window == nullptr) {
            window = (char *)malloc(kWindowCap);
        }
        if (window == nullptr) {
            FIRMWARE_OTA.abortStaging();
            return sendText(request, "507 Insufficient Storage", "text/plain", "Out of memory");
        }

        enum class Phase : uint8_t { SeekPart, SeekBody, WriteBody };
        Phase phase = Phase::SeekPart;
        size_t received = 0;
        size_t windowLen = 0;
        uint8_t *coalesce = (uint8_t *)heap_caps_malloc(128 * 1024, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        size_t coalesceLen = 0;
        const size_t coalesceCap = coalesce != nullptr ? (128 * 1024) : 0;

        auto consumeWindowPrefix = [&](size_t n) {
            if (n >= windowLen) {
                windowLen = 0;
                return;
            }
            memmove(window, window + n, windowLen - n);
            windowLen -= n;
        };

        auto flushCoalesce = [&]() -> bool {
            if (coalesceLen == 0) {
                return true;
            }
            const bool ok = FIRMWARE_OTA.writeStaging(coalesce, coalesceLen);
            coalesceLen = 0;
            return ok;
        };

        auto emitBody = [&](const uint8_t *data, size_t len) -> bool {
            if (len == 0) {
                return true;
            }
            if (coalesce == nullptr) {
                return FIRMWARE_OTA.writeStaging(data, len);
            }
            size_t offset = 0;
            while (offset < len) {
                const size_t space = coalesceCap - coalesceLen;
                const size_t n = (len - offset) < space ? (len - offset) : space;
                memcpy(coalesce + coalesceLen, data + offset, n);
                coalesceLen += n;
                offset += n;
                if (coalesceLen >= coalesceCap && !flushCoalesce()) {
                    return false;
                }
            }
            return true;
        };

        while (received < total && !otaFailed) {
            const size_t space = kWindowCap - windowLen;
            const size_t remaining = total - received;
            const size_t want = space < remaining ? space : remaining;
            if (want == 0) {
                if (phase != Phase::WriteBody && windowLen > 1024) {
                    consumeWindowPrefix(windowLen - 512);
                    continue;
                }
                otaFailed = true;
                break;
            }
            const int got = httpd_req_recv(request, window + windowLen, want);
            if (got <= 0) {
                otaFailed = true;
                break;
            }
            windowLen += (size_t)got;
            received += (size_t)got;

            if (phase == Phase::SeekPart) {
                bool found = false;
                for (size_t i = 0; i + 14 < windowLen; i++) {
                    if (memcmp(window + i, "name=\"firmware\"", 15) == 0) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    if (windowLen > 512) {
                        consumeWindowPrefix(windowLen - 256);
                    }
                    continue;
                }
                phase = Phase::SeekBody;
            }
            if (phase == Phase::SeekBody) {
                char *blank = nullptr;
                for (size_t i = 0; i + 3 < windowLen; i++) {
                    if (window[i] == '\r' && window[i + 1] == '\n' && window[i + 2] == '\r'
                        && window[i + 3] == '\n') {
                        blank = window + i;
                        break;
                    }
                }
                if (blank == nullptr) {
                    continue;
                }
                consumeWindowPrefix((size_t)(blank - window) + 4);
                phase = Phase::WriteBody;
            }
            if (phase == Phase::WriteBody) {
                const size_t keepTail = dashLen;
                while (windowLen > keepTail) {
                    const size_t emit = windowLen - keepTail;
                    if (!emitBody((const uint8_t *)window, emit)) {
                        otaFailed = true;
                        break;
                    }
                    consumeWindowPrefix(emit);
                }
            }
        }

        if (!otaFailed && phase == Phase::WriteBody && windowLen > 0) {
            size_t bodyLen = windowLen;
            for (size_t i = 0; i + dashLen <= windowLen; i++) {
                if (memcmp(window + i, dashBoundary, dashLen) == 0) {
                    bodyLen = i;
                    break;
                }
            }
            if (bodyLen > 0 && !emitBody((const uint8_t *)window, bodyLen)) {
                otaFailed = true;
            }
        }
        if (!otaFailed && !flushCoalesce()) {
            otaFailed = true;
        }
        free(coalesce);
        free(window);
    }

    if (!otaFailed && !FIRMWARE_OTA.finishStaging()) {
        otaFailed = true;
    }

    const FirmwareOta::Phase otaPhase = FIRMWARE_OTA.phase();
    const bool stagingAccepted = otaPhase == FirmwareOta::Phase::Preparing
        || otaPhase == FirmwareOta::Phase::Slave
        || otaPhase == FirmwareOta::Phase::VerifyingSlave
        || otaPhase == FirmwareOta::Phase::Host
        || otaPhase == FirmwareOta::Phase::Rebooting
        || otaPhase == FirmwareOta::Phase::Done
        || otaPhase == FirmwareOta::Phase::HostedC6;

    if (otaFailed || !stagingAccepted) {
        String errorMessage = "Upload failed";
        if (FIRMWARE_OTA.phase() == FirmwareOta::Phase::Failed) {
            errorMessage = FIRMWARE_OTA.statusJson();
        }
        LOGGER.error("HTTP firmware staging failed");
        FIRMWARE_OTA.abortStaging();
        return sendText(request, "500 Internal Server Error", "text/plain", errorMessage.c_str());
    }

    return sendText(request, "200 OK", "text/plain", "Firmware stored. Applying present images.");
}

#endif
