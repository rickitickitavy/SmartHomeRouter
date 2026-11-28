#pragma once

// Arduino SPIClass shim for ESP-IDF host (InterChipHost transfer path).

#include "Arduino.h"

#include "driver/spi_master.h"
#include "esp_log.h"

#include <string.h>

#ifndef MSBFIRST
#define MSBFIRST 1
#endif
#ifndef SPI_MODE0
#define SPI_MODE0 0
#endif

class SPISettings {
public:
    SPISettings() : clockHz(1000000), bitOrder(MSBFIRST), dataMode(SPI_MODE0) {}
    SPISettings(int clock, int /*bitOrder*/, int /*dataMode*/)
        : clockHz(clock > 0 ? clock : 1000000), bitOrder(MSBFIRST), dataMode(SPI_MODE0) {}

    int clockHz;
    int bitOrder;
    int dataMode;
};

class SPIClass {
public:
    void begin(int sck, int miso, int mosi, int /*ss*/) {
        if (device != nullptr) {
            return;
        }
        spi_bus_config_t busConfig = {};
        busConfig.mosi_io_num = mosi;
        busConfig.miso_io_num = miso;
        busConfig.sclk_io_num = sck;
        busConfig.quadwp_io_num = -1;
        busConfig.quadhd_io_num = -1;
        busConfig.max_transfer_sz = 4096;
        esp_err_t err = spi_bus_initialize(SPI2_HOST, &busConfig, SPI_DMA_CH_AUTO);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            ESP_LOGE("spi_shim", "bus init failed: %s", esp_err_to_name(err));
            return;
        }
        spi_device_interface_config_t deviceConfig = {};
        deviceConfig.clock_speed_hz = 1000000;
        deviceConfig.mode = 0;
        deviceConfig.spics_io_num = -1; // CS driven manually
        deviceConfig.queue_size = 4;
        err = spi_bus_add_device(SPI2_HOST, &deviceConfig, &device);
        if (err != ESP_OK) {
            ESP_LOGE("spi_shim", "add device failed: %s", esp_err_to_name(err));
            device = nullptr;
        }
    }

    void beginTransaction(const SPISettings &settings) {
        activeClockHz = settings.clockHz > 0 ? settings.clockHz : 1000000;
        if (device != nullptr) {
            spi_device_interface_config_t deviceConfig = {};
            deviceConfig.clock_speed_hz = activeClockHz;
            deviceConfig.mode = 0;
            deviceConfig.spics_io_num = -1;
            deviceConfig.queue_size = 4;
            // Re-add is heavy; clock is set at add time. For IDF, use ioctl if available.
            // Keep last configured device; recreate when clock changes.
            if (activeClockHz != configuredClockHz) {
                spi_bus_remove_device(device);
                device = nullptr;
                esp_err_t err = spi_bus_add_device(SPI2_HOST, &deviceConfig, &device);
                if (err == ESP_OK) {
                    configuredClockHz = activeClockHz;
                } else {
                    ESP_LOGE("spi_shim", "re-add device failed: %s", esp_err_to_name(err));
                }
            }
        }
    }

    void endTransaction() {}

    void transferBytes(const uint8_t *tx, uint8_t *rx, uint32_t length) {
        if (device == nullptr || length == 0) {
            return;
        }
        spi_transaction_t transaction = {};
        transaction.length = length * 8;
        transaction.tx_buffer = tx;
        transaction.rx_buffer = rx;
        const esp_err_t err = spi_device_transmit(device, &transaction);
        if (err != ESP_OK) {
            ESP_LOGW("spi_shim", "transmit failed: %s", esp_err_to_name(err));
        }
    }

private:
    spi_device_handle_t device = nullptr;
    int activeClockHz = 1000000;
    int configuredClockHz = 0;
};

static SPIClass SPI;
