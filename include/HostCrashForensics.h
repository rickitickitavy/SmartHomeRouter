#pragma once

#if defined(BOARD_ROLE_HOST)

#include <stddef.h>
#include <stdint.h>

// Host crash forensics: retained, allocation-free record of the previous boot
// (reset cause, uptime, CPU1 stall episodes, phase breadcrumbs) plus read-only
// access to the flash coredump partition. See
// openspec/changes/add-host-crash-forensics for the design.
//
// Recording never logs and never allocates; every retained read validates the
// magic, version, checksum, and index bounds before it is used.

enum HostForensicsCode : uint16_t {
    HOST_FORENSICS_NONE = 0,
    HOST_FORENSICS_BOOT = 1,

    HOST_FORENSICS_HISTORY_PERSIST_START = 10,
    HOST_FORENSICS_HISTORY_PERSIST_END = 11,
    HOST_FORENSICS_HISTORY_RESTORE_START = 12,
    HOST_FORENSICS_HISTORY_RESTORE_END = 13,

    // I/O session of the SD card. mount/unmount/remount are the raw FS calls;
    // the transaction marks span the mounted session (remount/mount to unmount).
    HOST_FORENSICS_SD_MOUNT_START = 20,
    HOST_FORENSICS_SD_MOUNT_END = 21,
    HOST_FORENSICS_SD_UNMOUNT_START = 22,
    HOST_FORENSICS_SD_UNMOUNT_END = 23,
    HOST_FORENSICS_SD_REMOUNT_START = 24,
    HOST_FORENSICS_SD_REMOUNT_END = 25,
    HOST_FORENSICS_SD_TRANSACTION_START = 26,
    HOST_FORENSICS_SD_TRANSACTION_END = 27,

    HOST_FORENSICS_FULL_BACKUP_START = 30,
    HOST_FORENSICS_FULL_BACKUP_END = 31,
    HOST_FORENSICS_CAMERA_FETCH_START = 32,
    HOST_FORENSICS_CAMERA_FETCH_END = 33,

    HOST_FORENSICS_BROKER_PUMP_START = 40,
    HOST_FORENSICS_BROKER_PUMP_END = 41,

    HOST_FORENSICS_ZIGBEE_STATUS_START = 50,
    HOST_FORENSICS_ZIGBEE_STATUS_END = 51
};

// Human-readable name used only by the boot report / diagnostics payload, never
// on the recording path.
const char *hostForensicsCodeName(uint16_t code);

struct HostForensicsEpisodeView {
    uint32_t startMs;
    uint32_t endMs;
    uint16_t gapMs;
    uint16_t lastCode;
    uint16_t count;
    bool complete;
};

struct HostForensicsSnapshot {
    // True when the previous boot left a valid retained record.
    bool recordValid;
    uint32_t bootCount;
    uint32_t lastUptimeMs;
    uint16_t stallCount;
    uint16_t worstGapMs;
    uint8_t episodeCount;
    HostForensicsEpisodeView episodes[8];
    uint8_t onsetCount;
    uint16_t onsetCodes[8];
    // Current boot's reset cause (how the previous boot ended).
    int resetReason;
    uint32_t resetRawCore0;
    uint32_t resetRawCore1;
};

// First statement of app_main: validates the retained record, copies the
// previous boot's snapshot into RAM, then starts a fresh record for this boot.
void hostForensicsEarlyInit();

// Once logging/product init is ready: prints the previous-boot summary, the
// current reset cause, and the one-shot interrupt inventory.
void hostForensicsReportBoot();

// After services begin: starts the CPU1 heartbeat + CPU0 stall monitor.
// Returns false when stall monitoring could not be started.
bool hostForensicsStartMonitors();

// ~200 ns, allocation-free, safe from any task.
void hostForensicsMark(uint16_t code, uint16_t arg = 0);

// Persists the current uptime into the retained record (called by the monitor,
// <= 5 s cadence).
void hostForensicsNoteUptime();

// Previous-boot diagnostics + current reset cause.
bool hostForensicsSnapshot(HostForensicsSnapshot *out);

const char *hostForensicsResetReasonLabel();

// Coredump partition availability/size and bounded raw reads. Never erases.
bool hostForensicsCoredumpInfo(uint32_t *outSize);
bool hostForensicsCoredumpRead(uint32_t offset, void *destination, size_t length);

// RAII breadcrumb span: marks start on construction and end on destruction, so
// every early return still closes the phase.
class HostForensicsScope {
public:
    HostForensicsScope(uint16_t startCode, uint16_t endCode, uint16_t arg = 0)
        : endCode(endCode), markArg(arg) {
        hostForensicsMark(startCode, arg);
    }
    ~HostForensicsScope() {
        hostForensicsMark(endCode, markArg);
    }
    HostForensicsScope(const HostForensicsScope &) = delete;
    HostForensicsScope &operator=(const HostForensicsScope &) = delete;

private:
    uint16_t endCode;
    uint16_t markArg;
};

#endif  // BOARD_ROLE_HOST
