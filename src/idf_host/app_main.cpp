#include "Defines.h"
#include "Arduino.h"
#include "FirmwareOta.h"
#include "HostBootId.h"
#include "HostDeviceCommand.h"
#include "HostDeviceSearch.h"
#include "HostCrashForensics.h"
#include "HostFs.h"
#include "HostHttpServer.h"
#include "HostInterconnectMain.h"
#include "HostProductApi.h"
#include "HostServices.h"
#include "HostSlaveReset.h"
#include "HostWifi.h"
#include "InterChipHost.h"
#include "SettingsManager.h"
#include "SpiProtocol.h"
#include "StatusRgb.h"
#include "RouterInterconnect.h"
#include "ZigbeeSpiProxy.h"
#include "pins.h"

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <string.h>

static const char *kLogTag = "host_idf";
static const char *kStaCredPath = "/wifi_sta.txt";

static void onConsoleRebind(void) {
    hostHttpRebind();
}

static bool s_ledBrightnessPushed = false;
static bool s_deviceRegistryPushed = false;

static void pushLedBrightnessToSlave(void) {
    SettingsManager *settings = hostProductSettingsManager();
    if (settings == nullptr || !INTER_CHIP_HOST.isNormal()) {
        return;
    }
    INTER_CHIP_HOST.pushLedBrightness(
        settings->blueLedBrightness(),
        settings->greenLedBrightness()
    );
    s_ledBrightnessPushed = true;
}

static void handleHostSpiEvent(const SpiFrame &frame, uint32_t routerId) {
    const bool remoteInjected = routerId != 0;
    if (!remoteInjected) {
        FIRMWARE_OTA.onSpiFrame(frame);
    }
    // Arduino main.cpp: ZIGBEE_SPI_PROXY.onSpiEvent(frame) — live cache, WS upserts,
    // online/RSSI/reportables. Without this, consoles revert after actions and values
    // never push over /ws/devices. Remote forwarded events may update device telemetry
    // only; they must not mutate Main's local join-window/control state.
    if (!remoteInjected
        || frame.cmd == SpiEvtDeviceJoin
        || frame.cmd == SpiEvtDeviceLeave
        || frame.cmd == SpiEvtAttrReport) {
        ZIGBEE_SPI_PROXY.onSpiEvent(frame);
    }
    hostDeviceSearchOnSpiEvent(frame, routerId);
    if (frame.cmd == SpiEvtSettingsOk) {
        s_ledBrightnessPushed = false;
        s_deviceRegistryPushed = false;
        pushLedBrightnessToSlave();
        return;
    }
    const bool zigbeeUp =
        ((frame.cmd == SpiEvtPong || frame.cmd == SpiEvtStatus) && frame.length >= 1
         && (frame.payload[0] & SPI_STATUS_FLAG_ZIGBEE_STARTED) != 0);
    if (zigbeeUp) {
        if (!s_ledBrightnessPushed) {
            pushLedBrightnessToSlave();
        }
        if (!s_deviceRegistryPushed) {
            hostDeviceRegistryPushAll();
            s_deviceRegistryPushed = true;
        }
    }
    RouterInterconnect *router = hostInterconnectMainRouter();
    if (!remoteInjected && router != nullptr) {
        router->maybeForwardLocalSpiEvent(frame);
    }
}

static void onHostSpiEvent(const SpiFrame &frame) {
    handleHostSpiEvent(frame, 0);
}

static bool loadStaCredentialsFile(char *ssidOut, size_t ssidLen, char *passOut, size_t passLen) {
    char resolved[96];
    if (!hostFsResolvePath(kStaCredPath, resolved, sizeof(resolved))) {
        return false;
    }
    FILE *file = fopen(resolved, "r");
    if (file == nullptr) {
        return false;
    }
    if (fgets(ssidOut, static_cast<int>(ssidLen), file) == nullptr) {
        fclose(file);
        return false;
    }
    if (fgets(passOut, static_cast<int>(passLen), file) == nullptr) {
        passOut[0] = '\0';
    }
    fclose(file);
    ssidOut[strcspn(ssidOut, "\r\n")] = '\0';
    passOut[strcspn(passOut, "\r\n")] = '\0';
    return ssidOut[0] != '\0';
}

static void beginWifiFromSettings(void) {
    const GlobalSettings *settings = hostProductGlobalSettings();
    char fileSsid[33] = {};
    char filePass[65] = {};
    const bool haveFileSta = loadStaCredentialsFile(fileSsid, sizeof(fileSsid), filePass, sizeof(filePass));

    bool forceAp = true;
    const char *ssid = WIFI_DEFAULT_BSSID;
    const char *password = WIFI_DEFAULT_PASSWORD;
    const char *hostname = WIFI_DEFAULT_DEVICE_NAME;

    if (settings != nullptr) {
        hostname = settings->wifi.deviceName[0] != '\0'
            ? settings->wifi.deviceName
            : WIFI_DEFAULT_DEVICE_NAME;
        if (settings->wifi.mode == WifiSettingsModeSta) {
            forceAp = false;
            ssid = settings->wifi.bssid;
            password = settings->wifi.password;
        } else {
            forceAp = true;
            ssid = settings->wifi.bssid[0] != '\0' ? settings->wifi.bssid : WIFI_DEFAULT_BSSID;
            password = settings->wifi.password;
        }
    }

    // Optional bring-up override file wins for STA join testing.
    if (haveFileSta) {
        forceAp = false;
        ssid = fileSsid;
        password = filePass;
        ESP_LOGI(kLogTag, "STA override from %s", kStaCredPath);
    }

    // BOOT held LOW forces SoftAP (Arduino main.cpp parity), overriding STA/file.
    if (PIN_BOOT_BUTTON >= 0) {
        gpio_config_t bootCfg = {};
        bootCfg.pin_bit_mask = 1ULL << PIN_BOOT_BUTTON;
        bootCfg.mode = GPIO_MODE_INPUT;
        bootCfg.pull_up_en = GPIO_PULLUP_ENABLE;
        bootCfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
        bootCfg.intr_type = GPIO_INTR_DISABLE;
        gpio_config(&bootCfg);
        vTaskDelay(pdMS_TO_TICKS(20));
        if (gpio_get_level(static_cast<gpio_num_t>(PIN_BOOT_BUTTON)) == 0) {
            forceAp = true;
            if (settings != nullptr) {
                ssid = settings->wifi.bssid[0] != '\0' ? settings->wifi.bssid : WIFI_DEFAULT_BSSID;
                password = settings->wifi.password;
                hostname = settings->wifi.deviceName[0] != '\0'
                    ? settings->wifi.deviceName
                    : WIFI_DEFAULT_DEVICE_NAME;
            }
            ESP_LOGW(kLogTag, "BOOT held LOW — forcing SoftAP");
        }
    }

#if defined(BOARD_HOST_S3)
    if (forceAp) {
        ESP_LOGI(kLogTag, "Starting SoftAP ssid=%s", ssid);
        hostWifiBeginS3(true, ssid, password, hostname);
    } else {
        ESP_LOGI(kLogTag, "Starting STA join ssid=%s", ssid);
        hostWifiBeginS3(false, ssid, password, hostname);
    }
#elif defined(BOARD_HOST_P4)
    if (forceAp) {
        ESP_LOGI(kLogTag, "Starting SoftAP ssid=%s", ssid);
        hostWifiBeginP4(true, ssid, password, hostname);
    } else {
        ESP_LOGI(kLogTag, "Starting STA join ssid=%s", ssid);
        hostWifiBeginP4(false, ssid, password, hostname);
    }
#endif
}

static void hostServiceTask(void * /*argument*/) {
    ESP_LOGI(kLogTag, "Host service task running");
    while (true) {
#if defined(BOARD_HOST_S3)
        hostWifiUpdateS3();
#elif defined(BOARD_HOST_P4)
        hostWifiUpdateP4();
#endif
        hostServicesUpdate();
        hostProductTick();
        // Arduino loop() pumps OTA every iteration. A fixed 200 ms tick made host
        // apply ~1 KiB/200 ms (~5 KB/s) — unusable. Burst-pump while busy.
        if (FIRMWARE_OTA.busy()) {
            for (int i = 0; i < 64 && FIRMWARE_OTA.busy(); i++) {
                FIRMWARE_OTA.pump();
            }
            vTaskDelay(pdMS_TO_TICKS(1));
        } else {
            // Live WS coalesce uses a one-shot deadline timer; keep a modest
            // backup pump cadence so a missed timer still flushes soon.
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
}

extern "C" void app_main(void) {
    // Port initialization in code: same shared console speed as the C6 slave and
    // Arduino reference entry (P4 has both USB Serial and CH343 UART0 paths).
    Serial.begin(SERIAL_CONSOLE_BAUD);
    Serial.setTxTimeoutMs(20);
#if defined(BOARD_HOST_P4)
    Serial0.begin(SERIAL_CONSOLE_BAUD);
#endif

    // Must run before slave reset and filesystem bring-up so slow/failing init
    // cannot destroy the retained record.
    hostForensicsEarlyInit();

    ESP_LOGI(kLogTag, "ESP-IDF host bring-up %s", FIRMWARE_VERSION);
    (void)hostBootIdEnsure();

    hostResetSlaveSynchronous();

    if (!hostFsMount() || !hostFsProbeRoundTrip()) {
        ESP_LOGE(kLogTag, "LittleFS bring-up failed");
    }

    hostWifiSetRebindHandler(onConsoleRebind);

    // Load settings (and seed EEPROM) before Wi-Fi so MODE STA/AP is honored.
    if (!hostProductBegin()) {
        ESP_LOGE(kLogTag, "Product stores failed to start");
    }

    // Logging/product init is ready: report the previous boot, reset cause, and
    // the one-shot interrupt inventory.
    hostForensicsReportBoot();

    beginWifiFromSettings();
    hostProductProbeSdAfterWifi();

    if (!hostHttpBegin()) {
        ESP_LOGE(kLogTag, "HTTP console failed to start");
    }
    // SoftAP path also rebinds inside startAp; STA rebinds on GOT_IP.
    hostHttpRebind();

    // Arduino main.cpp: routerInterconnect->begin() after webConsole->begin(),
    // once Wi-Fi/lwIP is up. Socket listen before esp_netif_init → Invalid mbox.
    hostInterconnectMainBegin();
    if (RouterInterconnect *router = hostInterconnectMainRouter()) {
        router->setZigbeeInjectHandler([](const SpiFrame &frame, uint32_t routerId) {
            if (frame.cmd < 0x80) {
                INTER_CHIP_HOST.tryEnqueue(frame.cmd, frame.payload, frame.length);
                return;
            }
            handleHostSpiEvent(frame, routerId);
        });
    }

    STATUS_RGB.setBootHeld(false);
    STATUS_RGB.setReadyGreen(true);

    // Master Arduino InterChipHost SPI link (same protocol the Arduino slave speaks).
    {
        SettingsManager *settings = hostProductSettingsManager();
        uint8_t channel = DEFAULT_ZIGBEE_CHANNEL;
        uint8_t permitJoin = DEFAULT_PERMIT_JOIN_SEC;
        uint32_t spiHz = DEFAULT_SPI_SPEED_HZ;
        if (settings != nullptr) {
            GlobalSettings *global = settings->getSettings();
            channel = global->zigbee.channel;
            permitJoin = global->zigbee.permitJoinOnBootSec;
            spiHz = settings->spiSpeedHz();
        }
        INTER_CHIP_HOST.setSettingsSource(channel, permitJoin);
        INTER_CHIP_HOST.setClockHz(spiHz);
        FIRMWARE_OTA.setSpiClockRestoreHandler([]() -> uint32_t {
            SettingsManager *sm = hostProductSettingsManager();
            return sm != nullptr ? sm->spiSpeedHz() : DEFAULT_SPI_SPEED_HZ;
        });
        FIRMWARE_OTA.setSpiClockOverrideHandler([]() -> uint32_t {
            SettingsManager *sm = hostProductSettingsManager();
            return sm != nullptr ? sm->rfUpdateSpiSpeedHz() : DEFAULT_RF_UPDATE_SPI_SPEED_HZ;
        });
        INTER_CHIP_HOST.setEventHandler(onHostSpiEvent);
        INTER_CHIP_HOST.begin();
        ESP_LOGI(
            kLogTag,
            "InterChipHost SPI started ch=%u permit=%u hz=%lu",
            (unsigned)channel,
            (unsigned)permitJoin,
            (unsigned long)spiHz
        );
    }

    hostServicesBegin();
    // CPU1 heartbeat + CPU0 stall monitor; recording needs no heap after this.
    hostForensicsStartMonitors();
    // Pair-wait is operator-started only (Interconnection → startPairWait).
    // Do not arm the countdown/LED6 blink on every boot.
    STATUS_RGB.setInterconnectPairingBlink(false);

    const BaseType_t created = xTaskCreate(
        hostServiceTask,
        "hostSvc",
        8192,
        nullptr,
        5,
        nullptr
    );
    if (created != pdPASS) {
        ESP_LOGE(kLogTag, "Failed to create host service task");
    }
}
