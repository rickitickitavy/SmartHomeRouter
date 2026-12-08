#include "HostWallClock.h"

#if defined(BOARD_ROLE_HOST)

#include "HistoryStore.h"

#include "esp_log.h"
#include "esp_sntp.h"

#include <sys/time.h>

static const char *kLogTag = "host_time";

static bool s_bootRetentionChecked = false;
static bool s_bootRetainedSane = false;
static bool s_ntpSynced = false;
static bool s_manualSet = false;

void hostWallClockNoteBootRetention(void) {
    if (s_bootRetentionChecked) {
        return;
    }
    s_bootRetentionChecked = true;
    const time_t nowUnix = time(nullptr);
    s_bootRetainedSane = HistoryStore::clockIsSane(nowUnix);
    if (s_bootRetainedSane) {
        ESP_LOGI(kLogTag, "Boot wall clock looks retained (unix=%lld)", (long long)nowUnix);
    }
}

void hostWallClockMarkNtpSynced(void) {
    s_ntpSynced = true;
    ESP_LOGI(kLogTag, "NTP sync marked complete");
}

bool hostWallClockNtpSynced(void) {
    if (s_ntpSynced) {
        return true;
    }
    if (esp_sntp_enabled() && esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) {
        s_ntpSynced = true;
        return true;
    }
    return false;
}

bool hostWallClockNtpAccessible(void) {
    return hostWallClockNtpSynced();
}

bool hostWallClockSetManualUnix(time_t unixSec) {
    if (hostWallClockNtpAccessible()) {
        return false;
    }
    if (!HistoryStore::clockIsSane(unixSec)) {
        return false;
    }
    struct timeval timeValue = {};
    timeValue.tv_sec = unixSec;
    timeValue.tv_usec = 0;
    if (settimeofday(&timeValue, nullptr) != 0) {
        return false;
    }
    s_manualSet = true;
    ESP_LOGI(kLogTag, "Manual wall clock set unix=%lld", (long long)unixSec);
    return true;
}

bool hostWallClockIsTrustworthy(void) {
    hostWallClockNoteBootRetention();
    if (hostWallClockNtpSynced() || s_manualSet) {
        return true;
    }
    return s_bootRetainedSane && HistoryStore::clockIsSane(time(nullptr));
}

static void onNtpSyncNotification(struct timeval *timeValue) {
    (void)timeValue;
    hostWallClockMarkNtpSynced();
}

void hostWallClockArmNtpSyncNotification(void) {
    esp_sntp_set_time_sync_notification_cb(&onNtpSyncNotification);
}

#endif
