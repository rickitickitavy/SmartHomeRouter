#pragma once

#if defined(BOARD_ROLE_HOST)

#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

// Call once early after boot (before history restore preferrably after timekeeping is up).
void hostWallClockNoteBootRetention(void);

// SNTP sync notification / completed poll.
void hostWallClockMarkNtpSynced(void);
bool hostWallClockNtpSynced(void);
// Manual set allowed when NTP has not completed this boot.
bool hostWallClockNtpAccessible(void);

// Operator manual set (only when NTP not accessible).
bool hostWallClockSetManualUnix(time_t unixSec);

// Trustworthy for history: NTP sync, manual set, or retained sane RTC after soft reboot.
bool hostWallClockIsTrustworthy(void);

// Register SNTP sync notification (call once when starting NTP).
void hostWallClockArmNtpSyncNotification(void);

#ifdef __cplusplus
}
#endif

#endif
