#include "HostWifi.h"

#if defined(BOARD_ROLE_HOST) && defined(BOARD_HOST_S3)

#include "Defines.h"
#include "HostProductApi.h"
#include "HostWallClock.h"
#include "SettingsManager.h"

#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/ip4_addr.h"
#include "nvs_flash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *kLogTag = "host_wifi";
static constexpr uint32_t kStaJoinTimeoutMs = 20000;
static constexpr uint32_t kStaReconnectMs = 10000;
static constexpr uint32_t kApRestartMs = 10000;
static constexpr int kSoftApChannel = 6;
static constexpr int kSoftApMaxConn = 4;

static esp_netif_t *s_apNetif = nullptr;
static esp_netif_t *s_staNetif = nullptr;
static bool s_wifiInited = false;
static bool s_apActive = false;
static bool s_recoveryApIdentity = false;
static bool s_staEnabledAtBoot = false;
static bool s_staWasConnected = false;
static bool s_staBootJoinPending = false;
static bool s_staNeedsWebRebind = false;
static bool s_staWebRebindArmed = false;
static bool s_staGotIp = false;
static uint32_t s_staBootJoinStartedMs = 0;
static uint32_t s_lastStaReconnectMs = 0;
static uint32_t s_lastApRestartMs = 0;
static char s_staSsid[33] = {};
static char s_staPassword[65] = {};
static HostWifiRebindFn s_rebindHandler = nullptr;

static uint32_t nowMs(void) {
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void hostWifiSetRebindHandler(HostWifiRebindFn handler) {
    s_rebindHandler = handler;
    s_staWebRebindArmed = handler != nullptr;
    s_staNeedsWebRebind = false;
}

static void startNtp(void);

static void requestStaWebRebind(const char *reason) {
    if (!s_staWebRebindArmed || s_apActive || !s_staEnabledAtBoot) {
        return;
    }
    if (!s_staNeedsWebRebind) {
        ESP_LOGI(kLogTag, "Web rebind armed: %s", reason != nullptr ? reason : "unknown");
    }
    s_staNeedsWebRebind = true;
}

static void runPendingStaWebRebind(bool staHasIpv4) {
    if (!staHasIpv4 || !s_staNeedsWebRebind || s_rebindHandler == nullptr) {
        return;
    }
    ESP_LOGI(kLogTag, "Running pending STA web rebind (service loop)");
    s_rebindHandler();
    s_staNeedsWebRebind = false;
}

static void ensureNvs(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void applyStaRadio(void) {
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    // 21 dBm ≈ 84 quarter-dBm units (matches prior Arduino applyStaRadio).
    esp_wifi_set_max_tx_power(84);
}

static void stopStationBeforeAp(void) {
    wifi_mode_t mode = WIFI_MODE_NULL;
    if (esp_wifi_get_mode(&mode) != ESP_OK) {
        return;
    }
    if (mode != WIFI_MODE_STA && mode != WIFI_MODE_APSTA) {
        return;
    }
    ESP_LOGI(kLogTag, "Stopping STA before AP");
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_NULL));
    vTaskDelay(pdMS_TO_TICKS(400));
}

static bool startAp(bool useRecoveryIdentity) {
    s_recoveryApIdentity = useRecoveryIdentity;
    ESP_LOGI(
        kLogTag,
        "%s",
        useRecoveryIdentity ? "Starting recovery WiFi AP..." : "Starting WiFi AP mode..."
    );

    stopStationBeforeAp();
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));

    const uint8_t apProtocol = WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N;
    if (esp_wifi_set_protocol(WIFI_IF_AP, apProtocol) != ESP_OK) {
        ESP_LOGE(kLogTag, "AP protocol 11b/g/n failed");
    }

    // Factory SoftAP identity until SettingsManager is ported (recovery uses the same defaults).
    const char *ssid = WIFI_DEFAULT_BSSID;
    const char *password = WIFI_DEFAULT_PASSWORD;
    (void)useRecoveryIdentity;

    wifi_config_t apConfig = {};
    strncpy(reinterpret_cast<char *>(apConfig.ap.ssid), ssid, sizeof(apConfig.ap.ssid) - 1);
    strncpy(
        reinterpret_cast<char *>(apConfig.ap.password),
        password,
        sizeof(apConfig.ap.password) - 1
    );
    apConfig.ap.ssid_len = static_cast<uint8_t>(strlen(ssid));
    apConfig.ap.channel = kSoftApChannel;
    apConfig.ap.max_connection = kSoftApMaxConn;
    apConfig.ap.authmode = WIFI_AUTH_WPA2_PSK;
    if (strlen(password) == 0) {
        apConfig.ap.authmode = WIFI_AUTH_OPEN;
    }

    esp_netif_ip_info_t ipInfo = {};
    IP4_ADDR(&ipInfo.ip, 192, 168, 0, 1);
    IP4_ADDR(&ipInfo.gw, 192, 168, 0, 1);
    IP4_ADDR(&ipInfo.netmask, 255, 255, 255, 0);
    ESP_ERROR_CHECK(esp_netif_dhcps_stop(s_apNetif));
    ESP_ERROR_CHECK(esp_netif_set_ip_info(s_apNetif, &ipInfo));
    ESP_ERROR_CHECK(esp_netif_dhcps_start(s_apNetif));

    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &apConfig));
    const esp_err_t startErr = esp_wifi_start();
    if (startErr != ESP_OK && startErr != ESP_ERR_WIFI_CONN) {
        ESP_LOGE(kLogTag, "esp_wifi_start AP failed: %s", esp_err_to_name(startErr));
        s_apActive = false;
        return false;
    }

    // SoftAP TX ~8.5 dBm (34 quarter-dBm), matching prior WIFI_POWER_8_5dBm.
    esp_wifi_set_max_tx_power(34);

    s_apActive = true;
    s_staEnabledAtBoot = false;
    s_staGotIp = false;
    s_lastApRestartMs = nowMs();
    ESP_LOGI(kLogTag, "AP %s IP %s", ssid, WIFI_DEFAULT_AP_IP);
    return true;
}

static bool applyStaConfig(void) {
    wifi_config_t staConfig = {};
    strncpy(reinterpret_cast<char *>(staConfig.sta.ssid), s_staSsid, sizeof(staConfig.sta.ssid) - 1);
    strncpy(
        reinterpret_cast<char *>(staConfig.sta.password),
        s_staPassword,
        sizeof(staConfig.sta.password) - 1
    );
    staConfig.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    // IDF 5.5+: esp_wifi_set_config returns ESP_ERR_WIFI_STATE while STA is
    // connecting (breaking change). Never ESP_ERROR_CHECK-abort the host for that.
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &staConfig);
    if (err == ESP_ERR_WIFI_STATE) {
        ESP_LOGW(kLogTag, "STA set_config while connecting; disconnect then retry");
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(100));
        err = esp_wifi_set_config(WIFI_IF_STA, &staConfig);
    }
    if (err != ESP_OK) {
        ESP_LOGE(kLogTag, "esp_wifi_set_config STA failed: %s", esp_err_to_name(err));
        return false;
    }
    applyStaRadio();
    return true;
}

static void beginStaJoin(void) {
    // Reconnect path only. Initial join is WIFI_EVENT_STA_START → connect after
    // startSta() already applied config (calling set_config+connect here races
    // the START handler and aborts on ESP_ERR_WIFI_STATE under IDF 5.5).
    if (!applyStaConfig()) {
        return;
    }
    const esp_err_t err = esp_wifi_connect();
    if (err != ESP_OK && err != ESP_ERR_WIFI_CONN) {
        ESP_LOGW(kLogTag, "esp_wifi_connect: %s", esp_err_to_name(err));
    }
}

static void startSta(void) {
    ESP_LOGI(kLogTag, "Starting STA to '%s'", s_staSsid);
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    vTaskDelay(pdMS_TO_TICKS(200));
    if (!applyStaConfig()) {
        return;
    }
    s_staEnabledAtBoot = true;
    s_apActive = false;
    const esp_err_t startErr = esp_wifi_start();
    if (startErr != ESP_OK && startErr != ESP_ERR_WIFI_CONN) {
        ESP_LOGE(kLogTag, "esp_wifi_start STA failed: %s", esp_err_to_name(startErr));
        return;
    }
    // Do not beginStaJoin() here: STA_START handler calls esp_wifi_connect().
}

static void onWifiEvent(void * /*arg*/, esp_event_base_t eventBase, int32_t eventId, void *eventData) {
    if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_STA_START) {
        if (s_staEnabledAtBoot && !s_apActive) {
            esp_wifi_connect();
        }
        return;
    }
    if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *disconnected =
            static_cast<wifi_event_sta_disconnected_t *>(eventData);
        ESP_LOGW(
            kLogTag,
            "STA disconnected reason=%u",
            disconnected != nullptr ? disconnected->reason : 0
        );
        s_staGotIp = false;
        requestStaWebRebind("STA disconnect/lost IP");
        return;
    }
    if (eventBase == IP_EVENT && eventId == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *event = static_cast<ip_event_got_ip_t *>(eventData);
        ESP_LOGI(
            kLogTag,
            "STA got IP " IPSTR,
            IP2STR(&event->ip_info.ip)
        );
        s_staGotIp = true;
        s_staWasConnected = true;
        s_staBootJoinPending = false;
        requestStaWebRebind("STA got IP");
        startNtp();
    }
}

static void startNtp(void) {
    static bool s_ntpStarted = false;
    if (s_ntpStarted) {
        return;
    }
    s_ntpStarted = true;
    int offsetMin = 0;
    SettingsManager *settings = hostProductSettingsManager();
    if (settings != nullptr) {
        offsetMin = settings->timeZoneUtcOffsetMin();
    }
    const int hours = offsetMin / 60;
    const int minsAbs = offsetMin >= 0 ? (offsetMin % 60) : (-(offsetMin % 60));
    char tz[24];
    if (minsAbs == 0) {
        snprintf(tz, sizeof(tz), "UTC%+d", -hours);
    } else {
        snprintf(tz, sizeof(tz), "UTC%+d:%02d", -hours, minsAbs);
    }
    setenv("TZ", tz, 1);
    tzset();
    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.nist.gov");
    hostWallClockArmNtpSyncNotification();
    esp_sntp_init();
    ESP_LOGI(kLogTag, "NTP started TZ=%s", tz);
}

static void initWifiStack(const char *hostname) {
    if (s_wifiInited) {
        return;
    }
    ensureNvs();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_apNetif = esp_netif_create_default_wifi_ap();
    s_staNetif = esp_netif_create_default_wifi_sta();
    if (hostname != nullptr && hostname[0] != '\0' && s_staNetif != nullptr) {
        esp_netif_set_hostname(s_staNetif, hostname);
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &onWifiEvent, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &onWifiEvent, nullptr));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
    s_wifiInited = true;
}

void hostWifiBeginS3(bool forceAp, const char *staSsid, const char *staPassword, const char *hostname) {
    initWifiStack(hostname != nullptr ? hostname : WIFI_DEFAULT_DEVICE_NAME);

    const esp_reset_reason_t resetReason = esp_reset_reason();
    const bool coldStart =
        resetReason == ESP_RST_POWERON || resetReason == ESP_RST_BROWNOUT;
    vTaskDelay(pdMS_TO_TICKS(coldStart ? 150 : 800));

    const bool haveStaSsid = staSsid != nullptr && staSsid[0] != '\0';
    if (forceAp || !haveStaSsid) {
        startAp(false);
        return;
    }

    strncpy(s_staSsid, staSsid, sizeof(s_staSsid) - 1);
    if (staPassword != nullptr) {
        strncpy(s_staPassword, staPassword, sizeof(s_staPassword) - 1);
    } else {
        s_staPassword[0] = '\0';
    }
    startSta();
    s_staBootJoinPending = true;
    s_staBootJoinStartedMs = nowMs();
}

bool hostWifiIsApModeS3(void) {
    return s_apActive;
}

bool hostWifiIsStaConnectedS3(void) {
    return s_staGotIp;
}

bool hostWifiHasUsableInterfaceS3(void) {
    if (hostWifiIsStaConnectedS3()) {
        return true;
    }
    return s_apActive;
}

void hostWifiUpdateS3(void) {
    if (s_apActive) {
        wifi_mode_t mode = WIFI_MODE_NULL;
        esp_wifi_get_mode(&mode);
        const bool apUp = mode == WIFI_MODE_AP || mode == WIFI_MODE_APSTA;
        if (!apUp && (nowMs() - s_lastApRestartMs) >= kApRestartMs) {
            ESP_LOGE(kLogTag, "AP dropped; restarting");
            startAp(s_recoveryApIdentity);
        }
        return;
    }

    if (!s_staEnabledAtBoot) {
        return;
    }

    if (s_staBootJoinPending) {
        if (hostWifiIsStaConnectedS3()) {
            s_staWasConnected = true;
            s_staBootJoinPending = false;
        } else if ((nowMs() - s_staBootJoinStartedMs) >= kStaJoinTimeoutMs) {
            ESP_LOGW(kLogTag, "STA join failed; starting recovery AP");
            s_staBootJoinPending = false;
            startAp(true);
            return;
        }
    }

    const bool connected = hostWifiIsStaConnectedS3();
    if (!connected && s_staWasConnected) {
        ESP_LOGW(kLogTag, "STA disconnected; reconnecting");
        requestStaWebRebind("polled STA disconnect");
        s_lastStaReconnectMs = nowMs();
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(100));
        beginStaJoin();
    }
    runPendingStaWebRebind(connected);
    s_staWasConnected = connected;

    // Skip while first boot join is in progress — periodic reconnect would
    // re-enter set_config while STA_START's connect is still running.
    if (!connected
        && !s_staBootJoinPending
        && (nowMs() - s_lastStaReconnectMs) >= kStaReconnectMs) {
        s_lastStaReconnectMs = nowMs();
        beginStaJoin();
    }
}

bool hostWifiCopyStaMacS3(uint8_t macOut[6]) {
    if (macOut == nullptr) {
        return false;
    }
    return esp_wifi_get_mac(WIFI_IF_STA, macOut) == ESP_OK;
}

bool hostWifiStaRssiDbmS3(int8_t *rssiDbmOut) {
    if (rssiDbmOut == nullptr || !s_staGotIp) {
        return false;
    }
    wifi_ap_record_t apInfo = {};
    if (esp_wifi_sta_get_ap_info(&apInfo) != ESP_OK) {
        return false;
    }
    *rssiDbmOut = apInfo.rssi;
    return true;
}

bool hostWifiCopyLocalIpS3(uint8_t octetsOut[4]) {
    if (octetsOut == nullptr) {
        return false;
    }
    esp_netif_t *netif = nullptr;
    if (s_staGotIp && s_staNetif != nullptr) {
        netif = s_staNetif;
    } else if (s_apActive && s_apNetif != nullptr) {
        netif = s_apNetif;
    }
    if (netif == nullptr) {
        return false;
    }
    esp_netif_ip_info_t ipInfo = {};
    if (esp_netif_get_ip_info(netif, &ipInfo) != ESP_OK || ipInfo.ip.addr == 0) {
        return false;
    }
    const uint32_t addr = ipInfo.ip.addr;
    octetsOut[0] = (uint8_t)(addr & 0xFF);
    octetsOut[1] = (uint8_t)((addr >> 8) & 0xFF);
    octetsOut[2] = (uint8_t)((addr >> 16) & 0xFF);
    octetsOut[3] = (uint8_t)((addr >> 24) & 0xFF);
    return true;
}

bool hostWifiSetModeInt(int mode) {
    if (!s_wifiInited) {
        return false;
    }
    wifi_mode_t espMode = WIFI_MODE_NULL;
    if (mode == 1) {
        espMode = WIFI_MODE_STA;
    } else if (mode == 2) {
        espMode = WIFI_MODE_AP;
    } else if (mode == 3) {
        espMode = WIFI_MODE_APSTA;
    } else if (mode != 0) {
        return false;
    }
    return esp_wifi_set_mode(espMode) == ESP_OK;
}

bool hostWifiDisconnect(void) {
    if (!s_wifiInited) {
        return false;
    }
    return esp_wifi_disconnect() == ESP_OK;
}

int hostWifiGetModeInt(void) {
    if (!s_wifiInited) {
        return 0;
    }
    wifi_mode_t mode = WIFI_MODE_NULL;
    if (esp_wifi_get_mode(&mode) != ESP_OK) {
        return 0;
    }
    if (mode == WIFI_MODE_STA) {
        return 1;
    }
    if (mode == WIFI_MODE_AP) {
        return 2;
    }
    if (mode == WIFI_MODE_APSTA) {
        return 3;
    }
    return 0;
}

bool hostWifiCopySoftApIp(uint8_t octetsOut[4]) {
    if (octetsOut == nullptr || s_apNetif == nullptr || !s_apActive) {
        return false;
    }
    esp_netif_ip_info_t ipInfo = {};
    if (esp_netif_get_ip_info(s_apNetif, &ipInfo) != ESP_OK || ipInfo.ip.addr == 0) {
        return false;
    }
    const uint32_t addr = ipInfo.ip.addr;
    octetsOut[0] = (uint8_t)(addr & 0xFF);
    octetsOut[1] = (uint8_t)((addr >> 8) & 0xFF);
    octetsOut[2] = (uint8_t)((addr >> 16) & 0xFF);
    octetsOut[3] = (uint8_t)((addr >> 24) & 0xFF);
    return true;
}

#endif
