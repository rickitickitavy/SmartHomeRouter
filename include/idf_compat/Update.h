#pragma once

// Arduino Update API shim → ESP-IDF esp_ota_* for host/slave IDF builds.
//
// Arduino-ESP32 Update.begin() only selects the partition (no esp_ota_begin /
// bulk erase). Writes accumulate in a SPI_FLASH_SEC_SIZE (4 KiB) buffer; erase
// + program happen when the buffer fills or the image ends.
//
// Host SPI OTA uses a 250 ms chunk reply timeout and SPI_FILE_CHUNK_MAX (255 B)
// payloads. Sector-buffering matches Arduino so most chunk ACKs do no flash I/O.
//
// Additionally, filled-sector flush is *armed* on the caller and drained by
// service() (FirmwareOta::pump on the main loop). That keeps esp_ota_write /
// erase off the SPI slave task where possible — flash cache disable during
// erase is hostile to flash-resident SPI slave DMA code (see ESP-IDF issues
// around SPI slave + OTA). If a second flush is needed before service() ran,
// write() drains synchronously as a fallback.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "spi_flash_mmap.h"

#ifndef U_FLASH
#define U_FLASH 0
#endif

class UpdateClass {
public:
    bool begin(size_t size, int /*command*/ = U_FLASH) {
        this->abort();
        if (size == 0) {
            return false;
        }
        const esp_partition_t *update = esp_ota_get_next_update_partition(nullptr);
        if (update == nullptr) {
            return false;
        }
        if (size > update->size) {
            return false;
        }
        partition_ = update;
        expected_ = size;
        flushed_ = 0;
        bufferLen_ = 0;
        flushLen_ = 0;
        flushPending_ = false;
        handle_ = 0;
        active_ = true;
        return true;
    }

    // Drain a deferred sector flush. Call from FirmwareOta::pump() (main loop).
    void service() {
        (void)drainFlushPending();
    }

    size_t write(const uint8_t *data, size_t length) {
        if (!active_ || partition_ == nullptr) {
            return 0;
        }
        if (length == 0) {
            return 0;
        }
        if (data == nullptr) {
            return 0;
        }
        const size_t remainingCap = expected_ - flushed_ - bufferLen_ - flushLen_;
        if (length > remainingCap) {
            return 0;
        }

        size_t left = length;
        while ((bufferLen_ + left) > SPI_FLASH_SEC_SIZE) {
            const size_t toBuff = SPI_FLASH_SEC_SIZE - bufferLen_;
            memcpy(buffer_ + bufferLen_, data + (length - left), toBuff);
            bufferLen_ += toBuff;
            if (!armFlush()) {
                return length - left;
            }
            left -= toBuff;
        }
        memcpy(buffer_ + bufferLen_, data + (length - left), left);
        bufferLen_ += left;
        // Last partial sector: arm flush when buffer holds the rest of the image.
        if (bufferLen_ > 0 && bufferLen_ == (expected_ - flushed_ - flushLen_)) {
            if (!armFlush()) {
                return length - left;
            }
        }
        return length;
    }

    bool end(bool /*evenIfRemaining*/ = true) {
        if (!active_ || partition_ == nullptr) {
            return false;
        }
        if (bufferLen_ > 0 && !armFlush()) {
            active_ = false;
            partition_ = nullptr;
            return false;
        }
        if (!drainFlushPending()) {
            active_ = false;
            partition_ = nullptr;
            return false;
        }
        if (handle_ == 0) {
            active_ = false;
            partition_ = nullptr;
            return false;
        }
        esp_err_t err = esp_ota_end(handle_);
        handle_ = 0;
        active_ = false;
        if (err != ESP_OK) {
            partition_ = nullptr;
            return false;
        }
        err = esp_ota_set_boot_partition(partition_);
        partition_ = nullptr;
        return err == ESP_OK;
    }

    void abort() {
        if (handle_ != 0) {
            esp_ota_abort(handle_);
            handle_ = 0;
        }
        partition_ = nullptr;
        active_ = false;
        expected_ = 0;
        flushed_ = 0;
        bufferLen_ = 0;
        flushLen_ = 0;
        flushPending_ = false;
    }

    bool isRunning() const {
        return active_;
    }

private:
    bool ensureHandle() {
        if (handle_ != 0) {
            return true;
        }
        esp_err_t err = esp_ota_begin(partition_, OTA_WITH_SEQUENTIAL_WRITES, &handle_);
        if (err != ESP_OK) {
            handle_ = 0;
            return false;
        }
        return true;
    }

    bool drainFlushPending() {
        if (!flushPending_) {
            return true;
        }
        if (!ensureHandle()) {
            return false;
        }
        if (esp_ota_write(handle_, flushBuf_, flushLen_) != ESP_OK) {
            return false;
        }
        flushed_ += flushLen_;
        flushLen_ = 0;
        flushPending_ = false;
        return true;
    }

    bool armFlush() {
        if (bufferLen_ == 0) {
            return true;
        }
        // Previous armed flush must complete before arming another (single slot).
        if (flushPending_ && !drainFlushPending()) {
            return false;
        }
        memcpy(flushBuf_, buffer_, bufferLen_);
        flushLen_ = bufferLen_;
        bufferLen_ = 0;
        flushPending_ = true;
        return true;
    }

    esp_ota_handle_t handle_ = 0;
    const esp_partition_t *partition_ = nullptr;
    size_t expected_ = 0;
    size_t flushed_ = 0;
    size_t bufferLen_ = 0;
    size_t flushLen_ = 0;
    bool flushPending_ = false;
    uint8_t buffer_[SPI_FLASH_SEC_SIZE]{};
    uint8_t flushBuf_[SPI_FLASH_SEC_SIZE]{};
    bool active_ = false;
};

static UpdateClass Update;
