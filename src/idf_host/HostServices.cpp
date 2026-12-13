#include "HostServices.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "GlobalSettings.h"
#include "HostFs.h"
#include "HostHttpServer.h"
#include "HostInterconnectMain.h"
#include "HostMqttProduct.h"
#include "HostProductApi.h"
#include "HostSmtp.h"
#include "FirmwareOta.h"
#include "InterChipHost.h"
#include "RouterInterconnect.h"
#include "StatusRgb.h"

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "mbedtls/gcm.h"
#include "SettingsManager.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

static const char *kLogTag = "host_svc";

static constexpr uint16_t kDefaultLowMemKb = 16;
static constexpr int kSmtpQueueMax = EMAIL_SEND_QUEUE_MAX;
static constexpr size_t kIcNonceLen = 12;
static constexpr size_t kIcTagLen = 16;
static constexpr size_t kIcHeaderLen = 1 + 1 + 2 + kIcNonceLen;
static constexpr uint32_t kPairWaitMs = INTERCONNECT_PAIR_WAIT_SEC * 1000UL;

static uint16_t s_lowMemThresholdKb = kDefaultLowMemKb;
static bool s_failsafeLatched = false;
static bool s_psramAllocFailed = false;


struct SmtpJob {
    char receivers[192];
    char subject[96];
    char body[256];
    uint8_t jpegCount;
    uint8_t *jpegData[AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX];
    size_t jpegSize[AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX];
};
static QueueHandle_t s_smtpQueue = nullptr;
static TaskHandle_t s_smtpTask = nullptr;
static SemaphoreHandle_t s_smtpMutex = nullptr;
static portMUX_TYPE s_smtpWorkerMux = portMUX_INITIALIZER_UNLOCKED;
static uint32_t s_smtpEmailsSent = 0;
static bool s_smtpAccountChecked = false;
static bool s_smtpAccountOk = false;
static uint32_t s_smtpAccountCheckMs = 0;
static uint8_t s_smtpDepth = 0;
static bool s_smtpConfigured = false;

static bool s_pairingWaitActive = false;
static uint32_t s_pairingWaitDeadlineMs = 0;
static uint64_t s_icNonceCounter = 1;

static uint32_t nowMs(void) {
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void *hostPsramAlloc(size_t bytes) {
    s_psramAllocFailed = false;
    void *pointer = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (pointer == nullptr) {
        s_psramAllocFailed = true;
    }
    return pointer;
}

void hostPsramFree(void *pointer) {
    free(pointer);
}

bool hostPsramAllocFailedRecently(void) {
    return s_psramAllocFailed;
}

void hostLogJsonAllocOom(const char *where) {
    const size_t freeInternal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const size_t freeSpiram = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
    const size_t largestSpiram = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM);
    ESP_LOGE(
        kLogTag,
        "JSON OOM where=%s freeInternal=%u freeSPIRAM=%u largestSPIRAM=%u failsafeLatched=%d",
        where != nullptr ? where : "?",
        (unsigned)freeInternal,
        (unsigned)freeSpiram,
        (unsigned)largestSpiram,
        s_failsafeLatched ? 1 : 0
    );
}

void hostFailsafeSetThresholdKb(uint16_t thresholdKb) {
    if (thresholdKb < 10) {
        thresholdKb = 10;
    }
    if (thresholdKb > 32) {
        thresholdKb = 32;
    }
    s_lowMemThresholdKb = thresholdKb;
}

void hostFailsafeCheck(void) {
    if (s_failsafeLatched) {
        return;
    }
    const size_t freeInternal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    const size_t thresholdBytes = (size_t)s_lowMemThresholdKb * 1024u;
    if (freeInternal > thresholdBytes) {
        return;
    }
    s_failsafeLatched = true;
    ESP_LOGE(
        kLogTag,
        "Low-memory fail-safe: freeInternal=%u thresholdKb=%u",
        (unsigned)freeInternal,
        (unsigned)s_lowMemThresholdKb
    );
    hostHttpEnd();
    char markerPath[96];
    if (hostFsResolvePath("/history_failsafe_marker", markerPath, sizeof(markerPath))) {
        FILE *marker = fopen(markerPath, "w");
        if (marker != nullptr) {
            fputs("snapshot-attempted\n", marker);
            fclose(marker);
        }
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
}

bool hostMqttClientEnabled(void) {
    return hostMqttProductClientEnabled();
}

bool hostMqttBrokerEnabled(void) {
    return hostMqttProductBrokerEnabled();
}

bool hostMqttClientConnected(void) {
    return hostMqttProductClientConnected();
}

static bool smokeOneStore(const char *path, const char *payload) {
    char resolved[192];
    if (!hostFsResolvePath(path, resolved, sizeof(resolved))) {
        ESP_LOGW(kLogTag, "store smoke path resolve failed: %s", path);
        return false;
    }
    FILE *out = fopen(resolved, "w");
    if (out == nullptr) {
        ESP_LOGW(kLogTag, "store smoke write failed: %s -> %s", path, resolved);
        return false;
    }
    fputs(payload, out);
    fclose(out);
    FILE *in = fopen(resolved, "r");
    if (in == nullptr) {
        return false;
    }
    char buffer[128] = {};
    if (fgets(buffer, sizeof(buffer), in) == nullptr) {
        fclose(in);
        return false;
    }
    fclose(in);
    return strncmp(buffer, payload, strlen(payload)) == 0;
}

bool hostStoresSmoke(void) {
    // Probe a disposable path only — never overwrite product JSON (devices/consoles/…).
    const bool ok = smokeOneStore("/idf_store_smoke.txt", "ok");
    ESP_LOGI(kLogTag, "Store path smoke %s", ok ? "ok" : "FAILED");
    return ok;
}

static void freeSmtpJobJpegs(SmtpJob *job) {
    if (job == nullptr) {
        return;
    }
    for (int i = 0; i < job->jpegCount; ++i) {
        if (job->jpegData[i] != nullptr) {
            hostPsramFree(job->jpegData[i]);
            job->jpegData[i] = nullptr;
        }
    }
    job->jpegCount = 0;
}

static void smtpWorkerTask(void * /*arg*/) {
    while (true) {
        SmtpJob job = {};
        if (xQueueReceive(s_smtpQueue, &job, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        if (xSemaphoreTake(s_smtpMutex, portMAX_DELAY) == pdTRUE) {
            const EmailSettings *email = hostProductEmailSettings();
            if (email != nullptr) {
                if (hostSmtpSendConfigured(
                        *email,
                        job.receivers,
                        job.subject,
                        job.body,
                        job.jpegData,
                        job.jpegSize,
                        job.jpegCount
                    )) {
                    s_smtpEmailsSent++;
                }
            } else {
                ESP_LOGW(kLogTag, "SMTP worker: email settings unavailable");
            }
            freeSmtpJobJpegs(&job);
            if (s_smtpDepth > 0) {
                s_smtpDepth--;
            }
            xSemaphoreGive(s_smtpMutex);
        } else {
            freeSmtpJobJpegs(&job);
        }
    }
}

static bool ensureSmtpWorker(void) {
    if (s_smtpMutex == nullptr) {
        s_smtpMutex = xSemaphoreCreateMutex();
    }
    if (s_smtpQueue == nullptr) {
        s_smtpQueue = xQueueCreate(kSmtpQueueMax, sizeof(SmtpJob));
    }
    portENTER_CRITICAL(&s_smtpWorkerMux);
    if (s_smtpTask != nullptr) {
        portEXIT_CRITICAL(&s_smtpWorkerMux);
        return true;
    }
    portEXIT_CRITICAL(&s_smtpWorkerMux);
    if (s_smtpQueue == nullptr || s_smtpMutex == nullptr) {
        return false;
    }
    // Lazy CPU1 worker, priority below hostSvc(5); matches former emailSmtp@CPU1.
    TaskHandle_t created = nullptr;
    const BaseType_t ok = xTaskCreatePinnedToCore(
        smtpWorkerTask,
        "smtpWrk",
        8192,
        nullptr,
        0,
        &created,
        1
    );
    if (ok != pdPASS || created == nullptr) {
        return false;
    }
    portENTER_CRITICAL(&s_smtpWorkerMux);
    if (s_smtpTask != nullptr) {
        portEXIT_CRITICAL(&s_smtpWorkerMux);
        vTaskDelete(created);
        return true;
    }
    s_smtpTask = created;
    portEXIT_CRITICAL(&s_smtpWorkerMux);
    return true;
}

static void loadSmtpConfig(void) {
    const EmailSettings *email = hostProductEmailSettings();
    if (email != nullptr) {
        s_smtpConfigured = SettingsManager::isEmailConfigured(*email);
        if (s_smtpConfigured) {
            return;
        }
    }
    // Optional bring-up override: /email.txt host line.
    char emailPath[96];
    FILE *file = nullptr;
    if (hostFsResolvePath("/email.txt", emailPath, sizeof(emailPath))) {
        file = fopen(emailPath, "r");
    }
    if (file == nullptr) {
        s_smtpConfigured = false;
        return;
    }
    char host[96] = {};
    if (fgets(host, sizeof(host), file) != nullptr) {
        host[strcspn(host, "\r\n")] = '\0';
        s_smtpConfigured = host[0] != '\0';
    }
    fclose(file);
}

bool hostSmtpIsConfigured(void) {
    loadSmtpConfig();
    return s_smtpConfigured;
}

bool hostSmtpEnqueueTo(
    const char *receivers,
    const char *subject,
    const char *body,
    const HostSmtpJpegPart *jpegParts,
    int jpegCount
) {
    if (!hostSmtpIsConfigured()) {
        ESP_LOGW(kLogTag, "SMTP not configured; reject enqueue");
        return false;
    }
    if (jpegCount < 0 || jpegCount > AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX) {
        return false;
    }
    if (!ensureSmtpWorker() || s_smtpQueue == nullptr) {
        return false;
    }
    if (s_smtpDepth >= kSmtpQueueMax) {
        ESP_LOGW(kLogTag, "SMTP queue full; reject");
        return false;
    }
    SmtpJob job = {};
    strncpy(job.receivers, receivers != nullptr ? receivers : "", sizeof(job.receivers) - 1);
    strncpy(job.subject, subject != nullptr ? subject : "", sizeof(job.subject) - 1);
    strncpy(job.body, body != nullptr ? body : "", sizeof(job.body) - 1);
    job.jpegCount = (uint8_t)jpegCount;
    for (int i = 0; i < jpegCount; ++i) {
        job.jpegData[i] = jpegParts[i].data;
        job.jpegSize[i] = jpegParts[i].size;
    }
    if (xQueueSend(s_smtpQueue, &job, 0) != pdTRUE) {
        return false;
    }
    s_smtpDepth++;
    return true;
}

bool hostSmtpEnqueue(
    const char *subject,
    const char *body,
    const HostSmtpJpegPart *jpegParts,
    int jpegCount
) {
    return hostSmtpEnqueueTo(nullptr, subject, body, jpegParts, jpegCount);
}

bool hostSmtpRequestAccountCheck(void) {
    const EmailSettings *email = hostProductEmailSettings();
    if (email == nullptr || !SettingsManager::isEmailConfigured(*email)) {
        return false;
    }
    if (!ensureSmtpWorker()) {
        return false;
    }
    char error[128] = {};
    // Run check under SMTP mutex from caller task would block HTTP; enqueue empty job? Use direct
    // mutex take with short timeout from worker-like path: check synchronously only when idle.
    if (s_smtpMutex == nullptr) {
        return false;
    }
    if (xSemaphoreTake(s_smtpMutex, pdMS_TO_TICKS(10)) != pdTRUE) {
        return false;
    }
    const bool ok = hostSmtpAccountCheck(*email, error, sizeof(error));
    s_smtpAccountChecked = true;
    s_smtpAccountOk = ok;
    s_smtpAccountCheckMs = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    xSemaphoreGive(s_smtpMutex);
    return ok;
}

const char *hostSmtpAccountStatusText(void) {
    if (!hostSmtpIsConfigured()) {
        return "not configured";
    }
    if (!s_smtpAccountChecked) {
        return "configured";
    }
    return s_smtpAccountOk ? "configured" : "configured/fails";
}

bool hostSmtpHasAccountCheckResult(void) {
    return s_smtpAccountChecked;
}

uint32_t hostSmtpSecondsSinceLastCheck(void) {
    if (!s_smtpAccountChecked) {
        return 0;
    }
    const uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    return (now - s_smtpAccountCheckMs) / 1000u;
}

uint32_t hostSmtpEmailsSent(void) {
    return s_smtpEmailsSent;
}

uint8_t hostSmtpQueueDepth(void) {
    return s_smtpDepth;
}

bool hostOtaApplyHostImage(const char *path) {
    if (path == nullptr || path[0] == '\0') {
        return false;
    }
    FILE *file = fopen(path, "rb");
    if (file == nullptr) {
        ESP_LOGE(kLogTag, "Host OTA open failed: %s", path);
        return false;
    }
    const esp_partition_t *updatePartition = esp_ota_get_next_update_partition(nullptr);
    if (updatePartition == nullptr) {
        fclose(file);
        ESP_LOGE(kLogTag, "No OTA update partition");
        return false;
    }
    esp_ota_handle_t handle = 0;
    esp_err_t err = esp_ota_begin(updatePartition, OTA_WITH_SEQUENTIAL_WRITES, &handle);
    if (err != ESP_OK) {
        fclose(file);
        ESP_LOGE(kLogTag, "esp_ota_begin: %s", esp_err_to_name(err));
        return false;
    }
    char *chunk = static_cast<char *>(hostPsramAlloc(4096));
    if (chunk == nullptr) {
        chunk = static_cast<char *>(malloc(4096));
    }
    if (chunk == nullptr) {
        esp_ota_abort(handle);
        fclose(file);
        return false;
    }
    size_t readBytes = 0;
    while ((readBytes = fread(chunk, 1, 4096, file)) > 0) {
        err = esp_ota_write(handle, chunk, readBytes);
        if (err != ESP_OK) {
            ESP_LOGE(kLogTag, "esp_ota_write: %s", esp_err_to_name(err));
            hostPsramFree(chunk);
            esp_ota_abort(handle);
            fclose(file);
            return false;
        }
    }
    hostPsramFree(chunk);
    fclose(file);
    err = esp_ota_end(handle);
    if (err != ESP_OK) {
        ESP_LOGE(kLogTag, "esp_ota_end: %s", esp_err_to_name(err));
        return false;
    }
    err = esp_ota_set_boot_partition(updatePartition);
    if (err != ESP_OK) {
        ESP_LOGE(kLogTag, "esp_ota_set_boot_partition: %s", esp_err_to_name(err));
        return false;
    }
    ESP_LOGI(kLogTag, "Host OTA image staged from %s; reboot to apply", path);
    return true;
}

bool hostOtaHostedC6Needed(const char *packageVersion, const char *runningVersion, bool runningReadable) {
    if (packageVersion == nullptr || packageVersion[0] == '\0') {
        return false;
    }
    if (!runningReadable) {
        return true;
    }
    if (runningVersion == nullptr) {
        return true;
    }
    return strcmp(packageVersion, runningVersion) != 0;
}

bool hostSpiTryEnqueue(uint8_t cmd, const uint8_t *payload, uint16_t length) {
    return INTER_CHIP_HOST.tryEnqueue(cmd, payload, length);
}

bool hostSpiIsLinkHealthy(void) {
    return INTER_CHIP_HOST.isLinkHealthy();
}

bool hostSpiIsOutboundIdle(void) {
    return INTER_CHIP_HOST.isOutboundIdle();
}

bool hostSpiOtaIsActive(void) {
    return FIRMWARE_OTA.isUpdatingSlave() || FIRMWARE_OTA.isVerifyingSlave();
}

bool hostSpiOtaBegin(uint32_t /*imageSize*/) {
    return false;
}

bool hostSpiOtaChunk(const uint8_t * /*data*/, uint16_t /*length*/) {
    return false;
}

bool hostSpiOtaEnd(bool /*emptyLastFrame*/) {
    return false;
}

static void u16Be(uint8_t *out, uint16_t value) {
    out[0] = (uint8_t)((value >> 8) & 0xFF);
    out[1] = (uint8_t)(value & 0xFF);
}

static uint16_t u16FromBe(const uint8_t *in) {
    return (uint16_t)(((uint16_t)in[0] << 8) | in[1]);
}

bool hostInterconnectAeadSeal(
    const uint8_t secret[INTERCONNECT_SECRET_LEN],
    const uint8_t peerMac[6],
    uint8_t type,
    const uint8_t *payload,
    uint16_t payloadLen,
    uint8_t *outFrame,
    size_t outMax,
    size_t *outLen
) {
    if (secret == nullptr || peerMac == nullptr || outFrame == nullptr || outLen == nullptr) {
        return false;
    }
    if (payloadLen > INTERCONNECT_AEAD_MAX_PAYLOAD) {
        return false;
    }
    if (payloadLen > 0 && payload == nullptr) {
        return false;
    }
    const size_t need = kIcHeaderLen + payloadLen + kIcTagLen;
    if (outMax < need) {
        return false;
    }
    uint8_t nonce[kIcNonceLen];
    uint64_t counter = s_icNonceCounter++;
    memset(nonce, 0, sizeof(nonce));
    memcpy(nonce, &counter, sizeof(counter));
    esp_fill_random(nonce + 8, 4);

    outFrame[0] = INTERCONNECT_PROTOCOL_VERSION;
    outFrame[1] = type;
    u16Be(outFrame + 2, payloadLen);
    memcpy(outFrame + 4, nonce, kIcNonceLen);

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
    uint8_t *cipher = outFrame + kIcHeaderLen;
    uint8_t *tag = cipher + payloadLen;
    rc = mbedtls_gcm_crypt_and_tag(
        &gcm,
        MBEDTLS_GCM_ENCRYPT,
        payloadLen,
        nonce,
        kIcNonceLen,
        aad,
        sizeof(aad),
        payload == nullptr ? (const uint8_t *)"" : payload,
        cipher,
        kIcTagLen,
        tag
    );
    mbedtls_gcm_free(&gcm);
    if (rc != 0) {
        return false;
    }
    *outLen = need;
    return true;
}

bool hostInterconnectAeadOpen(
    const uint8_t secret[INTERCONNECT_SECRET_LEN],
    const uint8_t peerMac[6],
    const uint8_t *frame,
    size_t frameLen,
    uint8_t *typeOut,
    uint8_t *payloadOut,
    uint16_t payloadMax,
    uint16_t *payloadLenOut
) {
    if (secret == nullptr || peerMac == nullptr || frame == nullptr || typeOut == nullptr
        || payloadLenOut == nullptr) {
        return false;
    }
    if (frameLen < kIcHeaderLen + kIcTagLen) {
        return false;
    }
    if (frame[0] != INTERCONNECT_PROTOCOL_VERSION) {
        return false;
    }
    const uint16_t payloadLen = u16FromBe(frame + 2);
    if (payloadLen > INTERCONNECT_AEAD_MAX_PAYLOAD || payloadLen > payloadMax) {
        return false;
    }
    if (frameLen < kIcHeaderLen + payloadLen + kIcTagLen) {
        return false;
    }
    const uint8_t *nonce = frame + 4;
    const uint8_t *cipher = frame + kIcHeaderLen;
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
        kIcNonceLen,
        aad,
        sizeof(aad),
        tag,
        kIcTagLen,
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

bool hostInterconnectPairingWaitActive(void) {
    return s_pairingWaitActive;
}

uint32_t hostInterconnectPairingWaitRemainingMs(void) {
    if (!s_pairingWaitActive) {
        return 0;
    }
    const int32_t remaining = (int32_t)(s_pairingWaitDeadlineMs - nowMs());
    return remaining > 0 ? (uint32_t)remaining : 0;
}

void hostInterconnectCancelPairingWait(void) {
    s_pairingWaitActive = false;
    s_pairingWaitDeadlineMs = 0;
    RouterInterconnect *router = hostInterconnectMainRouter();
    if (router != nullptr) {
        router->cancelPairingWait();
    }
}

bool hostInterconnectIsListening(void) {
    RouterInterconnect *router = hostInterconnectMainRouter();
    return router != nullptr && router->store() != nullptr;
}

bool hostInterconnectStartPairingWait(void) {
    RouterInterconnect *router = hostInterconnectMainRouter();
    if (router != nullptr && router->startPairingWait()) {
        s_pairingWaitActive = true;
        s_pairingWaitDeadlineMs = nowMs() + kPairWaitMs;
        return true;
    }
    s_pairingWaitActive = true;
    s_pairingWaitDeadlineMs = nowMs() + kPairWaitMs;
    ESP_LOGI(kLogTag, "Interconnect pairing wait started (%u s)", (unsigned)INTERCONNECT_PAIR_WAIT_SEC);
    return true;
}

void hostServicesBegin(void) {
    loadSmtpConfig();
    // SMTP worker is lazy — created on first successful enqueue when configured.
    if (s_smtpMutex == nullptr) {
        s_smtpMutex = xSemaphoreCreateMutex();
    }
    if (s_smtpQueue == nullptr) {
        s_smtpQueue = xQueueCreate(kSmtpQueueMax, sizeof(SmtpJob));
    }
    hostMqttProductBegin();
    // SPI master: InterChipHost only. Interconnect: RouterInterconnect.
    ESP_LOGI(kLogTag, "Host services started");
}

void hostServicesUpdate(void) {
    hostFailsafeCheck();
    hostMqttProductTick();
    RouterInterconnect *router = hostInterconnectMainRouter();
    if (router != nullptr) {
        router->loop();
        if (s_pairingWaitActive && !router->pairingWaitActive()) {
            s_pairingWaitActive = false;
            STATUS_RGB.setInterconnectPairingBlink(false);
        }
    } else if (s_pairingWaitActive && (int32_t)(nowMs() - s_pairingWaitDeadlineMs) >= 0) {
        s_pairingWaitActive = false;
        STATUS_RGB.setInterconnectPairingBlink(false);
    }
    hostInterconnectMainPumpPending();
}

#endif
