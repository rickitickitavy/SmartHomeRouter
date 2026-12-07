#include "Defines.h"
#include "FirmwareOta.h"
#include "idf_compat/FsMount.h"

#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char *kLogTag = "slave_idf";
static const char *kPartitionLabel = "spiffs";
static const char *kMacNoBufferNeedle = "No buffer, handle it in the next iteration";
static constexpr int kMacNoBufferBurstHits = 24;
static constexpr int64_t kMacNoBufferBurstGapUs = 2000000LL;
static constexpr int64_t kMacNoBufferGraceUs = 60000000LL;

// Slave service entry points (idf_slave/SlaveRuntime.cpp).
extern void setup(void);
extern void loop(void);
extern void slaveRestartUnlessFirmwareApplying(void);

static vprintf_like_t previousLogVprintf = nullptr;
static int macNoBufferBurstCount = 0;
static int64_t macNoBufferLastHitUs = 0;

static int slaveMacNoBufferLogHook(const char *format, va_list args) {
    // IDF 5.5.5 (this C6 build: CONFIG_LOG_VERSION=1): esp_log_va in
    // framework-espidf/components/log/src/log.c passes the LOG_FORMAT-expanded
    // printf format string (not a fully rendered line) as the first argument to
    // the esp_log_set_vprintf hook. The stable ZB_ESP_MAC sentence is therefore
    // matched in `format` (also works if a future path embeds it only after
    // formatting — strstr on format covers the literal message text).
    if (format != nullptr && strstr(format, kMacNoBufferNeedle) != nullptr) {
        if (FIRMWARE_OTA.isApplyingImage()) {
            macNoBufferBurstCount = 0;
            macNoBufferLastHitUs = 0;
        } else {
            const int64_t nowUs = esp_timer_get_time();
            // Ignore MAC buffer storms during the first minute after boot — host
            // registry push + status-read catch-up routinely exhausts the pool.
            if (nowUs >= kMacNoBufferGraceUs) {
                if (macNoBufferLastHitUs == 0
                    || (nowUs - macNoBufferLastHitUs) >= kMacNoBufferBurstGapUs) {
                    macNoBufferBurstCount = 1;
                } else {
                    macNoBufferBurstCount++;
                }
                macNoBufferLastHitUs = nowUs;
                if (macNoBufferBurstCount >= kMacNoBufferBurstHits) {
                    macNoBufferBurstCount = 0;
                    macNoBufferLastHitUs = 0;
                    slaveRestartUnlessFirmwareApplying();
                }
            }
        }
    }
    if (previousLogVprintf != nullptr) {
        return previousLogVprintf(format, args);
    }
    return vprintf(format, args);
}

static bool slaveFsMount(void) {
    esp_vfs_littlefs_conf_t conf = {};
    conf.base_path = HOST_FS_MOUNT_POINT;
    conf.partition_label = kPartitionLabel;
    conf.format_if_mount_failed = true;
    conf.dont_mount = false;
    const esp_err_t err = esp_vfs_littlefs_register(&conf);
    if (err != ESP_OK) {
        ESP_LOGE(
            kLogTag,
            "LittleFS mount at %s failed: %s",
            HOST_FS_MOUNT_POINT,
            esp_err_to_name(err)
        );
        return false;
    }
    ESP_LOGI(kLogTag, "LittleFS mounted at %s", HOST_FS_MOUNT_POINT);
    return true;
}

static void slaveNvsInit(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(kLogTag, "NVS erase after init err=%s", esp_err_to_name(err));
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    if (err != ESP_OK) {
        ESP_LOGE(kLogTag, "nvs_flash_init failed: %s", esp_err_to_name(err));
        return;
    }
    ESP_LOGI(kLogTag, "NVS ready");
}

extern "C" void app_main(void) {
    previousLogVprintf = esp_log_set_vprintf(slaveMacNoBufferLogHook);
    ESP_LOGI(kLogTag, "ESP-IDF slave bring-up %s", FIRMWARE_VERSION);
    slaveNvsInit();
    if (!slaveFsMount()) {
        ESP_LOGE(kLogTag, "Continuing without LittleFS; stores may fail");
    }
    setup();
    while (true) {
        loop();
    }
}
