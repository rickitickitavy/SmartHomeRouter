#include "HostProductApi.h"

#if defined(BOARD_ROLE_HOST)

#include "FirmwareOta.h"
#include "HostAuth.h"
#include "Logger.h"
#include "UserStore.h"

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

    // Scan for the firmware part header, then stream body bytes until closing boundary.
    char dashBoundary[80];
    snprintf(dashBoundary, sizeof(dashBoundary), "--%s", boundary);
    const size_t dashLen = strlen(dashBoundary);

    enum class Phase : uint8_t { SeekPart, SeekBody, WriteBody };
    Phase phase = Phase::SeekPart;
    bool otaFailed = false;
    size_t received = 0;
    char window[1024];
    size_t windowLen = 0;

    auto consumeWindowPrefix = [&](size_t n) {
        if (n >= windowLen) {
            windowLen = 0;
            return;
        }
        memmove(window, window + n, windowLen - n);
        windowLen -= n;
    };

    while (received < total && !otaFailed) {
        const size_t space = sizeof(window) - windowLen;
        const size_t remaining = total - received;
        const size_t want = space < remaining ? space : remaining;
        if (want == 0) {
            // Window full while still seeking — shift left if possible.
            if (phase != Phase::WriteBody) {
                if (windowLen > 512) {
                    consumeWindowPrefix(windowLen - 256);
                    continue;
                }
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
            // Look for name="firmware"
            char *namePos = nullptr;
            for (size_t i = 0; i + 14 < windowLen; i++) {
                if (memcmp(window + i, "name=\"firmware\"", 15) == 0) {
                    namePos = window + i;
                    break;
                }
            }
            if (namePos == nullptr) {
                if (windowLen > 256) {
                    consumeWindowPrefix(windowLen - 128);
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
            const size_t skip = (size_t)(blank - window) + 4;
            consumeWindowPrefix(skip);
            phase = Phase::WriteBody;
        }
        if (phase == Phase::WriteBody) {
            // Keep a tail long enough to detect \r\n--boundary
            const size_t keepTail = dashLen + 4;
            while (windowLen > keepTail) {
                const size_t emit = windowLen - keepTail;
                if (!FIRMWARE_OTA.writeStaging((const uint8_t *)window, emit)) {
                    otaFailed = true;
                    break;
                }
                consumeWindowPrefix(emit);
            }
        }
    }

    if (!otaFailed && phase == Phase::WriteBody && windowLen > 0) {
        // Strip trailing \r\n--boundary...
        size_t bodyLen = windowLen;
        for (size_t i = 0; i + dashLen <= windowLen; i++) {
            if (memcmp(window + i, dashBoundary, dashLen) == 0) {
                bodyLen = i;
                if (bodyLen >= 2 && window[bodyLen - 2] == '\r' && window[bodyLen - 1] == '\n') {
                    bodyLen -= 2;
                }
                break;
            }
        }
        if (bodyLen > 0 && !FIRMWARE_OTA.writeStaging((const uint8_t *)window, bodyLen)) {
            otaFailed = true;
        }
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
