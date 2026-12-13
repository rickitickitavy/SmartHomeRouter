#include "HostCrashForensics.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "Logger.h"

#include "esp_attr.h"
#include "esp_core_dump.h"
#include "esp_intr_alloc.h"
#include "esp_partition.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <stdio.h>
#include <string.h>

namespace {

constexpr uint32_t kRecordMagic = 0x48434652u;  // "HCFR"
constexpr uint16_t kRecordVersion = 1;

constexpr size_t kMaxBreadcrumbs = 64;
constexpr size_t kMaxEpisodes = 8;
constexpr size_t kMaxOnset = 8;

constexpr uint32_t kHeartbeatPeriodMs = 10;
constexpr uint32_t kMonitorPeriodMs = 25;
constexpr uint32_t kStallThresholdMs = 120;
constexpr uint32_t kUptimePersistMs = 5000;

struct Header {
    uint32_t magic;
    uint16_t version;
    uint16_t headerSize;
    uint32_t metaCheck;
    uint32_t bootCount;
    uint32_t lastUptimeMs;
    uint16_t stallTotal;
    uint16_t worstGapMs;
    uint16_t crumbHead;
    uint16_t crumbCount;
    uint16_t episodeHead;
    uint16_t episodeCount;
    uint16_t onsetCount;
    uint16_t onsetCodes[kMaxOnset];
};

struct Breadcrumb {
    uint16_t code;
    uint16_t arg;
    uint32_t tMs;
    uint32_t check;
};

struct Episode {
    uint32_t startMs;
    uint32_t endMs;
    uint16_t gapMs;
    uint16_t lastCode;
    uint16_t count;
    uint8_t complete;
    uint8_t reserved;
    uint32_t check;
};

struct Record {
    Header header;
    Breadcrumb crumbs[kMaxBreadcrumbs];
    Episode episodes[kMaxEpisodes];
};

// Survives software and watchdog resets, lost on power-on. Fixed size, no heap.
RTC_NOINIT_ATTR static Record s_record;
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

// Previous boot's validated evidence, copied to normal RAM at early init so the
// new boot can reset the retained area without losing the report.
struct PreviousSnapshot {
    bool valid;
    uint32_t bootCount;
    uint32_t lastUptimeMs;
    uint16_t stallTotal;
    uint16_t worstGapMs;
    uint8_t episodeCount;
    Episode episodes[kMaxEpisodes];
    uint8_t onsetCount;
    uint16_t onsetCodes[kMaxOnset];
};
PreviousSnapshot s_prev;

bool s_heartbeatReady = false;
bool s_monitorsStarted = false;
bool s_inventoryPrinted = false;
uint8_t s_openEpisodeIndex = 0;
volatile uint32_t s_heartbeatCounter = 0;
volatile uint32_t s_heartbeatMs = 0;

uint32_t fnv1a(const void *data, size_t length) {
    const uint8_t *bytes = static_cast<const uint8_t *>(data);
    uint32_t hash = 2166136261u;
    for (size_t index = 0; index < length; index++) {
        hash ^= bytes[index];
        hash *= 16777619u;
    }
    return hash;
}

uint32_t headerChecksum(const Header &header) {
    Header copy = header;
    copy.metaCheck = 0;
    return fnv1a(&copy, sizeof(copy));
}

uint32_t crumbChecksum(const Breadcrumb &crumb) {
    return fnv1a(&crumb, offsetof(Breadcrumb, check));
}

uint32_t episodeChecksum(const Episode &episode) {
    Episode copy = episode;
    copy.check = 0;
    return fnv1a(&copy, sizeof(copy));
}

bool crumbValid(const Breadcrumb &crumb) {
    return crumb.check != 0 && crumb.check == crumbChecksum(crumb);
}

bool episodeValid(const Episode &episode) {
    return episode.check != 0 && episode.check == episodeChecksum(episode);
}

bool headerIndicesValid(const Header &header) {
    return header.crumbHead < kMaxBreadcrumbs && header.crumbCount <= kMaxBreadcrumbs
        && header.episodeHead < kMaxEpisodes && header.episodeCount <= kMaxEpisodes
        && header.onsetCount <= kMaxOnset;
}

bool retainedRecordValid() {
    const Header &header = s_record.header;
    if (header.magic != kRecordMagic || header.version != kRecordVersion
        || header.headerSize != sizeof(Header)) {
        return false;
    }
    if (header.metaCheck != headerChecksum(header)) {
        return false;
    }
    return headerIndicesValid(header);
}

uint32_t nowMs() {
    return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

uint16_t clampGap(uint32_t gapMs) {
    return gapMs > 0xFFFFu ? 0xFFFFu : static_cast<uint16_t>(gapMs);
}

uint16_t latestBreadcrumbCodeLocked() {
    const Header &header = s_record.header;
    if (header.crumbCount == 0) {
        return HOST_FORENSICS_NONE;
    }
    const size_t index =
        (header.crumbHead + kMaxBreadcrumbs - 1u) % kMaxBreadcrumbs;
    const Breadcrumb &crumb = s_record.crumbs[index];
    return crumbValid(crumb) ? crumb.code : HOST_FORENSICS_NONE;
}

void captureOnsetLocked() {
    Header &header = s_record.header;
    header.onsetCount = 0;
    size_t count = header.crumbCount;
    if (count > kMaxOnset) {
        count = kMaxOnset;
    }
    for (size_t index = 0; index < count; index++) {
        const size_t slot =
            (header.crumbHead + kMaxBreadcrumbs - count + index) % kMaxBreadcrumbs;
        const Breadcrumb &crumb = s_record.crumbs[slot];
        header.onsetCodes[index] = crumbValid(crumb) ? crumb.code : HOST_FORENSICS_NONE;
    }
    header.onsetCount = static_cast<uint16_t>(count);
}

void copyPreviousLocked() {
    memset(&s_prev, 0, sizeof(s_prev));
    const Header &header = s_record.header;
    s_prev.valid = true;
    s_prev.bootCount = header.bootCount;
    s_prev.lastUptimeMs = header.lastUptimeMs;
    s_prev.stallTotal = header.stallTotal;
    s_prev.worstGapMs = header.worstGapMs;
    s_prev.onsetCount = header.onsetCount;
    for (size_t index = 0; index < s_prev.onsetCount && index < kMaxOnset; index++) {
        s_prev.onsetCodes[index] = header.onsetCodes[index];
    }
    // Newest episode first; validated individually so one torn slot cannot hide
    // the others.
    for (size_t index = 0; index < header.episodeCount; index++) {
        const size_t slot =
            (header.episodeHead + kMaxEpisodes - 1u - index) % kMaxEpisodes;
        const Episode &episode = s_record.episodes[slot];
        if (!episodeValid(episode)) {
            continue;
        }
        if (s_prev.episodeCount < kMaxEpisodes) {
            s_prev.episodes[s_prev.episodeCount++] = episode;
        }
    }
}

void startFreshRecordLocked(bool havePrevious) {
    const uint32_t nextBootCount = havePrevious ? s_prev.bootCount + 1u : 1u;
    memset(&s_record, 0, sizeof(s_record));
    Header &header = s_record.header;
    header.magic = kRecordMagic;
    header.version = kRecordVersion;
    header.headerSize = sizeof(Header);
    header.bootCount = nextBootCount;
    header.metaCheck = headerChecksum(header);
}

void openEpisode(uint32_t startMs, uint32_t now) {
    portENTER_CRITICAL(&s_mux);
    Header &header = s_record.header;
    if (header.magic != kRecordMagic) {
        portEXIT_CRITICAL(&s_mux);
        return;
    }
    Episode &episode = s_record.episodes[header.episodeHead];
    episode.startMs = startMs;
    episode.endMs = now;
    episode.gapMs = clampGap(now - startMs);
    episode.lastCode = latestBreadcrumbCodeLocked();
    episode.count = 1;
    episode.complete = 0;
    episode.reserved = 0;
    episode.check = episodeChecksum(episode);
    s_openEpisodeIndex = header.episodeHead;
    captureOnsetLocked();
    header.episodeHead = static_cast<uint16_t>((header.episodeHead + 1u) % kMaxEpisodes);
    if (header.episodeCount < kMaxEpisodes) {
        header.episodeCount++;
    }
    if (header.stallTotal < 0xFFFFu) {
        header.stallTotal++;
    }
    if (episode.gapMs > header.worstGapMs) {
        header.worstGapMs = episode.gapMs;
    }
    header.metaCheck = headerChecksum(header);
    portEXIT_CRITICAL(&s_mux);
}

void updateEpisode(uint32_t now) {
    portENTER_CRITICAL(&s_mux);
    Header &header = s_record.header;
    if (header.magic != kRecordMagic) {
        portEXIT_CRITICAL(&s_mux);
        return;
    }
    Episode &episode = s_record.episodes[s_openEpisodeIndex];
    episode.endMs = now;
    episode.gapMs = clampGap(now - episode.startMs);
    if (episode.count < 0xFFFFu) {
        episode.count++;
    }
    episode.complete = 0;
    episode.check = episodeChecksum(episode);
    if (episode.gapMs > header.worstGapMs) {
        header.worstGapMs = episode.gapMs;
    }
    header.metaCheck = headerChecksum(header);
    portEXIT_CRITICAL(&s_mux);
}

void closeEpisode(uint32_t endMs) {
    portENTER_CRITICAL(&s_mux);
    Header &header = s_record.header;
    if (header.magic != kRecordMagic) {
        portEXIT_CRITICAL(&s_mux);
        return;
    }
    Episode &episode = s_record.episodes[s_openEpisodeIndex];
    episode.endMs = endMs;
    episode.gapMs = clampGap(endMs - episode.startMs);
    episode.complete = 1;
    episode.check = episodeChecksum(episode);
    if (episode.gapMs > header.worstGapMs) {
        header.worstGapMs = episode.gapMs;
    }
    header.metaCheck = headerChecksum(header);
    portEXIT_CRITICAL(&s_mux);
}

void heartbeatTask(void * /*argument*/) {
    for (;;) {
        s_heartbeatMs = nowMs();
        s_heartbeatCounter = s_heartbeatCounter + 1u;
        vTaskDelay(pdMS_TO_TICKS(kHeartbeatPeriodMs));
    }
}

void monitorTask(void * /*argument*/) {
    uint32_t lastSeen = s_heartbeatCounter;
    uint32_t lastProgressMs = nowMs();
    uint32_t lastUptimeMs = lastProgressMs;
    bool episodeOpen = false;
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(kMonitorPeriodMs));
        const uint32_t now = nowMs();
        const uint32_t seen = s_heartbeatCounter;
        if (!s_heartbeatReady) {
            // Stall recording disabled; uptime persistence still works.
        } else if (seen != lastSeen) {
            lastSeen = seen;
            lastProgressMs = s_heartbeatMs;
            if (episodeOpen) {
                closeEpisode(lastProgressMs);
                episodeOpen = false;
            }
        } else if (!episodeOpen) {
            if ((now - lastProgressMs) >= kStallThresholdMs) {
                openEpisode(lastProgressMs, now);
                episodeOpen = true;
            }
        } else {
            updateEpisode(now);
        }
        if ((now - lastUptimeMs) >= kUptimePersistMs) {
            lastUptimeMs = now;
            hostForensicsNoteUptime();
        }
    }
}

const esp_partition_t *coredumpPartition() {
    return esp_partition_find_first(
        ESP_PARTITION_TYPE_DATA,
        ESP_PARTITION_SUBTYPE_DATA_COREDUMP,
        nullptr
    );
}

}  // namespace

const char *hostForensicsCodeName(uint16_t code) {
    switch (code) {
        case HOST_FORENSICS_BOOT:
            return "BOOT";
        case HOST_FORENSICS_HISTORY_PERSIST_START:
            return "HISTORY_PERSIST_START";
        case HOST_FORENSICS_HISTORY_PERSIST_END:
            return "HISTORY_PERSIST_END";
        case HOST_FORENSICS_HISTORY_RESTORE_START:
            return "HISTORY_RESTORE_START";
        case HOST_FORENSICS_HISTORY_RESTORE_END:
            return "HISTORY_RESTORE_END";
        case HOST_FORENSICS_SD_MOUNT_START:
            return "SD_MOUNT_START";
        case HOST_FORENSICS_SD_MOUNT_END:
            return "SD_MOUNT_END";
        case HOST_FORENSICS_SD_UNMOUNT_START:
            return "SD_UNMOUNT_START";
        case HOST_FORENSICS_SD_UNMOUNT_END:
            return "SD_UNMOUNT_END";
        case HOST_FORENSICS_SD_REMOUNT_START:
            return "SD_REMOUNT_START";
        case HOST_FORENSICS_SD_REMOUNT_END:
            return "SD_REMOUNT_END";
        case HOST_FORENSICS_SD_TRANSACTION_START:
            return "SD_TRANSACTION_START";
        case HOST_FORENSICS_SD_TRANSACTION_END:
            return "SD_TRANSACTION_END";
        case HOST_FORENSICS_FULL_BACKUP_START:
            return "FULL_BACKUP_START";
        case HOST_FORENSICS_FULL_BACKUP_END:
            return "FULL_BACKUP_END";
        case HOST_FORENSICS_CAMERA_FETCH_START:
            return "CAMERA_FETCH_START";
        case HOST_FORENSICS_CAMERA_FETCH_END:
            return "CAMERA_FETCH_END";
        case HOST_FORENSICS_BROKER_PUMP_START:
            return "BROKER_PUMP_START";
        case HOST_FORENSICS_BROKER_PUMP_END:
            return "BROKER_PUMP_END";
        case HOST_FORENSICS_ZIGBEE_STATUS_START:
            return "ZIGBEE_STATUS_START";
        case HOST_FORENSICS_ZIGBEE_STATUS_END:
            return "ZIGBEE_STATUS_END";
        case HOST_FORENSICS_NONE:
        default:
            return "NONE";
    }
}

void hostForensicsEarlyInit() {
    // A power-on does not preserve RTC memory; treat it as no previous record.
    const bool powerOn = esp_reset_reason() == ESP_RST_POWERON;
    const bool valid = !powerOn && retainedRecordValid();
    if (valid) {
        copyPreviousLocked();
    } else {
        memset(&s_prev, 0, sizeof(s_prev));
    }
    startFreshRecordLocked(valid);
}

void hostForensicsReportBoot() {
    char line[192];
    const int rawCore0 = static_cast<int>(esp_rom_get_reset_reason(0));
    const int rawCore1 = static_cast<int>(esp_rom_get_reset_reason(1));
    snprintf(
        line,
        sizeof(line),
        "boot forensics: reset=%s raw core0=%d core1=%d",
        hostForensicsResetReasonLabel(),
        rawCore0,
        rawCore1
    );
    LOGGER.info(line);

    if (s_prev.valid) {
        snprintf(
            line,
            sizeof(line),
            "boot forensics: previous uptime=%lu ms boots=%lu stalls=%u worst=%u ms",
            static_cast<unsigned long>(s_prev.lastUptimeMs),
            static_cast<unsigned long>(s_prev.bootCount),
            static_cast<unsigned>(s_prev.stallTotal),
            static_cast<unsigned>(s_prev.worstGapMs)
        );
        LOGGER.info(line);
        const size_t count = s_prev.episodeCount;
        for (size_t index = 0; index < count; index++) {
            const Episode &episode = s_prev.episodes[index];
            snprintf(
                line,
                sizeof(line),
                "boot forensics: stall %u/%u at %lu-%lu ms gap=%u ms %s phase=%s",
                static_cast<unsigned>(index + 1u),
                static_cast<unsigned>(count),
                static_cast<unsigned long>(episode.startMs),
                static_cast<unsigned long>(episode.endMs),
                static_cast<unsigned>(episode.gapMs),
                episode.complete ? "recovered" : "unrecovered",
                hostForensicsCodeName(episode.lastCode)
            );
            LOGGER.info(line);
        }
        if (s_prev.onsetCount > 0) {
            char phases[128];
            size_t used = 0;
            phases[0] = '\0';
            for (size_t index = 0; index < s_prev.onsetCount; index++) {
                const char *name = hostForensicsCodeName(s_prev.onsetCodes[index]);
                const int written = snprintf(
                    phases + used,
                    sizeof(phases) - used,
                    "%s%s",
                    used > 0 ? " -> " : "",
                    name
                );
                if (written <= 0 || static_cast<size_t>(written) >= sizeof(phases) - used) {
                    break;
                }
                used += static_cast<size_t>(written);
            }
            snprintf(line, sizeof(line), "boot forensics: onset phases: %s", phases);
            LOGGER.info(line);
        }
    } else {
        LOGGER.info("boot forensics: no valid retained record (fresh boot)");
    }

    if (!s_inventoryPrinted) {
        s_inventoryPrinted = true;
        // One-shot inventory: a level >= 2 handler on CPU1 is the only software
        // mechanism that can block the level-1 SysTick the INT_WDT punishes.
        esp_intr_dump(stdout);
        fflush(stdout);
    }
}

bool hostForensicsStartMonitors() {
    if (s_monitorsStarted) {
        return true;
    }
    s_monitorsStarted = true;

    const BaseType_t heartbeatCreated = xTaskCreatePinnedToCore(
        heartbeatTask,
        "hostHbfs",
        1536,
        nullptr,
        configMAX_PRIORITIES - 2,
        nullptr,
        1
    );
    if (heartbeatCreated == pdPASS) {
        s_heartbeatReady = true;
    } else {
        s_heartbeatReady = false;
        LOGGER.warning("forensics: CPU1 heartbeat task creation failed; stall recording disabled");
    }

    const BaseType_t monitorCreated = xTaskCreatePinnedToCore(
        monitorTask,
        "hostMbfs",
        2048,
        nullptr,
        4,
        nullptr,
        0
    );
    if (monitorCreated != pdPASS) {
        LOGGER.warning("forensics: stall monitor task creation failed");
        return false;
    }
    return s_heartbeatReady;
}

void hostForensicsMark(uint16_t code, uint16_t arg) {
    if (code == HOST_FORENSICS_NONE) {
        return;
    }
    const uint32_t now = nowMs();
    portENTER_CRITICAL(&s_mux);
    Header &header = s_record.header;
    if (header.magic == kRecordMagic) {
        Breadcrumb &crumb = s_record.crumbs[header.crumbHead];
        crumb.code = code;
        crumb.arg = arg;
        crumb.tMs = now;
        crumb.check = crumbChecksum(crumb);
        header.crumbHead = static_cast<uint16_t>((header.crumbHead + 1u) % kMaxBreadcrumbs);
        if (header.crumbCount < kMaxBreadcrumbs) {
            header.crumbCount++;
        }
        header.metaCheck = headerChecksum(header);
    }
    portEXIT_CRITICAL(&s_mux);
}

void hostForensicsNoteUptime() {
    const uint32_t now = nowMs();
    portENTER_CRITICAL(&s_mux);
    Header &header = s_record.header;
    if (header.magic == kRecordMagic) {
        header.lastUptimeMs = now;
        header.metaCheck = headerChecksum(header);
    }
    portEXIT_CRITICAL(&s_mux);
}

bool hostForensicsSnapshot(HostForensicsSnapshot *out) {
    if (out == nullptr) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->resetReason = static_cast<int>(esp_reset_reason());
    out->resetRawCore0 = static_cast<uint32_t>(esp_rom_get_reset_reason(0));
    out->resetRawCore1 = static_cast<uint32_t>(esp_rom_get_reset_reason(1));
    out->recordValid = s_prev.valid;
    if (!s_prev.valid) {
        return true;
    }
    out->bootCount = s_prev.bootCount;
    out->lastUptimeMs = s_prev.lastUptimeMs;
    out->stallCount = s_prev.stallTotal;
    out->worstGapMs = s_prev.worstGapMs;
    out->episodeCount = s_prev.episodeCount;
    for (size_t index = 0; index < s_prev.episodeCount && index < kMaxEpisodes; index++) {
        const Episode &episode = s_prev.episodes[index];
        HostForensicsEpisodeView &view = out->episodes[index];
        view.startMs = episode.startMs;
        view.endMs = episode.endMs;
        view.gapMs = episode.gapMs;
        view.lastCode = episode.lastCode;
        view.count = episode.count;
        view.complete = episode.complete != 0;
    }
    out->onsetCount = s_prev.onsetCount;
    for (size_t index = 0; index < s_prev.onsetCount && index < kMaxOnset; index++) {
        out->onsetCodes[index] = s_prev.onsetCodes[index];
    }
    return true;
}

const char *hostForensicsResetReasonLabel() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:
            return "power-on";
        case ESP_RST_EXT:
            return "external reset";
        case ESP_RST_SW:
            return "software restart";
        case ESP_RST_PANIC:
            return "panic";
        case ESP_RST_INT_WDT:
            return "interrupt watchdog";
        case ESP_RST_TASK_WDT:
            return "task watchdog";
        case ESP_RST_WDT:
            return "watchdog";
        case ESP_RST_DEEPSLEEP:
            return "deep sleep";
        case ESP_RST_BROWNOUT:
            return "brownout";
        case ESP_RST_SDIO:
            return "SDIO";
        case ESP_RST_USB:
            return "USB";
        case ESP_RST_JTAG:
            return "JTAG";
        case ESP_RST_EFUSE:
            return "eFuse";
        case ESP_RST_PWR_GLITCH:
            return "power glitch";
        case ESP_RST_CPU_LOCKUP:
            return "CPU lockup";
        case ESP_RST_UNKNOWN:
        default:
            return "unknown";
    }
}

bool hostForensicsCoredumpInfo(uint32_t *outSize) {
    if (outSize == nullptr) {
        return false;
    }
    *outSize = 0;
    size_t address = 0;
    size_t size = 0;
    if (esp_core_dump_image_get(&address, &size) != ESP_OK || size == 0) {
        return false;
    }
    *outSize = static_cast<uint32_t>(size);
    return true;
}

bool hostForensicsCoredumpRead(uint32_t offset, void *destination, size_t length) {
    if (destination == nullptr || length == 0) {
        return false;
    }
    size_t address = 0;
    size_t size = 0;
    if (esp_core_dump_image_get(&address, &size) != ESP_OK || size == 0) {
        return false;
    }
    if (offset >= size) {
        return false;
    }
    if (length > size - offset) {
        length = size - offset;
    }
    const esp_partition_t *partition = coredumpPartition();
    if (partition == nullptr || address < partition->address) {
        return false;
    }
    const size_t partitionOffset = (address - partition->address) + offset;
    return esp_partition_read(partition, partitionOffset, destination, length) == ESP_OK;
}

#endif  // BOARD_ROLE_HOST
