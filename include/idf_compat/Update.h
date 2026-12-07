#pragma once

// Arduino-ESP32 Update API shim for IDF builds.
// SPI OTA Sync path matches Arduino Updater.cpp: sector buffer + partitionEraseRange
// + partitionWrite in write() (_writeBuffer), 16-byte magic skip, no esp_ota_begin/write.
// Host (master) apply may use Deferred: arm sector in write(), drain via service().

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "esp_image_format.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "spi_flash_mmap.h"

#ifndef U_FLASH
#define U_FLASH 0
#endif

#ifndef ENCRYPTED_BLOCK_SIZE
#define ENCRYPTED_BLOCK_SIZE 16
#endif

#ifndef SPI_FLASH_BLOCK_SIZE
#define SPI_FLASH_BLOCK_SIZE (16 * SPI_FLASH_SEC_SIZE)
#endif

class UpdateClass {
public:
    enum class FlushMode : uint8_t {
        Sync = 0,
        Deferred = 1,
    };

    void setFlushMode(FlushMode mode) {
        flushMode_ = mode;
    }

    FlushMode flushMode() const {
        return flushMode_;
    }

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
        progress_ = 0;
        bufferLen_ = 0;
        flushLen_ = 0;
        flushPending_ = false;
        skipReady_ = false;
        memset(skipBuf_, 0, sizeof(skipBuf_));
        active_ = true;
        return true;
    }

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
        // Sync (Arduino): len > (_size - _progress). Deferred also subtracts armed flush.
        const size_t room = (flushMode_ == FlushMode::Sync)
            ? remaining()
            : ((expected_ > (progress_ + bufferLen_ + flushLen_))
                   ? (expected_ - progress_ - bufferLen_ - flushLen_)
                   : 0);
        if (length > room) {
            return 0;
        }

        size_t left = length;
        while ((bufferLen_ + left) > SPI_FLASH_SEC_SIZE) {
            const size_t toBuff = SPI_FLASH_SEC_SIZE - bufferLen_;
            memcpy(buffer_ + bufferLen_, data + (length - left), toBuff);
            bufferLen_ += toBuff;
            if (!flushSector()) {
                return length - left;
            }
            left -= toBuff;
        }
        memcpy(buffer_ + bufferLen_, data + (length - left), left);
        bufferLen_ += left;
        // Arduino Sync: if (_bufferLen == remaining()) _writeBuffer();
        const size_t lastNeed = (flushMode_ == FlushMode::Sync)
            ? remaining()
            : (expected_ - progress_ - flushLen_);
        if (bufferLen_ > 0 && bufferLen_ == lastNeed) {
            if (!flushSector()) {
                return length - left;
            }
        }
        return length;
    }

    bool end(bool /*evenIfRemaining*/ = true) {
        if (!active_ || partition_ == nullptr) {
            return false;
        }
        if (bufferLen_ > 0 && !flushSector()) {
            active_ = false;
            partition_ = nullptr;
            return false;
        }
        if (!drainFlushPending()) {
            active_ = false;
            partition_ = nullptr;
            return false;
        }
        if (progress_ == 0 || !skipReady_) {
            active_ = false;
            partition_ = nullptr;
            return false;
        }
        // Arduino _enablePartition: write stashed first 16 bytes so image is bootable.
        if (esp_partition_write(partition_, 0, skipBuf_, ENCRYPTED_BLOCK_SIZE) != ESP_OK) {
            active_ = false;
            partition_ = nullptr;
            return false;
        }
        uint8_t head[ENCRYPTED_BLOCK_SIZE] = {};
        if (esp_partition_read(partition_, 0, head, ENCRYPTED_BLOCK_SIZE) != ESP_OK
            || head[0] != ESP_IMAGE_HEADER_MAGIC) {
            active_ = false;
            partition_ = nullptr;
            return false;
        }
        const esp_err_t err = esp_ota_set_boot_partition(partition_);
        active_ = false;
        partition_ = nullptr;
        skipReady_ = false;
        return err == ESP_OK;
    }

    void abort() {
        partition_ = nullptr;
        active_ = false;
        expected_ = 0;
        progress_ = 0;
        bufferLen_ = 0;
        flushLen_ = 0;
        flushPending_ = false;
        skipReady_ = false;
    }

    bool isRunning() const {
        return active_;
    }

private:
    // Arduino UpdateClass::remaining() == _size - _progress.
    size_t remaining() const {
        if (expected_ < progress_) {
            return 0;
        }
        return expected_ - progress_;
    }

    // Called with buffer_/flushBuf_ only — never copy SPI_FLASH_SEC_SIZE onto the
    // slaveSpi task stack (4096); that panic'd mid-OTA (Reset 4 / ESP_RST_PANIC).
    bool writeBufferNow(const uint8_t *src, size_t len) {
        if (len == 0 || partition_ == nullptr) {
            return true;
        }
        if (src == nullptr || len > SPI_FLASH_SEC_SIZE) {
            return false;
        }

        size_t skip = 0;
        if (progress_ == 0) {
            if (src[0] != ESP_IMAGE_HEADER_MAGIC) {
                return false;
            }
            skip = ENCRYPTED_BLOCK_SIZE;
            memcpy(skipBuf_, src, skip);
            skipReady_ = true;
        }

        const size_t offset = partition_->address + progress_;
        const bool blockErase = (expected_ - progress_ >= SPI_FLASH_BLOCK_SIZE)
            && (offset % SPI_FLASH_BLOCK_SIZE == 0);
        const bool partHeadSectors = (partition_->address % SPI_FLASH_BLOCK_SIZE) != 0
            && offset < (partition_->address / SPI_FLASH_BLOCK_SIZE + 1) * SPI_FLASH_BLOCK_SIZE;
        const bool partTailSectors =
            offset >= (partition_->address + expected_) / SPI_FLASH_BLOCK_SIZE * SPI_FLASH_BLOCK_SIZE;
        if (blockErase || partHeadSectors || partTailSectors) {
            const size_t eraseLen = blockErase ? SPI_FLASH_BLOCK_SIZE : SPI_FLASH_SEC_SIZE;
            if (esp_partition_erase_range(partition_, progress_, eraseLen) != ESP_OK) {
                return false;
            }
        }

        const size_t writeOff = progress_ + skip;
        const size_t writeLen = len - skip;
        if (writeLen > 0) {
            if (esp_partition_write(partition_, writeOff, src + skip, writeLen) != ESP_OK) {
                return false;
            }
        }
        progress_ += len;
        return true;
    }

    bool drainFlushPending() {
        if (!flushPending_) {
            return true;
        }
        if (!writeBufferNow(flushBuf_, flushLen_)) {
            return false;
        }
        flushLen_ = 0;
        flushPending_ = false;
        return true;
    }

    bool flushSector() {
        if (bufferLen_ == 0) {
            return true;
        }
        if (flushMode_ == FlushMode::Sync) {
            if (!writeBufferNow(buffer_, bufferLen_)) {
                return false;
            }
            bufferLen_ = 0;
            return true;
        }
        if (flushPending_ && !drainFlushPending()) {
            return false;
        }
        memcpy(flushBuf_, buffer_, bufferLen_);
        flushLen_ = bufferLen_;
        bufferLen_ = 0;
        flushPending_ = true;
        return true;
    }

    const esp_partition_t *partition_ = nullptr;
    size_t expected_ = 0;
    size_t progress_ = 0;
    size_t bufferLen_ = 0;
    size_t flushLen_ = 0;
    bool flushPending_ = false;
    bool skipReady_ = false;
    FlushMode flushMode_ = FlushMode::Sync;
    uint8_t buffer_[SPI_FLASH_SEC_SIZE]{};
    uint8_t flushBuf_[SPI_FLASH_SEC_SIZE]{};
    uint8_t skipBuf_[ENCRYPTED_BLOCK_SIZE]{};
    bool active_ = false;
};

static UpdateClass Update;
