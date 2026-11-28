#pragma once

#include "FS.h"
#include "pins.h"

#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "esp_log.h"
#include "esp_vfs_fat.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdmmc_cmd.h"
#if defined(BOARD_HOST_P4)
#include "sd_pwr_ctrl.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#endif

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef SDMMC_FREQ_DEFAULT
#define SDMMC_FREQ_DEFAULT 20000
#endif

// P4 onboard MicroSD via ESP-IDF SDMMC (Arduino SD_MMC API surface).
// Must use SDMMC slot 0 — slot 1 is owned by ESP-Hosted Wi-Fi SDIO.
class SdMmcFS : public FS {
public:
    using FS::remove;

    bool setPins(int clk, int cmd, int d0, int d1 = -1, int d2 = -1, int d3 = -1) {
        pinClk = clk;
        pinCmd = cmd;
        pinD0 = d0;
        pinD1 = d1;
        pinD2 = d2;
        pinD3 = d3;
        return true;
    }

    bool begin(
        const char *mountpoint = "/sdcard",
        bool mode1bit = false,
        bool formatIfFailed = false,
        int frequency = SDMMC_FREQ_DEFAULT
    ) {
        if (mounted) {
            return true;
        }
        if (mountpoint == nullptr || mountpoint[0] == '\0') {
            return false;
        }
        strncpy(mountPoint, mountpoint, sizeof(mountPoint) - 1);
        mountPoint[sizeof(mountPoint) - 1] = '\0';

        sdmmc_host_t host = SDMMC_HOST_DEFAULT();
        // Slot 1 is ESP-Hosted; MicroSD is on slot 0 IOMUX (GPIO 43/44/39–42).
        host.slot = SDMMC_HOST_SLOT_0;
        if (mode1bit) {
            host.flags = SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_DEINIT_ARG;
        } else {
            host.flags = SDMMC_HOST_FLAG_4BIT | SDMMC_HOST_FLAG_1BIT | SDMMC_HOST_FLAG_DEINIT_ARG;
        }
        host.max_freq_khz = frequency > 0 ? frequency : SDMMC_FREQ_DEFAULT;

#if defined(BOARD_HOST_P4)
        // GPIO45 (card power) and SD IOMUX pins 39–44 live on VO4. Enable LDO
        // at 3.3 V BEFORE toggling the power FET — otherwise the GPIO45 write
        // is a no-op on unpowered pads and the card never sees VDD (OCR timeout).
        sd_pwr_ctrl_handle_t pwrHandle = nullptr;
        {
            sd_pwr_ctrl_ldo_config_t ldoConfig = {};
            ldoConfig.ldo_chan_id = 4;  // BOARD_SDMMC_POWER_CHANNEL / VO4
            const esp_err_t ldoErr = sd_pwr_ctrl_new_on_chip_ldo(&ldoConfig, &pwrHandle);
            if (ldoErr != ESP_OK) {
                ESP_LOGW("sd_mmc", "on-chip LDO create failed: %s", esp_err_to_name(ldoErr));
                pwrHandle = nullptr;
            } else {
                const esp_err_t voltErr = sd_pwr_ctrl_set_io_voltage(pwrHandle, 3300);
                if (voltErr != ESP_OK) {
                    ESP_LOGW("sd_mmc", "LDO set 3300 mV failed: %s", esp_err_to_name(voltErr));
                }
                host.pwr_ctrl_handle = pwrHandle;
                vTaskDelay(pdMS_TO_TICKS(20));
            }
        }

        if (PIN_SD_POWER >= 0) {
            gpio_reset_pin(static_cast<gpio_num_t>(PIN_SD_POWER));
            gpio_set_direction(static_cast<gpio_num_t>(PIN_SD_POWER), GPIO_MODE_OUTPUT);
            // Active LOW enable (BOARD_SDMMC_POWER_ON_LEVEL LOW).
            gpio_set_level(static_cast<gpio_num_t>(PIN_SD_POWER), 1);
            vTaskDelay(pdMS_TO_TICKS(200));
            gpio_set_level(static_cast<gpio_num_t>(PIN_SD_POWER), 0);
            vTaskDelay(pdMS_TO_TICKS(100));
        }
#else
        void *pwrHandle = nullptr;
#endif

        // Slot 0 uses fixed IOMUX pins — clear matrix pin fields (Arduino SD_MMC).
        // Leaving d4=45 from SDMMC_SLOT_CONFIG_DEFAULT would fight PIN_SD_POWER.
        sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
        slot.width = mode1bit ? 1 : 4;
        slot.clk = GPIO_NUM_0;
        slot.cmd = GPIO_NUM_0;
        slot.d0 = GPIO_NUM_0;
        slot.d1 = GPIO_NUM_0;
        slot.d2 = GPIO_NUM_0;
        slot.d3 = GPIO_NUM_0;
        slot.d4 = GPIO_NUM_0;
        slot.d5 = GPIO_NUM_0;
        slot.d6 = GPIO_NUM_0;
        slot.d7 = GPIO_NUM_0;
#ifdef SDMMC_SLOT_FLAG_INTERNAL_PULLUP
        slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
#endif
        (void)pinClk;
        (void)pinCmd;
        (void)pinD0;
        (void)pinD1;
        (void)pinD2;
        (void)pinD3;

        esp_vfs_fat_sdmmc_mount_config_t mountConfig = {};
        mountConfig.format_if_mount_failed = formatIfFailed;
        mountConfig.max_files = 8;
        mountConfig.allocation_unit_size = 16 * 1024;

        const esp_err_t err =
            esp_vfs_fat_sdmmc_mount(mountPoint, &host, &slot, &mountConfig, &card);
        if (err != ESP_OK) {
            ESP_LOGW("sd_mmc", "mount failed: %s", esp_err_to_name(err));
#if defined(BOARD_HOST_P4)
            if (pwrHandle != nullptr) {
                sd_pwr_ctrl_del_on_chip_ldo(pwrHandle);
            }
#endif
            card = nullptr;
            mounted = false;
            return false;
        }
#if defined(BOARD_HOST_P4)
        pwrCtrlHandle = pwrHandle;
#endif
        mounted = true;
        return true;
    }

    void end() {
        if (!mounted) {
            return;
        }
        esp_vfs_fat_sdcard_unmount(mountPoint, card);
        card = nullptr;
#if defined(BOARD_HOST_P4)
        if (pwrCtrlHandle != nullptr) {
            sd_pwr_ctrl_del_on_chip_ldo(pwrCtrlHandle);
            pwrCtrlHandle = nullptr;
        }
#endif
        mounted = false;
    }

    uint64_t totalBytes() {
        if (!mounted || card == nullptr) {
            return 0;
        }
        return (uint64_t)card->csd.capacity * (uint64_t)card->csd.sector_size;
    }

    uint64_t usedBytes() {
        if (!mounted) {
            return 0;
        }
        uint64_t total = 0;
        uint64_t freeBytes = 0;
        if (esp_vfs_fat_info(mountPoint, &total, &freeBytes) != ESP_OK) {
            return 0;
        }
        return total > freeBytes ? (total - freeBytes) : 0;
    }

    File open(const char *path, const char *mode = "r") override {
        if (!mounted || path == nullptr) {
            return File();
        }
        char full[192];
        if (!resolvePath(path, full, sizeof(full))) {
            return File();
        }
        struct stat st;
        if (stat(full, &st) == 0 && S_ISDIR(st.st_mode)) {
            DIR *directory = opendir(full);
            if (directory == nullptr) {
                return File();
            }
            return File(directory, path, full);
        }
        FILE *handle = fopen(full, mode != nullptr ? mode : "r");
        if (handle == nullptr) {
            return File();
        }
        return File(handle, path, false);
    }

    bool exists(const char *path) override {
        if (!mounted || path == nullptr) {
            return false;
        }
        char full[192];
        if (!resolvePath(path, full, sizeof(full))) {
            return false;
        }
        struct stat st;
        return stat(full, &st) == 0;
    }

    bool remove(const char *path) override {
        if (!mounted || path == nullptr) {
            return false;
        }
        char full[192];
        if (!resolvePath(path, full, sizeof(full))) {
            return false;
        }
        return ::unlink(full) == 0;
    }

    bool mkdir(const char *path) override {
        if (!mounted || path == nullptr) {
            return false;
        }
        char full[192];
        if (!resolvePath(path, full, sizeof(full))) {
            return false;
        }
        return ::mkdir(full, 0775) == 0;
    }

    bool rename(const char *pathFrom, const char *pathTo) override {
        if (!mounted || pathFrom == nullptr || pathTo == nullptr) {
            return false;
        }
        char fullFrom[192];
        char fullTo[192];
        if (!resolvePath(pathFrom, fullFrom, sizeof(fullFrom))
            || !resolvePath(pathTo, fullTo, sizeof(fullTo))) {
            return false;
        }
        return ::rename(fullFrom, fullTo) == 0;
    }

private:
    bool mounted = false;
    sdmmc_card_t *card = nullptr;
#if defined(BOARD_HOST_P4)
    sd_pwr_ctrl_handle_t pwrCtrlHandle = nullptr;
#endif
    char mountPoint[32] = "/sdcard";
    int pinClk = -1;
    int pinCmd = -1;
    int pinD0 = -1;
    int pinD1 = -1;
    int pinD2 = -1;
    int pinD3 = -1;

    bool resolvePath(const char *path, char *out, size_t outSize) const {
        if (path == nullptr || out == nullptr || outSize == 0) {
            return false;
        }
        if (path[0] == '/') {
            snprintf(out, outSize, "%s%s", mountPoint, path);
        } else {
            snprintf(out, outSize, "%s/%s", mountPoint, path);
        }
        return true;
    }
};

#if defined(BOARD_ROLE_HOST) && defined(BOARD_HOST_P4)
extern SdMmcFS SD_MMC;
#else
class SdMmcStub : public FS {
public:
    using FS::remove;
    using FS::exists;
    using FS::open;
    bool setPins(int, int, int, int = -1, int = -1, int = -1) { return false; }
    bool begin(const char * = "/sdcard", bool = false, bool = false, int = SDMMC_FREQ_DEFAULT) {
        return false;
    }
    void end() {}
    uint64_t totalBytes() { return 0; }
    uint64_t usedBytes() { return 0; }
    File open(const char * = nullptr, const char * = "r") override { return File(); }
    bool exists(const char *) override { return false; }
    bool remove(const char *) override { return false; }
    bool mkdir(const char *) override { return false; }
    bool rename(const char *, const char *) override { return false; }
};
static SdMmcStub SD_MMC;
#endif
