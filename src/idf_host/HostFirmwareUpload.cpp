#include "HostProductApi.h"

#if defined(BOARD_ROLE_HOST)

#include "FirmwareOta.h"
#include "HostAuth.h"
#include "Logger.h"
#include "StatusRgb.h"
#include "UserStore.h"

#include "esp_heap_caps.h"
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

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

// FROZEN (lab 2026-12-07): stream recv → writeStaging like Arduino handleOtaUpload.
// Do NOT restore PSRAM-full-body absorb (gauge filled too fast). See
// .cursor/rules/firmware-upload-xhr-progress.mdc — NEVER change without named approve.
// Async worker so other GETs can run; LED3 held for the whole body.
static volatile bool s_firmwareUploadTaskActive = false;

static esp_err_t firmwareUploadHandleBody(httpd_req_t *request) {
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

    constexpr size_t kWindowCap = 4 * 1024;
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

    auto consumeWindowPrefix = [&](size_t n) {
        if (n >= windowLen) {
            windowLen = 0;
            return;
        }
        memmove(window, window + n, windowLen - n);
        windowLen -= n;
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
        FIRMWARE_OTA.noteHttpBodyReceived((uint32_t)received);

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
                if (!FIRMWARE_OTA.writeStaging((const uint8_t *)window, emit)) {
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
        if (bodyLen > 0 && !FIRMWARE_OTA.writeStaging((const uint8_t *)window, bodyLen)) {
            otaFailed = true;
        }
    }
    free(window);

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

static void firmwareUploadTask(void *arg) {
    httpd_req_t *request = static_cast<httpd_req_t *>(arg);
    // ledWrappedUriHandler ends when the sync handoff returns; hold LED3 for the
    // whole async recv/stage (Arduino middleware held until response finished).
    STATUS_RGB.beginWebRequest();
    (void)firmwareUploadHandleBody(request);
    STATUS_RGB.endWebRequest();
    httpd_req_async_handler_complete(request);
    s_firmwareUploadTaskActive = false;
    vTaskDelete(nullptr);
}

esp_err_t hostProductHandleFirmwareUploadPost(httpd_req_t *request) {
    if (!sessionIsAdmin(request)) {
        return sendText(request, "401 Unauthorized", "text/plain", "Unauthorized");
    }
    if (s_firmwareUploadTaskActive || FIRMWARE_OTA.busy()) {
        return sendText(request, "409 Conflict", "text/plain", "Firmware update already in progress");
    }

    httpd_req_t *asyncRequest = nullptr;
    const esp_err_t beginErr = httpd_req_async_handler_begin(request, &asyncRequest);
    if (beginErr != ESP_OK || asyncRequest == nullptr) {
        return sendText(
            request,
            "500 Internal Server Error",
            "text/plain",
            "Firmware upload async start failed"
        );
    }

    s_firmwareUploadTaskActive = true;
    const BaseType_t created = xTaskCreate(
        firmwareUploadTask,
        "fwUpload",
        12288,
        asyncRequest,
        5,
        nullptr
    );
    if (created != pdPASS) {
        s_firmwareUploadTaskActive = false;
        httpd_req_async_handler_complete(asyncRequest);
        return sendText(
            request,
            "500 Internal Server Error",
            "text/plain",
            "Firmware upload task create failed"
        );
    }
    // Sync handler returns without responding; the async task owns the socket.
    return ESP_OK;
}

#endif
