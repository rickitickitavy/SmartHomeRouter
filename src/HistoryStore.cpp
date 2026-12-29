#include "HistoryStore.h"

#if defined(HISTORY_STORE_UNIT_TEST)
#include <esp_heap_caps.h>
// Match ReportableData.h without pulling host Arduino headers.
constexpr size_t kReportableValueTextMaxChars = kHistoryValueTextMaxChars;
#else
#include "DeviceTopicMap.h"
#include "Logger.h"
#include "SdCardStorage.h"
#include "SettingsManager.h"
#include "UserDataPayload.h"
#include "ZigbeeDeviceType.h"
#if defined(BOARD_ROLE_HOST)
#include "HostWallClock.h"
#endif
#include <FS.h>
#include <LittleFS.h>
#if defined(BOARD_HOST_P4)
#include <SD_MMC.h>
#endif
#include "HostCrashForensics.h"
#include <esp_heap_caps.h>
#endif

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

namespace {

#if !defined(HISTORY_STORE_UNIT_TEST)
void historyLogInfo(const char *fmt, ...) {
    char message[220];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    LOGGER.info(message);
}

void historyLogWarning(const char *fmt, ...) {
    char message[220];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);
    LOGGER.warning(message);
}
#else
void historyLogInfo(const char *fmt, ...) {
    (void)fmt;
}

void historyLogWarning(const char *fmt, ...) {
    (void)fmt;
}
#endif

void historyFormatIeee(const uint8_t ieee[8], char *out, size_t outLen) {
    if (out == nullptr || outLen < 17) {
        return;
    }
    snprintf(
        out,
        outLen,
        "%02X%02X%02X%02X%02X%02X%02X%02X",
        ieee[0],
        ieee[1],
        ieee[2],
        ieee[3],
        ieee[4],
        ieee[5],
        ieee[6],
        ieee[7]
    );
}

const char *historyDeviceLogName(
    DeviceTopicMap *deviceMap,
    const uint8_t ieee[8],
    char *ieeeFallback,
    size_t ieeeFallbackLen
) {
    historyFormatIeee(ieee, ieeeFallback, ieeeFallbackLen);
#if !defined(HISTORY_STORE_UNIT_TEST)
    if (deviceMap != nullptr) {
        DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
        if (entry != nullptr && entry->friendlyName != nullptr && entry->friendlyName[0] != '\0') {
            return entry->friendlyName;
        }
    }
#else
    (void)deviceMap;
#endif
    return ieeeFallback;
}

void historyFormatEpoch2010(uint32_t epoch2010, char *out, size_t outLen) {
    if (out == nullptr || outLen == 0) {
        return;
    }
    if (epoch2010 == 0) {
        snprintf(out, outLen, "-");
        return;
    }
    const time_t unixSec = HistoryStore::epoch2010ToUnix(epoch2010);
    struct tm timeInfo = {};
    if (localtime_r(&unixSec, &timeInfo) == nullptr) {
        snprintf(out, outLen, "e%lu", (unsigned long)epoch2010);
        return;
    }
    snprintf(
        out,
        outLen,
        "%02d-%02d-%04d %02d:%02d:%02d",
        timeInfo.tm_mday,
        timeInfo.tm_mon + 1,
        timeInfo.tm_year + 1900,
        timeInfo.tm_hour,
        timeInfo.tm_min,
        timeInfo.tm_sec
    );
}

constexpr size_t kSeriesCapacityMax = 256;
constexpr time_t kSaneUnixFloor = 1700000000;
constexpr uint32_t kSnapshotMagic = 0x53485A48u; // 'HZHS' LE
constexpr uint16_t kSnapshotFormatVersion = 1;
constexpr size_t kSnapshotConfigHeadroomBytes = 96u * 1024u;
constexpr const char *kSnapshotPath = "/history/snapshot.bin";
constexpr const char *kSnapshotTempPath = "/history/snapshot.tmp";
constexpr const char *kSnapshotDir = "/history";
// SD_MMC FS paths are relative to the mount root (/sdcard).

#pragma pack(push, 1)
struct SnapshotFileHeader {
    uint32_t magic;
    uint16_t formatVersion;
    uint16_t entrySize;
    uint16_t pageBytes;
    uint16_t seriesCount;
    uint16_t packedPageCount;
    uint16_t reserved0;
    uint32_t valuesStored;
    uint32_t payloadCrc;
};

struct SnapshotSeriesHeader {
    uint8_t ieee[8];
    uint8_t kind;
    uint8_t channel;
    uint16_t cluster;
    uint16_t attribute;
    uint8_t valueType;
    uint8_t blockLength;
    uint8_t hasLast;
    uint8_t reserved0;
    float epsilon;
    float lastFloat;
    int32_t lastInt;
    uint8_t lastBool;
    uint8_t reserved1[3];
    char lastString[kHistoryValueTextMaxLen];
};
#pragma pack(pop)

#if defined(HISTORY_STORE_UNIT_TEST)
bool gHistoryTestUnixActive = false;
time_t gHistoryTestUnix = 0;

bool historyIsValidEntrySize(uint16_t entrySize) {
    return entrySize == 128 || entrySize == 256 || entrySize == 384 || entrySize == 512
        || entrySize == 768 || entrySize == 1024 || entrySize == 1536 || entrySize == 2048;
}

uint8_t historyClampMaxStoreDays(uint8_t days) {
    if (days < HISTORY_MAX_STORE_DAYS_MIN) {
        return HISTORY_MAX_STORE_DAYS_MIN;
    }
    if (days > HISTORY_MAX_STORE_DAYS_MAX) {
        return HISTORY_MAX_STORE_DAYS_MAX;
    }
    return days;
}

uint8_t historyClampSweepIntervalMin(uint8_t minutes) {
    if (minutes < HISTORY_SWEEP_INTERVAL_MIN_MIN) {
        return HISTORY_SWEEP_INTERVAL_MIN_MIN;
    }
    if (minutes > HISTORY_SWEEP_INTERVAL_MIN_MAX) {
        return HISTORY_SWEEP_INTERVAL_MIN_MAX;
    }
    return minutes;
}
#else
bool historyIsValidEntrySize(uint16_t entrySize) {
    return SettingsManager::isValidHistoryEntrySize(entrySize);
}

uint8_t historyClampMaxStoreDays(uint8_t days) {
    return SettingsManager::clampHistoryMaxStoreDays(days);
}

uint8_t historyClampSweepIntervalMin(uint8_t minutes) {
    return SettingsManager::clampHistorySweepIntervalMin(minutes);
}
#endif

time_t historyWallClockUnix() {
#if defined(HISTORY_STORE_UNIT_TEST)
    if (gHistoryTestUnixActive) {
        return gHistoryTestUnix;
    }
#endif
    return time(nullptr);
}

bool floatChangedBeyond(float previous, float next, float epsilon) {
    if (epsilon <= 0.0f) {
        return previous != next;
    }
    return fabsf(next - previous) >= epsilon;
}

} // namespace

HistoryBinaryState historyClassifyBinaryToken(const char *value) {
    if (value == nullptr) {
        return HistoryBinaryUnknown;
    }
    const char *start = value;
    while (*start != '\0' && isspace((unsigned char)*start)) {
        start++;
    }
    const char *end = start + strlen(start);
    while (end > start && isspace((unsigned char)*(end - 1))) {
        end--;
    }
    const size_t length = (size_t)(end - start);
    if (length == 0) {
        return HistoryBinaryUnknown;
    }
    char token[kHistoryValueTextMaxLen];
    const size_t copyLen = length < sizeof(token) - 1 ? length : sizeof(token) - 1;
    memcpy(token, start, copyLen);
    token[copyLen] = '\0';
    if (strcasecmp(token, "on") == 0 || strcasecmp(token, "open") == 0
        || strcasecmp(token, "true") == 0 || strcasecmp(token, "leak") == 0
        || strcmp(token, "1") == 0) {
        return HistoryBinaryOn;
    }
    if (strcasecmp(token, "off") == 0 || strcasecmp(token, "closed") == 0
        || strcasecmp(token, "false") == 0 || strcasecmp(token, "dry") == 0
        || strcmp(token, "0") == 0) {
        return HistoryBinaryOff;
    }
    return HistoryBinaryUnknown;
}

HistoryStore::HistoryStore() = default;

#if defined(HISTORY_STORE_UNIT_TEST)
void HistoryStore::setTestUnixNow(time_t unixSec) {
    gHistoryTestUnixActive = true;
    gHistoryTestUnix = unixSec;
}

void HistoryStore::clearTestUnixNow() {
    gHistoryTestUnixActive = false;
    gHistoryTestUnix = 0;
}

void HistoryStore::forceSweepForTest() {
    sweepAll();
}

bool HistoryStore::seriesRingState(
    const HistorySeriesKey &key,
    uint16_t *oldestIndex,
    uint16_t *newestIndex,
    uint16_t *pageCountOut
) const {
    if (oldestIndex == nullptr || newestIndex == nullptr || pageCountOut == nullptr) {
        return false;
    }
    SeriesRuntime *runtime = findSeries(key);
    if (runtime == nullptr || !runtime->used) {
        return false;
    }
    EntryHeader *header = entryHeader(runtime);
    if (header == nullptr) {
        return false;
    }
    *oldestIndex = header->oldestIndex;
    *newestIndex = header->newestIndex;
    *pageCountOut = entryPageCount(runtime);
    return true;
}
#endif

#if !defined(HISTORY_STORE_UNIT_TEST)
void historyNoteReportableValue(
    HistoryStore *store,
    DeviceTopicMap *deviceMap,
    const uint8_t ieee[8],
    uint8_t endpoint,
    uint16_t cluster,
    uint16_t attribute,
    const char *valueText
) {
    if (store == nullptr || deviceMap == nullptr || ieee == nullptr || valueText == nullptr
        || !store->available()) {
        return;
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used || entry->reportableData == nullptr) {
        return;
    }
    const int rowIndex =
        reportableDataFindIndex(entry->reportableData, entry->reportableDataCount, cluster, attribute);
    if (rowIndex < 0) {
        return;
    }
    const ReportableDataDef &row = entry->reportableData[rowIndex];
    const uint8_t channel = entry->channelCount == 1
        ? 1
        : (endpoint == 0 ? 1 : endpoint);
    if (!reportableHistoryChannelEnabled(&row, entry->channelCount, channel)) {
        return;
    }
    HistorySeriesKey key{};
    memcpy(key.ieee, ieee, 8);
    key.kind = HistorySeriesReportable;
    key.channel = channel;
    key.cluster = cluster;
    key.attribute = attribute;
    if (row.type == ReportableDataTypeFloat) {
        store->noteFloat(key, strtof(valueText, nullptr), row.epsilon, HistoryValueFloat);
    } else if (row.type == ReportableDataTypeInt) {
        store->noteInt(key, (int32_t)strtol(valueText, nullptr, 10), row.epsilon);
    } else if (row.type == ReportableDataTypeBool) {
        const bool asBool =
            strcasecmp(valueText, "true") == 0 || strcasecmp(valueText, "on") == 0
            || strcmp(valueText, "1") == 0;
        store->noteBool(key, asBool);
    } else {
        store->noteString(key, valueText);
    }
}

void historyNoteUserDataBraceList(
    HistoryStore *store,
    DeviceTopicMap *deviceMap,
    const uint8_t ieee[8],
    const char *braceList
) {
    if (store == nullptr || deviceMap == nullptr || ieee == nullptr || braceList == nullptr
        || !store->available()) {
        return;
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    if (entry == nullptr || !entry->used || entry->userDataFields == nullptr
        || entry->userDataFieldCount == 0) {
        return;
    }
    String slots[kUserDataFieldMaxCount];
    const int slotCount =
        userDataSplitBraceSlots(String(braceList), slots, kUserDataFieldMaxCount);
    if (slotCount <= 0) {
        return;
    }
    const uint8_t fieldCount = entry->userDataFieldCount;
    for (uint8_t fieldIndex = 0; fieldIndex < fieldCount; fieldIndex++) {
        const UserDataFieldDef &field = entry->userDataFields[fieldIndex];
        if (!userDataHistoryEnabled(&field)) {
            continue;
        }
        if (fieldIndex >= (uint8_t)slotCount) {
            continue;
        }
        if (userDataSlotIsNullToken(slots[fieldIndex])) {
            continue;
        }
        String valueText = userDataUnquoteSlot(slots[fieldIndex]);
        HistorySeriesKey key{};
        memcpy(key.ieee, ieee, 8);
        key.kind = HistorySeriesReportable;
        key.cluster = kUserDataClusterId;
        key.attribute = userDataHistoryAttributeForFieldIndex(fieldIndex);
        const UserDataFieldType fieldType = (UserDataFieldType)field.type;
        if (fieldType == UserDataFieldTypeFloat) {
            store->noteFloat(key, strtof(valueText.c_str(), nullptr), field.epsilon, HistoryValueFloat);
        } else if (fieldType == UserDataFieldTypeInt) {
            store->noteInt(key, (int32_t)strtol(valueText.c_str(), nullptr, 10), field.epsilon);
        } else if (fieldType == UserDataFieldTypeBool) {
            bool asBool = false;
            if (!userDataParseBoolToken(valueText, &asBool)) {
                asBool =
                    strcasecmp(valueText.c_str(), "true") == 0
                    || strcasecmp(valueText.c_str(), "on") == 0
                    || strcmp(valueText.c_str(), "1") == 0;
            }
            store->noteBool(key, asBool);
        } else {
            userDataTruncateStringValue(&valueText);
            store->noteString(key, valueText.c_str());
        }
    }
}

void historyNoteMainStateValue(
    HistoryStore *store,
    DeviceTopicMap *deviceMap,
    const uint8_t ieee[8],
    uint8_t channel,
    const char *valueText
) {
    if (store == nullptr || deviceMap == nullptr || ieee == nullptr || valueText == nullptr
        || !store->available()) {
        return;
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(ieee);
    const uint8_t normalizedChannel = channel == 0 ? 1 : channel;
    if (!deviceHistoryChannelEnabled(entry, normalizedChannel)) {
        return;
    }
    HistorySeriesKey key{};
    memcpy(key.ieee, ieee, 8);
    key.kind = HistorySeriesMainState;
    key.channel = normalizedChannel;
    if (entry->zigbeeType == ZigbeeDeviceTypeWindowCovering
        || zigbeeDeviceTypeIsMeasurement(entry->zigbeeType)) {
        char *endPointer = nullptr;
        const float numericValue = strtof(valueText, &endPointer);
        if (endPointer == valueText) {
            return;
        }
        while (*endPointer == ' ' || *endPointer == '\t') {
            endPointer++;
        }
        if (*endPointer != '\0' && *endPointer != '%') {
            return;
        }
        store->noteFloat(key, numericValue, entry->historyEpsilon, HistoryValueFloat);
        return;
    }
    const HistoryBinaryState binaryState = historyClassifyBinaryToken(valueText);
    if (binaryState == HistoryBinaryUnknown) {
        return;
    }
    store->noteBool(key, binaryState == HistoryBinaryOn);
}
#endif // !HISTORY_STORE_UNIT_TEST

uint16_t HistoryStore::maxPagesForEntrySize(uint16_t entrySizeBytes) {
    if (entrySizeBytes <= HISTORY_ENTRY_HEADER_BYTES) {
        return 0;
    }
    return (uint16_t)((entrySizeBytes - HISTORY_ENTRY_HEADER_BYTES) / HISTORY_PAGE_RECORD_BYTES);
}

uint32_t HistoryStore::unixToEpoch2010(time_t unixSec) {
    if (unixSec < (time_t)HISTORY_EPOCH_UNIX_OFFSET) {
        return 0;
    }
    return (uint32_t)((uint32_t)unixSec - HISTORY_EPOCH_UNIX_OFFSET);
}

time_t HistoryStore::epoch2010ToUnix(uint32_t epoch2010) {
    return (time_t)(epoch2010 + HISTORY_EPOCH_UNIX_OFFSET);
}

bool HistoryStore::clockIsSane(time_t unixSec) {
    return unixSec >= kSaneUnixFloor;
}

static bool historyClockIsTrustworthy(time_t nowUnix) {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)nowUnix;
    return HistoryStore::clockIsSane(historyWallClockUnix());
#elif defined(BOARD_ROLE_HOST)
    return hostWallClockIsTrustworthy() && HistoryStore::clockIsSane(nowUnix);
#else
    return HistoryStore::clockIsSane(nowUnix);
#endif
}

void HistoryStore::recomputeRestoredNewestFloor() {
    restoredFloorValid = false;
    restoredNewestEpoch = 0;
    if (series == nullptr || seriesCapacity == 0) {
        return;
    }
    uint32_t newestEpoch = 0;
    bool found = false;
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        SeriesRuntime *runtime = &series[index];
        if (!runtime->used) {
            continue;
        }
        EntryHeader *header = entryHeader(runtime);
        if (header == nullptr) {
            continue;
        }
        if (header->lastDate != 0 && (!found || header->lastDate > newestEpoch)) {
            newestEpoch = header->lastDate;
            found = true;
        }
        PageRecord *records = entryPageRecords(runtime);
        const uint16_t pageCountForEntry = entryPageCount(runtime);
        if (records == nullptr || pageCountForEntry == 0) {
            continue;
        }
        for (uint16_t pageIndex = 0; pageIndex < pageCountForEntry; pageIndex++) {
            if (records[pageIndex].pageSlot == 0xFFFFFFFFu) {
                continue;
            }
            if (records[pageIndex].lastDate != 0
                && (!found || records[pageIndex].lastDate > newestEpoch)) {
                newestEpoch = records[pageIndex].lastDate;
                found = true;
            }
        }
    }
    if (found) {
        restoredFloorValid = true;
        restoredNewestEpoch = newestEpoch;
    }
}

bool HistoryStore::ingestAllowsAppend(time_t nowUnix) const {
    if (persistQuiesced) {
        return false;
    }
    if (!historyClockIsTrustworthy(nowUnix)) {
        return false;
    }
    if (restoredFloorValid) {
        const time_t floorUnix = epoch2010ToUnix(restoredNewestEpoch);
        if (nowUnix < floorUnix) {
            return false;
        }
    }
    return true;
}

const char *HistoryStore::ingestMode() const {
    const time_t nowUnix = historyWallClockUnix();
    if (!historyClockIsTrustworthy(nowUnix)) {
        return "suspended: no date";
    }
    if (restoredFloorValid) {
        const time_t floorUnix = epoch2010ToUnix(restoredNewestEpoch);
        if (nowUnix < floorUnix) {
            return "suspended: wrong date";
        }
    }
    return "active";
}

bool HistoryStore::begin(uint16_t maxSizeKiB, uint16_t entrySizeBytes) {
    end();
    entrySize = entrySizeBytes;
    if (!historyIsValidEntrySize(entrySize)) {
        entrySize = DEFAULT_HISTORY_ENTRY_SIZE;
    }
    maxPagesPerEntry = maxPagesForEntrySize(entrySize);
    if (maxPagesPerEntry == 0) {
        return false;
    }
    if (!allocSlab(maxSizeKiB)) {
        return false;
    }
    seriesCapacity = kSeriesCapacityMax;
    series = (SeriesRuntime *)heap_caps_calloc(
        seriesCapacity,
        sizeof(SeriesRuntime),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (series == nullptr) {
        freeSlab();
        return false;
    }
    seriesCount = 0;
    valuesStored = 0;
    lastSweepMs = millis();
    // Empty begin / wipe: floor stays unset (recompute finds no samples).
    recomputeRestoredNewestFloor();
    return true;
}

void HistoryStore::end() {
    if (series != nullptr) {
        for (uint16_t index = 0; index < seriesCapacity; index++) {
            if (series[index].entryBytes != nullptr) {
                heap_caps_free(series[index].entryBytes);
                series[index].entryBytes = nullptr;
            }
            if (series[index].lastString != nullptr) {
                free(series[index].lastString);
                series[index].lastString = nullptr;
            }
        }
        heap_caps_free(series);
        series = nullptr;
    }
    seriesCapacity = 0;
    seriesCount = 0;
    restoredFloorValid = false;
    restoredNewestEpoch = 0;
    persistQuiesced = false;
    deviceMapForLogs = nullptr;
    freeSlab();
}

void HistoryStore::setRetention(uint8_t maxDays, uint8_t sweepMinutes) {
    maxStoreDays = historyClampMaxStoreDays(maxDays);
    sweepIntervalMin = historyClampSweepIntervalMin(sweepMinutes);
}

bool HistoryStore::allocSlab(uint16_t maxSizeKiB) {
    const size_t bytes = (size_t)maxSizeKiB * 1024u;
    pageCount = (uint16_t)(bytes / HISTORY_PAGE_BYTES);
    if (pageCount == 0) {
        return false;
    }
    slab = (uint8_t *)heap_caps_malloc(
        (size_t)pageCount * HISTORY_PAGE_BYTES,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (slab == nullptr) {
        pageCount = 0;
        return false;
    }
    const size_t bitmapBytes = ((size_t)pageCount + 7u) / 8u;
    freeBitmap = (uint8_t *)heap_caps_malloc(bitmapBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (freeBitmap == nullptr) {
        heap_caps_free(slab);
        slab = nullptr;
        pageCount = 0;
        return false;
    }
    memset(freeBitmap, 0xFF, bitmapBytes);
    return true;
}

void HistoryStore::freeSlab() {
    if (freeBitmap != nullptr) {
        heap_caps_free(freeBitmap);
        freeBitmap = nullptr;
    }
    if (slab != nullptr) {
        heap_caps_free(slab);
        slab = nullptr;
    }
    pageCount = 0;
}

int16_t HistoryStore::acquirePage() {
    if (slab == nullptr || freeBitmap == nullptr) {
        return -1;
    }
    for (uint16_t slot = 0; slot < pageCount; slot++) {
        const uint16_t byteIndex = slot / 8;
        const uint8_t bitMask = (uint8_t)(1u << (slot % 8));
        if ((freeBitmap[byteIndex] & bitMask) != 0) {
            freeBitmap[byteIndex] = (uint8_t)(freeBitmap[byteIndex] & (uint8_t)~bitMask);
            memset(pagePtr(slot), 0, HISTORY_PAGE_BYTES);
            return (int16_t)slot;
        }
    }
    return -1;
}

int16_t HistoryStore::acquirePageWithReclaim() {
    int16_t slot = acquirePage();
    while (slot < 0) {
        if (!purgeOldestPageGlobally()) {
            return -1;
        }
        slot = acquirePage();
    }
    return slot;
}

void HistoryStore::releasePage(uint16_t slot) {
    if (slot >= pageCount || freeBitmap == nullptr) {
        return;
    }
    const uint16_t byteIndex = slot / 8;
    const uint8_t bitMask = (uint8_t)(1u << (slot % 8));
    freeBitmap[byteIndex] = (uint8_t)(freeBitmap[byteIndex] | bitMask);
}

uint32_t HistoryStore::countValuesInPages() const {
    // Values stored = samples currently held in allocated history pages (not lifetime).
    uint32_t total = 0;
    if (slab == nullptr || freeBitmap == nullptr || pageCount == 0) {
        return 0;
    }
    for (uint16_t slot = 0; slot < pageCount; slot++) {
        const uint16_t byteIndex = slot / 8;
        const uint8_t bitMask = (uint8_t)(1u << (slot % 8));
        if ((freeBitmap[byteIndex] & bitMask) != 0) {
            continue;
        }
        const PageHeader *pageHeader = (const PageHeader *)pagePtr(slot);
        if (pageHeader != nullptr) {
            total += pageHeader->recordsCount;
        }
    }
    return total;
}

void HistoryStore::refreshValuesStored() {
    valuesStored = countValuesInPages();
}

uint8_t *HistoryStore::pagePtr(uint16_t slot) const {
    if (slab == nullptr || slot >= pageCount) {
        return nullptr;
    }
    return slab + ((size_t)slot * HISTORY_PAGE_BYTES);
}

HistoryStore::EntryHeader *HistoryStore::entryHeader(SeriesRuntime *runtime) const {
    if (runtime == nullptr || runtime->entryBytes == nullptr) {
        return nullptr;
    }
    return (EntryHeader *)runtime->entryBytes;
}

HistoryStore::PageRecord *HistoryStore::entryPageRecords(SeriesRuntime *runtime) const {
    if (runtime == nullptr || runtime->entryBytes == nullptr) {
        return nullptr;
    }
    return (PageRecord *)(runtime->entryBytes + HISTORY_ENTRY_HEADER_BYTES);
}

uint16_t HistoryStore::entryPageCount(const SeriesRuntime *runtime) const {
    if (runtime == nullptr || !runtime->used || runtime->entryBytes == nullptr) {
        return 0;
    }
    const EntryHeader *header = (const EntryHeader *)runtime->entryBytes;
    if (header->startDate == 0 && header->lastDate == 0 && header->oldestIndex == 0
        && header->newestIndex == 0) {
        const PageRecord *records = (const PageRecord *)(runtime->entryBytes + HISTORY_ENTRY_HEADER_BYTES);
        if (records[0].pageSlot == 0xFFFFFFFFu) {
            return 0;
        }
    }
    if (header->newestIndex >= maxPagesPerEntry) {
        return 0;
    }
    if (header->oldestIndex <= header->newestIndex) {
        return (uint16_t)(header->newestIndex - header->oldestIndex + 1);
    }
    return (uint16_t)(maxPagesPerEntry - header->oldestIndex + header->newestIndex + 1);
}

bool HistoryStore::keysEqual(const HistorySeriesKey &left, const HistorySeriesKey &right) const {
    if (left.kind != right.kind || memcmp(left.ieee, right.ieee, 8) != 0) {
        return false;
    }
    if (left.kind == HistorySeriesMainState) {
        return left.channel == right.channel;
    }
    return left.channel == right.channel
        && left.cluster == right.cluster
        && left.attribute == right.attribute;
}

HistoryStore::SeriesRuntime *HistoryStore::findSeries(const HistorySeriesKey &key) const {
    if (series == nullptr) {
        return nullptr;
    }
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (!series[index].used) {
            continue;
        }
        if (keysEqual(series[index].key, key)) {
            return &series[index];
        }
    }
    // Pre-upgrade reportable series stored no endpoint (channel 0); expose
    // them as channel 1 only when no explicit channel-1 series exists.
    if (key.kind == HistorySeriesReportable && key.channel == 1) {
        HistorySeriesKey legacyKey = key;
        legacyKey.channel = 0;
        for (uint16_t index = 0; index < seriesCapacity; index++) {
            if (!series[index].used) {
                continue;
            }
            if (keysEqual(series[index].key, legacyKey)) {
                return &series[index];
            }
        }
    }
    return nullptr;
}

void HistoryStore::dropSeries(SeriesRuntime *runtime) {
    if (runtime == nullptr || !runtime->used) {
        return;
    }
    while (purgeOldestPage(runtime)) {
    }
    if (runtime->entryBytes != nullptr) {
        heap_caps_free(runtime->entryBytes);
        runtime->entryBytes = nullptr;
    }
    if (runtime->lastString != nullptr) {
        free(runtime->lastString);
        runtime->lastString = nullptr;
    }
    memset(runtime, 0, sizeof(SeriesRuntime));
    if (seriesCount > 0) {
        seriesCount--;
    }
}

bool HistoryStore::removeSeries(const HistorySeriesKey &key) {
    SeriesRuntime *runtime = findSeries(key);
    if (runtime == nullptr) {
        return false;
    }
    dropSeries(runtime);
    return true;
}

bool HistoryStore::seriesConfigured(DeviceTopicMap *deviceMap, const HistorySeriesKey &key) const {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)deviceMap;
    (void)key;
    return false;
#else
    if (deviceMap == nullptr) {
        return false;
    }
    DeviceTopicEntry *entry = deviceMap->findByIeee(key.ieee);
    // Retention is independent of current history enablement: changing
    // checkboxes or thresholds must never drop already collected samples.
    // Series are removed only when their device is gone or the store is wiped.
    return entry != nullptr && entry->used;
#endif
}

HistoryStore::SeriesRuntime *HistoryStore::ensureSeries(
    const HistorySeriesKey &key,
    HistoryValueType valueType,
    uint8_t blockLength,
    float epsilon
) {
    SeriesRuntime *existing = findSeries(key);
    if (existing != nullptr) {
        existing->epsilon = epsilon;
        existing->valueType = valueType;
        existing->blockLength = blockLength;
        if (valueType == HistoryValueString && !ensureLastStringBuffer(existing)) {
            return nullptr;
        }
        if (valueType != HistoryValueString && existing->lastString != nullptr) {
            free(existing->lastString);
            existing->lastString = nullptr;
        }
        return existing;
    }
    if (!available() || series == nullptr || seriesCount >= seriesCapacity) {
        return nullptr;
    }
    SeriesRuntime *slot = nullptr;
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (!series[index].used) {
            slot = &series[index];
            break;
        }
    }
    if (slot == nullptr) {
        return nullptr;
    }
    memset(slot, 0, sizeof(SeriesRuntime));
    slot->key = key;
    slot->valueType = valueType;
    slot->blockLength = blockLength;
    slot->epsilon = epsilon;
    slot->lastString = nullptr;
    if (valueType == HistoryValueString && !ensureLastStringBuffer(slot)) {
        return nullptr;
    }
    slot->entryBytes = (uint8_t *)heap_caps_malloc(entrySize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (slot->entryBytes == nullptr) {
        if (slot->lastString != nullptr) {
            free(slot->lastString);
            slot->lastString = nullptr;
        }
        return nullptr;
    }
    memset(slot->entryBytes, 0, entrySize);
    PageRecord *records = entryPageRecords(slot);
    for (uint16_t pageIndex = 0; pageIndex < maxPagesPerEntry; pageIndex++) {
        records[pageIndex].pageSlot = 0xFFFFFFFFu;
    }
    const int16_t firstSlot = acquirePageWithReclaim();
    if (firstSlot < 0) {
        heap_caps_free(slot->entryBytes);
        slot->entryBytes = nullptr;
        return nullptr;
    }
    EntryHeader *header = entryHeader(slot);
    header->startDate = 0;
    header->lastDate = 0;
    header->oldestIndex = 0;
    header->newestIndex = 0;
    records[0].startDate = 0;
    records[0].lastDate = 0;
    records[0].pageSlot = (uint32_t)firstSlot;
    PageHeader *pageHeader = (PageHeader *)pagePtr((uint16_t)firstSlot);
    pageHeader->recordsCount = 0;
    pageHeader->blockLength = blockLength;
    pageHeader->reserved = 0;
    slot->used = true;
    seriesCount++;
    return slot;
}

bool HistoryStore::purgeOldestPage(SeriesRuntime *runtime) {
    if (runtime == nullptr || !runtime->used) {
        return false;
    }
    EntryHeader *header = entryHeader(runtime);
    PageRecord *records = entryPageRecords(runtime);
    if (header == nullptr || records == nullptr) {
        return false;
    }
    const uint16_t count = entryPageCount(runtime);
    if (count == 0) {
        return false;
    }
    const uint16_t oldest = header->oldestIndex;
    if (oldest >= maxPagesPerEntry || records[oldest].pageSlot == 0xFFFFFFFFu) {
        return false;
    }
    const uint16_t pageSlot = (uint16_t)records[oldest].pageSlot;
    const PageHeader *pageHeader = (const PageHeader *)pagePtr(pageSlot);
    if (pageHeader != nullptr && valuesStored >= pageHeader->recordsCount) {
        valuesStored -= pageHeader->recordsCount;
    } else {
        valuesStored = 0;
    }
    releasePage(pageSlot);
    records[oldest].pageSlot = 0xFFFFFFFFu;
    records[oldest].startDate = 0;
    records[oldest].lastDate = 0;
    if (count == 1) {
        header->startDate = 0;
        header->lastDate = 0;
        header->oldestIndex = 0;
        header->newestIndex = 0;
        return true;
    }
    header->oldestIndex = (uint16_t)((oldest + 1) % maxPagesPerEntry);
    header->startDate = records[header->oldestIndex].startDate;
    return true;
}

bool HistoryStore::purgeOldestPageGlobally() {
    SeriesRuntime *victim = nullptr;
    uint32_t victimDate = 0xFFFFFFFFu;
    uint16_t victimPageCount = 0;
    if (series == nullptr) {
        return false;
    }
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        SeriesRuntime *candidate = &series[index];
        if (!candidate->used) {
            continue;
        }
        const uint16_t count = entryPageCount(candidate);
        if (count == 0) {
            continue;
        }
        EntryHeader *header = entryHeader(candidate);
        PageRecord *records = entryPageRecords(candidate);
        if (header == nullptr || records == nullptr || header->oldestIndex >= maxPagesPerEntry) {
            continue;
        }
        const PageRecord &oldest = records[header->oldestIndex];
        if (oldest.pageSlot == 0xFFFFFFFFu || oldest.pageSlot >= pageCount) {
            continue;
        }
        if (victim == nullptr || oldest.lastDate < victimDate
            || (oldest.lastDate == victimDate && count > victimPageCount)) {
            victim = candidate;
            victimDate = oldest.lastDate;
            victimPageCount = count;
        }
    }
    if (victim == nullptr) {
        return false;
    }
    return purgeOldestPage(victim);
}

void HistoryStore::purgeOutdated(SeriesRuntime *runtime, uint32_t nowEpoch2010) {
    if (runtime == nullptr || !runtime->used || maxStoreDays == 0) {
        return;
    }
    const uint32_t maxAgeSec = (uint32_t)maxStoreDays * 86400UL;
    while (true) {
        EntryHeader *header = entryHeader(runtime);
        PageRecord *records = entryPageRecords(runtime);
        if (header == nullptr || records == nullptr || entryPageCount(runtime) == 0) {
            break;
        }
        const PageRecord &oldest = records[header->oldestIndex];
        if (oldest.pageSlot == 0xFFFFFFFFu) {
            break;
        }
        if (oldest.lastDate == 0 || nowEpoch2010 < oldest.lastDate) {
            break;
        }
        if ((nowEpoch2010 - oldest.lastDate) <= maxAgeSec) {
            break;
        }
        if (!purgeOldestPage(runtime)) {
            break;
        }
    }
}

bool HistoryStore::appendRecord(
    SeriesRuntime *runtime,
    uint32_t epoch2010,
    const void *valueBytes
) {
    if (runtime == nullptr || valueBytes == nullptr || !runtime->used) {
        return false;
    }
    purgeOutdated(runtime, epoch2010);
    EntryHeader *header = entryHeader(runtime);
    PageRecord *records = entryPageRecords(runtime);
    if (header == nullptr || records == nullptr) {
        return false;
    }
    uint16_t newest = header->newestIndex;
    if (records[newest].pageSlot == 0xFFFFFFFFu) {
        const int16_t slot = acquirePageWithReclaim();
        if (slot < 0) {
            return false;
        }
        newest = header->newestIndex;
        if (records[newest].pageSlot != 0xFFFFFFFFu) {
            releasePage((uint16_t)slot);
            return false;
        }
        records[newest].pageSlot = (uint32_t)slot;
        records[newest].startDate = 0;
        records[newest].lastDate = 0;
        PageHeader *newHeader = (PageHeader *)pagePtr((uint16_t)slot);
        newHeader->recordsCount = 0;
        newHeader->blockLength = runtime->blockLength;
        newHeader->reserved = 0;
    }

    auto writeIntoPage = [&](uint16_t pageIndex) -> bool {
        PageRecord &record = records[pageIndex];
        uint8_t *page = pagePtr((uint16_t)record.pageSlot);
        if (page == nullptr) {
            return false;
        }
        PageHeader *pageHeader = (PageHeader *)page;
        if (pageHeader->blockLength == 0) {
            pageHeader->blockLength = runtime->blockLength;
        }
        const uint16_t recordBytes = (uint16_t)(4u + pageHeader->blockLength);
        const size_t used = sizeof(PageHeader) + (size_t)pageHeader->recordsCount * recordBytes;
        if (used + recordBytes > HISTORY_PAGE_BYTES) {
            return false;
        }
        uint8_t *dest = page + used;
        memcpy(dest, &epoch2010, 4);
        memcpy(dest + 4, valueBytes, pageHeader->blockLength);
        pageHeader->recordsCount++;
        if (record.startDate == 0) {
            record.startDate = epoch2010;
        }
        record.lastDate = epoch2010;
        if (header->startDate == 0) {
            header->startDate = epoch2010;
        }
        header->lastDate = epoch2010;
        valuesStored++;
        return true;
    };

    if (writeIntoPage(newest)) {
        return true;
    }

    // Need a new page.
    purgeOutdated(runtime, epoch2010);
    const uint16_t usedPages = entryPageCount(runtime);
    if (usedPages >= maxPagesPerEntry) {
        if (!purgeOldestPage(runtime)) {
            return false;
        }
    }
    const int16_t newSlot = acquirePageWithReclaim();
    if (newSlot < 0) {
        return false;
    }
    // Reclaiming for the new page may have purged this series' only page;
    // restart its ring at index 0 in that case instead of leaving a hole.
    uint16_t nextIndex = entryPageCount(runtime) == 0
        ? 0
        : (uint16_t)((header->newestIndex + 1) % maxPagesPerEntry);
    while (records[nextIndex].pageSlot != 0xFFFFFFFFu) {
        if (!purgeOldestPage(runtime)) {
            releasePage((uint16_t)newSlot);
            return false;
        }
        nextIndex = entryPageCount(runtime) == 0
            ? 0
            : (uint16_t)((header->newestIndex + 1) % maxPagesPerEntry);
    }
    records[nextIndex].pageSlot = (uint32_t)newSlot;
    records[nextIndex].startDate = 0;
    records[nextIndex].lastDate = 0;
    PageHeader *pageHeader = (PageHeader *)pagePtr((uint16_t)newSlot);
    pageHeader->recordsCount = 0;
    pageHeader->blockLength = runtime->blockLength;
    pageHeader->reserved = 0;
    header->newestIndex = nextIndex;
    return writeIntoPage(nextIndex);
}

bool HistoryStore::noteFloat(
    const HistorySeriesKey &key,
    float value,
    float epsilon,
    HistoryValueType valueType
) {
    const time_t nowUnix = historyWallClockUnix();
    if (!ingestAllowsAppend(nowUnix)) {
        return false;
    }
    SeriesRuntime *runtime = ensureSeries(key, valueType, sizeof(float), epsilon);
    if (runtime == nullptr) {
        return false;
    }
    if (runtime->hasLast && !floatChangedBeyond(runtime->lastFloat, value, epsilon)) {
        return false;
    }
    const uint32_t epoch2010 = unixToEpoch2010(nowUnix);
    if (!appendRecord(runtime, epoch2010, &value)) {
        return false;
    }
    runtime->hasLast = true;
    runtime->lastFloat = value;
    return true;
}

bool HistoryStore::noteInt(const HistorySeriesKey &key, int32_t value, float epsilon) {
    const time_t nowUnix = historyWallClockUnix();
    if (!ingestAllowsAppend(nowUnix)) {
        return false;
    }
    SeriesRuntime *runtime = ensureSeries(key, HistoryValueInt, sizeof(int32_t), epsilon);
    if (runtime == nullptr) {
        return false;
    }
    if (runtime->hasLast) {
        if (epsilon < 0.0f) {
            return false;
        }
        if (epsilon == 0.0f) {
            if (runtime->lastInt == value) {
                return false;
            }
        } else if (abs(runtime->lastInt - value) < (int32_t)epsilon) {
            return false;
        }
    }
    const uint32_t epoch2010 = unixToEpoch2010(nowUnix);
    if (!appendRecord(runtime, epoch2010, &value)) {
        return false;
    }
    runtime->hasLast = true;
    runtime->lastInt = value;
    return true;
}

bool HistoryStore::noteBool(const HistorySeriesKey &key, bool value) {
    const time_t nowUnix = historyWallClockUnix();
    if (!ingestAllowsAppend(nowUnix)) {
        return false;
    }
    SeriesRuntime *runtime = ensureSeries(key, HistoryValueBool, 1, 0.0f);
    if (runtime == nullptr) {
        return false;
    }
    if (runtime->hasLast && runtime->lastBool == value) {
        return false;
    }
    const uint8_t byteValue = value ? 1 : 0;
    const uint32_t epoch2010 = unixToEpoch2010(nowUnix);
    if (!appendRecord(runtime, epoch2010, &byteValue)) {
        return false;
    }
    runtime->hasLast = true;
    runtime->lastBool = value;
    return true;
}

bool HistoryStore::noteString(const HistorySeriesKey &key, const char *value) {
    const time_t nowUnix = historyWallClockUnix();
    if (value == nullptr || !ingestAllowsAppend(nowUnix)) {
        return false;
    }
    SeriesRuntime *runtime =
        ensureSeries(key, HistoryValueString, (uint8_t)kHistoryValueTextMaxChars, 0.0f);
    if (runtime == nullptr) {
        return false;
    }
    if (!ensureLastStringBuffer(runtime)) {
        return false;
    }
    if (runtime->hasLast && strncmp(runtime->lastString, value, kHistoryValueTextMaxChars) == 0) {
        return false;
    }
    char packed[kHistoryValueTextMaxChars];
    memset(packed, 0, sizeof(packed));
    strncpy(packed, value, sizeof(packed));
    const uint32_t epoch2010 = unixToEpoch2010(nowUnix);
    if (!appendRecord(runtime, epoch2010, packed)) {
        return false;
    }
    runtime->hasLast = true;
    strncpy(runtime->lastString, packed, kHistoryValueTextMaxChars);
    runtime->lastString[kHistoryValueTextMaxChars] = '\0';
    return true;
}

bool HistoryStore::ensureLastStringBuffer(SeriesRuntime *runtime) {
    if (runtime == nullptr) {
        return false;
    }
    if (runtime->lastString != nullptr) {
        return true;
    }
    runtime->lastString = (char *)calloc(1, kHistoryValueTextMaxLen);
    return runtime->lastString != nullptr;
}

void HistoryStore::syncSeriesFromDevices(DeviceTopicMap *deviceMap) {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)deviceMap;
#else
    if (deviceMap == nullptr || !available()) {
        return;
    }
    for (DeviceTopicEntry *entry = deviceMap->first(); entry != nullptr;
         entry = DeviceTopicMap::nextEntry(entry)) {
        if (!entry->used) {
            continue;
        }
        if (deviceHistoryEnabled(entry)) {
            const uint8_t channels = historySupportedChannelCount(entry->channelCount);
            for (uint8_t channel = 1; channel <= channels; channel++) {
                if (!deviceHistoryChannelEnabled(entry, channel)) {
                    continue;
                }
                HistorySeriesKey key{};
                memcpy(key.ieee, entry->ieee, 8);
                key.kind = HistorySeriesMainState;
                key.channel = channel;
                const bool isFloatMain =
                    entry->zigbeeType == ZigbeeDeviceTypeWindowCovering
                    || zigbeeDeviceTypeIsMeasurement(entry->zigbeeType);
                ensureSeries(
                    key,
                    isFloatMain ? HistoryValueFloat : HistoryValueBool,
                    isFloatMain ? (uint8_t)sizeof(float) : (uint8_t)1,
                    entry->historyEpsilon
                );
            }
        }
        for (uint8_t rowIndex = 0; rowIndex < entry->reportableDataCount; rowIndex++) {
            const ReportableDataDef &row = entry->reportableData[rowIndex];
            if (!reportableHistoryEnabled(&row)) {
                continue;
            }
            HistoryValueType valueType = HistoryValueString;
            uint8_t blockLength = (uint8_t)kReportableValueTextMaxChars;
            if (row.type == ReportableDataTypeFloat) {
                valueType = HistoryValueFloat;
                blockLength = sizeof(float);
            } else if (row.type == ReportableDataTypeInt) {
                valueType = HistoryValueInt;
                blockLength = sizeof(int32_t);
            } else if (row.type == ReportableDataTypeBool) {
                valueType = HistoryValueBool;
                blockLength = 1;
            }
            const uint8_t channels = historySupportedChannelCount(entry->channelCount);
            for (uint8_t channel = 1; channel <= channels; channel++) {
                if (!reportableHistoryChannelEnabled(&row, entry->channelCount, channel)) {
                    continue;
                }
                HistorySeriesKey key{};
                memcpy(key.ieee, entry->ieee, 8);
                key.kind = HistorySeriesReportable;
                key.channel = channel;
                key.cluster = row.cluster;
                key.attribute = row.attribute;
                ensureSeries(key, valueType, blockLength, row.epsilon);
            }
        }
        if (entry->userDataFields != nullptr) {
            for (uint8_t fieldIndex = 0; fieldIndex < entry->userDataFieldCount; fieldIndex++) {
                const UserDataFieldDef &field = entry->userDataFields[fieldIndex];
                if (!userDataHistoryEnabled(&field)) {
                    continue;
                }
                HistorySeriesKey key{};
                memcpy(key.ieee, entry->ieee, 8);
                key.kind = HistorySeriesReportable;
                key.cluster = kUserDataClusterId;
                key.attribute = userDataHistoryAttributeForFieldIndex(fieldIndex);
                HistoryValueType valueType = HistoryValueString;
                uint8_t blockLength = (uint8_t)kReportableValueTextMaxChars;
                const UserDataFieldType fieldType = (UserDataFieldType)field.type;
                if (fieldType == UserDataFieldTypeFloat) {
                    valueType = HistoryValueFloat;
                    blockLength = sizeof(float);
                } else if (fieldType == UserDataFieldTypeInt) {
                    valueType = HistoryValueInt;
                    blockLength = sizeof(int32_t);
                } else if (fieldType == UserDataFieldTypeBool) {
                    valueType = HistoryValueBool;
                    blockLength = 1;
                }
                ensureSeries(key, valueType, blockLength, field.epsilon);
            }
        }
    }
    if (series == nullptr) {
        return;
    }
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (!series[index].used) {
            continue;
        }
        if (!seriesConfigured(deviceMap, series[index].key)) {
            dropSeries(&series[index]);
        }
    }
#endif
}

void HistoryStore::setDeviceMap(DeviceTopicMap *deviceMap) {
    deviceMapForLogs = deviceMap;
}

void HistoryStore::setSdBackend(SdCardStorage *sdStorage) {
    sdBackend = sdStorage;
    if (persistOnSd()) {
        lastSdBackupMs = millis();
    }
}

bool HistoryStore::persistOnSd() const {
#if defined(HISTORY_STORE_UNIT_TEST) || !defined(BOARD_HOST_P4)
    (void)sdBackend;
    return false;
#else
    return sdBackend != nullptr && sdBackend->usable();
#endif
}

void HistoryStore::setSdBackupIntervalMin(uint16_t minutes) {
    if (minutes < HISTORY_SD_BACKUP_INTERVAL_MIN_MIN) {
        minutes = HISTORY_SD_BACKUP_INTERVAL_MIN_MIN;
    }
    if (minutes > HISTORY_SD_BACKUP_INTERVAL_MIN_MAX) {
        minutes = HISTORY_SD_BACKUP_INTERVAL_MIN_MAX;
    }
    sdBackupIntervalMinutes = minutes;
    if (persistOnSd()) {
        lastSdBackupMs = millis();
    }
#if !defined(HISTORY_STORE_UNIT_TEST)
    historyLogInfo("History SD backup interval applied: %u min (persistOnSd=%d)",
        (unsigned)sdBackupIntervalMinutes,
        persistOnSd() ? 1 : 0
    );
#endif
}

void HistoryStore::setFlashPersist(bool enabled, uint16_t intervalMin) {
#if defined(BOARD_HOST_P4)
    flashPersistEnabled = false;
    (void)enabled;
    (void)intervalMin;
#else
    if (intervalMin < HISTORY_FLASH_BACKUP_INTERVAL_MIN_MIN) {
        intervalMin = HISTORY_FLASH_BACKUP_INTERVAL_MIN_MIN;
    }
    if (intervalMin > HISTORY_FLASH_BACKUP_INTERVAL_MIN_MAX) {
        intervalMin = HISTORY_FLASH_BACKUP_INTERVAL_MIN_MAX;
    }
    flashBackupIntervalMinutes = intervalMin;
    flashPersistEnabled = enabled;
    if (flashPersistEnabled) {
        lastFlashBackupMs = millis();
    }
#if !defined(HISTORY_STORE_UNIT_TEST)
    historyLogInfo("History flash persist applied: enabled=%d interval=%u min",
        flashPersistEnabled ? 1 : 0,
        (unsigned)flashBackupIntervalMinutes
    );
#endif
#endif
}

uint32_t HistoryStore::flashSecondsToSave() const {
    if (!flashPersistEnabled) {
        return 0;
    }
    const unsigned long intervalMs =
        (unsigned long)flashBackupIntervalMinutes * 60000UL;
    const unsigned long elapsed = millis() - lastFlashBackupMs;
    if (elapsed >= intervalMs) {
        return 0;
    }
    return (uint32_t)((intervalMs - elapsed + 999UL) / 1000UL);
}

uint32_t HistoryStore::sdSecondsToSave() const {
    if (!persistOnSd()) {
        return 0;
    }
    const unsigned long intervalMs =
        (unsigned long)sdBackupIntervalMinutes * 60000UL;
    const unsigned long elapsed = millis() - lastSdBackupMs;
    if (elapsed >= intervalMs) {
        return 0;
    }
    return (uint32_t)((intervalMs - elapsed + 999UL) / 1000UL);
}

void HistoryStore::loop() {
    if (!available()) {
        return;
    }
    const unsigned long intervalMs = (unsigned long)sweepIntervalMin * 60000UL;
    if (millis() - lastSweepMs >= intervalMs) {
        lastSweepMs = millis();
        sweepAll();
    }
#if !defined(HISTORY_STORE_UNIT_TEST) && defined(BOARD_HOST_P4)
    if (persistOnSd()) {
        const unsigned long backupIntervalMs =
            (unsigned long)sdBackupIntervalMinutes * 60000UL;
        if (millis() - lastSdBackupMs >= backupIntervalMs) {
            historyLogInfo("History SD periodic backup start (interval=%u min, slabUsed=%lu KiB)",
                (unsigned)sdBackupIntervalMinutes,
                (unsigned long)stats().slabUsedKiB
            );
            if (persistSnapshot()) {
                lastSdBackupMs = millis();
                LOGGER.info("History SD periodic backup ok");
            } else {
                lastSdBackupMs = millis();
                LOGGER.warning("History SD periodic backup failed (see prior History * reason)");
            }
        }
    }
#endif
#if !defined(HISTORY_STORE_UNIT_TEST) && !defined(BOARD_HOST_P4)
    if (flashPersistEnabled) {
        const unsigned long flashIntervalMs =
            (unsigned long)flashBackupIntervalMinutes * 60000UL;
        if (millis() - lastFlashBackupMs >= flashIntervalMs) {
            historyLogInfo("History flash periodic backup start (interval=%u min, slabUsed=%lu KiB)",
                (unsigned)flashBackupIntervalMinutes,
                (unsigned long)stats().slabUsedKiB
            );
            if (persistSnapshot()) {
                lastFlashBackupMs = millis();
                LOGGER.info("History flash periodic backup ok");
            } else {
                lastFlashBackupMs = millis();
                LOGGER.warning("History flash periodic backup failed (see prior History * reason)");
            }
        }
    }
#endif
}

void HistoryStore::sweepAll() {
    const time_t nowUnix = historyWallClockUnix();
    if (!clockIsSane(nowUnix)) {
        return;
    }
    const uint32_t nowEpoch = unixToEpoch2010(nowUnix);
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (!series[index].used) {
            continue;
        }
        purgeOutdated(&series[index], nowEpoch);
    }
}

void HistoryStore::forEachSeriesWithLastSample(
    void (*visitor)(
        const HistorySeriesKey &key,
        HistoryValueType valueType,
        float floatValue,
        int32_t intValue,
        bool boolValue,
        const char *stringValue,
        void *context
    ),
    void *context
) const {
    if (visitor == nullptr || series == nullptr || !available()) {
        return;
    }
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        const SeriesRuntime &runtime = series[index];
        if (!runtime.used || !runtime.hasLast) {
            continue;
        }
        visitor(
            runtime.key,
            runtime.valueType,
            runtime.lastFloat,
            runtime.lastInt,
            runtime.lastBool,
            runtime.valueType == HistoryValueString ? runtime.lastString : nullptr,
            context
        );
    }
}

bool HistoryStore::seriesValueType(const HistorySeriesKey &key, HistoryValueType *outType) const {
    if (outType == nullptr) {
        return false;
    }
    const SeriesRuntime *runtime = findSeries(key);
    if (runtime == nullptr || !runtime->used) {
        return false;
    }
    *outType = runtime->valueType;
    return true;
}

bool HistoryStore::queryFloat(
    const HistorySeriesKey &key,
    uint32_t fromEpoch2010,
    uint32_t toEpoch2010,
    uint16_t maxPoints,
    HistoryFloatSample *outSamples,
    uint16_t *outCount,
    uint8_t beforeCount,
    uint8_t afterCount
) const {
    return queryRecords(
        key,
        HistoryValueFloat,
        fromEpoch2010,
        toEpoch2010,
        maxPoints,
        outSamples,
        sizeof(HistoryFloatSample),
        outCount,
        beforeCount,
        afterCount
    );
}

bool HistoryStore::queryInt(
    const HistorySeriesKey &key,
    uint32_t fromEpoch2010,
    uint32_t toEpoch2010,
    uint16_t maxPoints,
    HistoryIntSample *outSamples,
    uint16_t *outCount,
    uint8_t beforeCount,
    uint8_t afterCount
) const {
    return queryRecords(
        key,
        HistoryValueInt,
        fromEpoch2010,
        toEpoch2010,
        maxPoints,
        outSamples,
        sizeof(HistoryIntSample),
        outCount,
        beforeCount,
        afterCount
    );
}

bool HistoryStore::queryBool(
    const HistorySeriesKey &key,
    uint32_t fromEpoch2010,
    uint32_t toEpoch2010,
    uint16_t maxPoints,
    HistoryBoolSample *outSamples,
    uint16_t *outCount,
    uint8_t beforeCount,
    uint8_t afterCount
) const {
    return queryRecords(
        key,
        HistoryValueBool,
        fromEpoch2010,
        toEpoch2010,
        maxPoints,
        outSamples,
        sizeof(HistoryBoolSample),
        outCount,
        beforeCount,
        afterCount
    );
}

bool HistoryStore::queryString(
    const HistorySeriesKey &key,
    uint32_t fromEpoch2010,
    uint32_t toEpoch2010,
    uint16_t maxPoints,
    HistoryStringSample *outSamples,
    uint16_t *outCount,
    uint8_t beforeCount,
    uint8_t afterCount
) const {
    return queryRecords(
        key,
        HistoryValueString,
        fromEpoch2010,
        toEpoch2010,
        maxPoints,
        outSamples,
        sizeof(HistoryStringSample),
        outCount,
        beforeCount,
        afterCount
    );
}

bool HistoryStore::queryBinarySummary(
    const HistorySeriesKey &key,
    uint32_t fromEpoch2010,
    uint32_t toEpoch2010,
    bool hasThreshold,
    float threshold,
    HistoryBinarySummary *outSummary
) const {
    if (outSummary == nullptr) {
        return false;
    }
    outSummary->valid = false;
    outSummary->onSeconds = 0;
    outSummary->offSeconds = 0;
    if (fromEpoch2010 > toEpoch2010) {
        return true;
    }
    const SeriesRuntime *runtime = findSeries(key);
    if (runtime == nullptr || !runtime->used) {
        return true;
    }
    if ((runtime->valueType == HistoryValueFloat || runtime->valueType == HistoryValueInt)
        && (!hasThreshold || !isfinite(threshold))) {
        return true;
    }
    const EntryHeader *header = (const EntryHeader *)runtime->entryBytes;
    const PageRecord *records =
        (const PageRecord *)(runtime->entryBytes + HISTORY_ENTRY_HEADER_BYTES);
    const uint16_t pageCountLocal = entryPageCount(runtime);
    if (pageCountLocal == 0) {
        return true;
    }

    auto decodeState = [&](const uint8_t *valueBytes, uint8_t blockLength, HistoryBinaryState &stateOut) {
        if (runtime->valueType == HistoryValueBool) {
            if (blockLength < 1) {
                stateOut = HistoryBinaryUnknown;
                return;
            }
            stateOut = valueBytes[0] != 0 ? HistoryBinaryOn : HistoryBinaryOff;
            return;
        }
        if (runtime->valueType == HistoryValueString) {
            char token[kHistoryValueTextMaxLen];
            memset(token, 0, sizeof(token));
            const size_t copyLen = blockLength < kHistoryValueTextMaxChars
                ? (size_t)blockLength
                : kHistoryValueTextMaxChars;
            memcpy(token, valueBytes, copyLen);
            stateOut = historyClassifyBinaryToken(token);
            return;
        }
        if (runtime->valueType == HistoryValueFloat) {
            if (blockLength < sizeof(float)) {
                stateOut = HistoryBinaryUnknown;
                return;
            }
            float value = 0.0f;
            memcpy(&value, valueBytes, sizeof(value));
            if (!isfinite(value)) {
                stateOut = HistoryBinaryOff;
                return;
            }
            stateOut = (double)value >= (double)threshold
                ? HistoryBinaryOn
                : HistoryBinaryOff;
            return;
        }
        if (runtime->valueType == HistoryValueInt) {
            if (blockLength < sizeof(int32_t)) {
                stateOut = HistoryBinaryUnknown;
                return;
            }
            int32_t value = 0;
            memcpy(&value, valueBytes, sizeof(value));
            stateOut = (double)value >= (double)threshold
                ? HistoryBinaryOn
                : HistoryBinaryOff;
            return;
        }
        stateOut = HistoryBinaryUnknown;
    };

    auto addDuration = [&](bool on, uint32_t start, uint32_t end) {
        if (end <= start) {
            return;
        }
        const uint64_t seconds = (uint64_t)(end - start);
        if (on) {
            outSummary->onSeconds += seconds;
        } else {
            outSummary->offSeconds += seconds;
        }
    };

    bool seedSeen = false;
    bool seedInvalid = false;
    bool seedOn = false;
    bool sawInRange = false;
    bool invalid = false;
    bool haveState = false;
    bool currentOn = false;
    uint32_t currentStart = fromEpoch2010;

    uint16_t pageIndex = header->oldestIndex;
    for (uint16_t seen = 0; seen < pageCountLocal && !invalid; seen++) {
        const PageRecord &record = records[pageIndex];
        if (record.pageSlot != 0xFFFFFFFFu && record.pageSlot < pageCount) {
            const uint8_t *page = pagePtr((uint16_t)record.pageSlot);
            if (page != nullptr) {
                const PageHeader *pageHeader = (const PageHeader *)page;
                const uint8_t blockLength = pageHeader->blockLength;
                if (blockLength != 0 && blockLength <= kReportableValueTextMaxChars) {
                    const uint16_t recordBytes = (uint16_t)(4u + blockLength);
                    const uint16_t maxRecords =
                        (uint16_t)((HISTORY_PAGE_BYTES - sizeof(PageHeader)) / recordBytes);
                    const uint16_t safeCount = pageHeader->recordsCount > maxRecords
                        ? maxRecords
                        : pageHeader->recordsCount;
                    for (uint16_t recordIndex = 0; recordIndex < safeCount; recordIndex++) {
                        const uint8_t *recordPtr =
                            page + sizeof(PageHeader) + (size_t)recordIndex * recordBytes;
                        uint32_t epoch2010 = 0;
                        memcpy(&epoch2010, recordPtr, 4);
                        if (epoch2010 > toEpoch2010) {
                            continue;
                        }
                        HistoryBinaryState state = HistoryBinaryUnknown;
                        decodeState(recordPtr + 4, blockLength, state);
                        if (epoch2010 < fromEpoch2010) {
                            seedSeen = true;
                            if (state == HistoryBinaryUnknown) {
                                seedInvalid = true;
                            } else {
                                seedInvalid = false;
                                seedOn = state == HistoryBinaryOn;
                            }
                            continue;
                        }
                        if (state == HistoryBinaryUnknown) {
                            invalid = true;
                            break;
                        }
                        if (!sawInRange) {
                            sawInRange = true;
                            if (epoch2010 > fromEpoch2010 && seedSeen) {
                                if (seedInvalid) {
                                    invalid = true;
                                    break;
                                }
                                haveState = true;
                                currentOn = seedOn;
                                currentStart = fromEpoch2010;
                            } else if (epoch2010 == fromEpoch2010) {
                                haveState = true;
                                currentOn = state == HistoryBinaryOn;
                                currentStart = fromEpoch2010;
                                continue;
                            } else {
                                haveState = true;
                                currentOn = state == HistoryBinaryOn;
                                currentStart = epoch2010;
                                continue;
                            }
                        }
                        if (!haveState) {
                            haveState = true;
                            currentOn = state == HistoryBinaryOn;
                            currentStart = epoch2010;
                            continue;
                        }
                        if (epoch2010 > currentStart) {
                            addDuration(currentOn, currentStart, epoch2010);
                        }
                        currentOn = state == HistoryBinaryOn;
                        currentStart = epoch2010;
                    }
                }
            }
        }
        pageIndex = (uint16_t)((pageIndex + 1) % maxPagesPerEntry);
    }

    if (invalid) {
        return true;
    }
    if (!sawInRange && !haveState) {
        if (seedSeen) {
            if (seedInvalid) {
                return true;
            }
            haveState = true;
            currentOn = seedOn;
            currentStart = fromEpoch2010;
        }
    }
    if (!haveState) {
        return true;
    }
    if (toEpoch2010 > currentStart) {
        addDuration(currentOn, currentStart, toEpoch2010);
    }
    outSummary->valid = true;
    return true;
}

bool HistoryStore::queryRecords(
    const HistorySeriesKey &key,
    HistoryValueType expectedType,
    uint32_t fromEpoch2010,
    uint32_t toEpoch2010,
    uint16_t maxPoints,
    void *outSamples,
    size_t sampleBytes,
    uint16_t *outCount,
    uint8_t beforeCount,
    uint8_t afterCount
) const {
    if (outSamples == nullptr || outCount == nullptr || sampleBytes == 0) {
        return false;
    }
    *outCount = 0;
    const SeriesRuntime *runtime = findSeries(key);
    if (runtime == nullptr || !runtime->used) {
        return true;
    }
    if (runtime->valueType != expectedType) {
        return false;
    }
    if (maxPoints == 0) {
        return true;
    }
    if (beforeCount > 64) {
        beforeCount = 64;
    }
    if (afterCount > 64) {
        afterCount = 64;
    }
    const EntryHeader *header = (const EntryHeader *)runtime->entryBytes;
    const PageRecord *records =
        (const PageRecord *)(runtime->entryBytes + HISTORY_ENTRY_HEADER_BYTES);
    const uint16_t pageCountLocal = entryPageCount(runtime);
    if (pageCountLocal == 0) {
        return true;
    }

    auto fillSample = [&](void *sampleSlot, uint32_t epoch2010, const uint8_t *valueBytes) {
        memset(sampleSlot, 0, sampleBytes);
        if (expectedType == HistoryValueFloat) {
            HistoryFloatSample *sample = (HistoryFloatSample *)sampleSlot;
            sample->epoch2010 = epoch2010;
            memcpy(&sample->value, valueBytes, sizeof(float));
        } else if (expectedType == HistoryValueInt) {
            HistoryIntSample *sample = (HistoryIntSample *)sampleSlot;
            sample->epoch2010 = epoch2010;
            memcpy(&sample->value, valueBytes, sizeof(int32_t));
        } else if (expectedType == HistoryValueBool) {
            HistoryBoolSample *sample = (HistoryBoolSample *)sampleSlot;
            sample->epoch2010 = epoch2010;
            sample->value = valueBytes[0] != 0;
        } else {
            HistoryStringSample *sample = (HistoryStringSample *)sampleSlot;
            sample->epoch2010 = epoch2010;
            const size_t copyLen =
                runtime->blockLength < kHistoryValueTextMaxChars
                    ? (size_t)runtime->blockLength
                    : kHistoryValueTextMaxChars;
            memcpy(sample->value, valueBytes, copyLen);
            sample->value[kHistoryValueTextMaxChars] = '\0';
        }
    };

    // Pass 1: count in-range and context samples (no large stack buffer).
    uint32_t matchCount = 0;
    uint32_t beforeMatches = 0;
    uint32_t afterMatches = 0;
    uint16_t pageIndex = header->oldestIndex;
    for (uint16_t seen = 0; seen < pageCountLocal; seen++) {
        const PageRecord &record = records[pageIndex];
        if (record.pageSlot != 0xFFFFFFFFu && record.pageSlot < pageCount) {
            uint8_t *page = pagePtr((uint16_t)record.pageSlot);
            if (page != nullptr) {
                PageHeader *pageHeader = (PageHeader *)page;
                const uint8_t blockLength = pageHeader->blockLength;
                if (blockLength == 0 || blockLength > kReportableValueTextMaxChars) {
                    pageIndex = (uint16_t)((pageIndex + 1) % maxPagesPerEntry);
                    continue;
                }
                const uint16_t recordBytes = (uint16_t)(4u + blockLength);
                const uint16_t maxRecords =
                    (uint16_t)((HISTORY_PAGE_BYTES - sizeof(PageHeader)) / recordBytes);
                const uint16_t safeCount =
                    pageHeader->recordsCount > maxRecords ? maxRecords : pageHeader->recordsCount;
                for (uint16_t recordIndex = 0; recordIndex < safeCount; recordIndex++) {
                    const uint8_t *recordPtr =
                        page + sizeof(PageHeader) + (size_t)recordIndex * recordBytes;
                    uint32_t epoch2010 = 0;
                    memcpy(&epoch2010, recordPtr, 4);
                    if (epoch2010 < fromEpoch2010) {
                        beforeMatches++;
                    } else if (epoch2010 > toEpoch2010) {
                        afterMatches++;
                    } else {
                        matchCount++;
                    }
                }
            }
        }
        pageIndex = (uint16_t)((pageIndex + 1) % maxPagesPerEntry);
    }

    uint32_t actualBefore = beforeCount < beforeMatches ? beforeCount : beforeMatches;
    uint32_t actualAfter = afterCount < afterMatches ? afterCount : afterMatches;
    uint32_t contextBudget = maxPoints;
    if (matchCount > 0) {
        contextBudget = maxPoints > 1 ? (uint32_t)maxPoints - 1u : 0u;
    }
    if (actualBefore + actualAfter > contextBudget) {
        uint32_t excess = actualBefore + actualAfter - contextBudget;
        uint32_t trimAfter = actualAfter < excess ? actualAfter : excess;
        actualAfter -= trimAfter;
        excess -= trimAfter;
        uint32_t trimBefore = actualBefore < excess ? actualBefore : excess;
        actualBefore -= trimBefore;
    }
    const uint32_t inRangeBudget = (uint32_t)maxPoints - actualBefore - actualAfter;
    const uint32_t inRangeOut = matchCount < inRangeBudget ? matchCount : inRangeBudget;
    const uint32_t totalOut = actualBefore + inRangeOut + actualAfter;
    if (totalOut == 0) {
        return true;
    }

    // Pass 2: fill immediate before context, sampled in-range points, then
    // immediate after context, in ascending time order.
    const uint32_t beforeSkip = beforeMatches > actualBefore ? beforeMatches - actualBefore : 0;
    const uint32_t afterBase = actualBefore + inRangeOut;
    uint32_t beforeSeen = 0;
    uint32_t beforeOut = 0;
    uint32_t matchIndex = 0;
    uint32_t rangeOut = 0;
    uint32_t afterOut = 0;
    uint32_t nextTake = 0;
    pageIndex = header->oldestIndex;
    for (uint16_t seen = 0;
         seen < pageCountLocal && (beforeOut + rangeOut + afterOut) < totalOut;
         seen++) {
        const PageRecord &record = records[pageIndex];
        if (record.pageSlot != 0xFFFFFFFFu && record.pageSlot < pageCount) {
            uint8_t *page = pagePtr((uint16_t)record.pageSlot);
            if (page != nullptr) {
                PageHeader *pageHeader = (PageHeader *)page;
                const uint8_t blockLength = pageHeader->blockLength;
                if (blockLength == 0 || blockLength > kReportableValueTextMaxChars) {
                    pageIndex = (uint16_t)((pageIndex + 1) % maxPagesPerEntry);
                    continue;
                }
                const uint16_t recordBytes = (uint16_t)(4u + blockLength);
                const uint16_t maxRecords =
                    (uint16_t)((HISTORY_PAGE_BYTES - sizeof(PageHeader)) / recordBytes);
                const uint16_t safeCount =
                    pageHeader->recordsCount > maxRecords ? maxRecords : pageHeader->recordsCount;
                for (uint16_t recordIndex = 0; recordIndex < safeCount; recordIndex++) {
                    const uint8_t *recordPtr =
                        page + sizeof(PageHeader) + (size_t)recordIndex * recordBytes;
                    uint32_t epoch2010 = 0;
                    memcpy(&epoch2010, recordPtr, 4);
                    if (epoch2010 < fromEpoch2010) {
                        if (beforeSeen >= beforeSkip && beforeOut < actualBefore) {
                            uint8_t *sampleSlot =
                                (uint8_t *)outSamples + (size_t)beforeOut * sampleBytes;
                            fillSample(sampleSlot, epoch2010, recordPtr + 4);
                            beforeOut++;
                        }
                        beforeSeen++;
                        continue;
                    }
                    if (epoch2010 > toEpoch2010) {
                        if (afterOut < actualAfter) {
                            uint8_t *sampleSlot =
                                (uint8_t *)outSamples
                                + (size_t)(afterBase + afterOut) * sampleBytes;
                            fillSample(sampleSlot, epoch2010, recordPtr + 4);
                            afterOut++;
                        }
                        continue;
                    }
                    if (rangeOut < inRangeOut) {
                        const bool take =
                            (inRangeOut == matchCount)
                            || (matchIndex == nextTake)
                            || (rangeOut + 1 == inRangeOut && matchIndex + 1 == matchCount);
                        if (take) {
                            uint8_t *sampleSlot =
                                (uint8_t *)outSamples
                                + (size_t)(actualBefore + rangeOut) * sampleBytes;
                            fillSample(sampleSlot, epoch2010, recordPtr + 4);
                            rangeOut++;
                            if (inRangeOut > 1 && matchCount > 1) {
                                nextTake =
                                    rangeOut * (matchCount - 1) / (inRangeOut - 1);
                            }
                        }
                    }
                    matchIndex++;
                }
            }
        }
        pageIndex = (uint16_t)((pageIndex + 1) % maxPagesPerEntry);
    }
    *outCount = (uint16_t)(beforeOut + rangeOut + afterOut);
    return true;
}

HistoryStoreStats HistoryStore::stats() const {
    HistoryStoreStats result{};
    result.entriesCount = seriesCount;
    result.pagesTotal = pageCount;
    result.valuesStored = countValuesInPages();
    uint16_t used = 0;
    if (freeBitmap != nullptr) {
        for (uint16_t slot = 0; slot < pageCount; slot++) {
            const uint16_t byteIndex = slot / 8;
            const uint8_t bitMask = (uint8_t)(1u << (slot % 8));
            if ((freeBitmap[byteIndex] & bitMask) == 0) {
                used++;
            }
        }
    }
    result.pagesUsed = used;
    result.slabUsedKiB = ((uint32_t)used * HISTORY_PAGE_BYTES) / 1024u;
    return result;
}

uint32_t HistoryStore::crc32Update(uint32_t crc, const uint8_t *data, size_t len) const {
    for (size_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            const uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return crc;
}

uint32_t HistoryStore::crc32Finish(uint32_t crc) const {
    return ~crc;
}

bool HistoryStore::littleFsHasConfigSafeSpace(size_t extraBytes) const {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)extraBytes;
    return true;
#else
    const size_t total = LittleFS.totalBytes();
    const size_t used = LittleFS.usedBytes();
    const size_t freeBytes = total > used ? (total - used) : 0;
    const size_t needed = extraBytes + kSnapshotConfigHeadroomBytes;
    if (freeBytes >= needed) {
        return true;
    }
    historyLogWarning("History LittleFS space short: free=%lu need=%lu (snap=%lu + headroom=%lu) used=%lu total=%lu",
        (unsigned long)freeBytes,
        (unsigned long)needed,
        (unsigned long)extraBytes,
        (unsigned long)kSnapshotConfigHeadroomBytes,
        (unsigned long)used,
        (unsigned long)total
    );
    return false;
#endif
}

bool HistoryStore::snapshotFilePresent() const {
#if defined(HISTORY_STORE_UNIT_TEST)
    return false;
#else
#if defined(BOARD_HOST_P4)
    if (persistOnSd()) {
        if (sdBackend == nullptr) {
            return false;
        }
        if (!sdBackend->remount()) {
            return false;
        }
        const bool present = SD_MMC.exists(kSnapshotPath);
        if (present) {
            File snap = SD_MMC.open(kSnapshotPath, "r");
            if (snap) {
                sdBackend->setHistorySnapshotBytes(snap.size());
                snap.close();
            }
        } else {
            sdBackend->clearHistorySnapshotSize();
        }
        sdBackend->refreshSizeCache();
        sdBackend->unmount();
        return present;
    }
#endif
    return LittleFS.exists(kSnapshotPath);
#endif
}

void HistoryStore::discardSnapshotFile() {
#if !defined(HISTORY_STORE_UNIT_TEST)
#if defined(BOARD_HOST_P4)
    if (persistOnSd()) {
        if (sdBackend == nullptr || !sdBackend->remount()) {
            return;
        }
        if (SD_MMC.exists(kSnapshotTempPath)) {
            SD_MMC.remove(kSnapshotTempPath);
        }
        if (SD_MMC.exists(kSnapshotPath)) {
            SD_MMC.remove(kSnapshotPath);
        }
        sdBackend->clearHistorySnapshotSize();
        sdBackend->refreshSizeCache();
        sdBackend->unmount();
        return;
    }
#endif
    if (LittleFS.exists(kSnapshotTempPath)) {
        LittleFS.remove(kSnapshotTempPath);
    }
    if (LittleFS.exists(kSnapshotPath)) {
        LittleFS.remove(kSnapshotPath);
    }
    cachedFlashSnapshotKiB = 0;
#endif
}

bool HistoryStore::writeSnapshotStreaming() const {
#if defined(HISTORY_STORE_UNIT_TEST)
    return false;
#else
    if (!available() || series == nullptr) {
        return false;
    }

    const uint16_t mapCap = pageCount > 0 ? pageCount : 1;
    uint16_t *slotMap = (uint16_t *)heap_caps_malloc(
        (size_t)mapCap * sizeof(uint16_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (slotMap == nullptr) {
        slotMap = (uint16_t *)malloc((size_t)mapCap * sizeof(uint16_t));
    }
    uint32_t *oldSlots = (uint32_t *)heap_caps_malloc(
        (size_t)mapCap * sizeof(uint32_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (oldSlots == nullptr) {
        oldSlots = (uint32_t *)malloc((size_t)mapCap * sizeof(uint32_t));
    }
    if (slotMap == nullptr || oldSlots == nullptr) {
        historyLogWarning(
            "History stream snapshot: map alloc failed (mapCap=%u)",
            (unsigned)mapCap
        );
        free(slotMap);
        free(oldSlots);
        return false;
    }
    for (uint16_t i = 0; i < mapCap; i++) {
        slotMap[i] = 0xFFFFu;
    }

    uint16_t usedSeries = 0;
    uint16_t packedPageCount = 0;
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (!series[index].used || series[index].entryBytes == nullptr) {
            continue;
        }
        usedSeries++;
        const uint16_t count = entryPageCount(&series[index]);
        if (count == 0) {
            continue;
        }
        EntryHeader *header = entryHeader(&series[index]);
        PageRecord *records = entryPageRecords(&series[index]);
        uint16_t pageIndex = header->oldestIndex;
        for (uint16_t n = 0; n < count; n++) {
            const uint32_t slot = records[pageIndex].pageSlot;
            if (slot != 0xFFFFFFFFu && slot < mapCap && slotMap[slot] == 0xFFFFu) {
                if (packedPageCount >= mapCap) {
                    free(slotMap);
                    free(oldSlots);
                    return false;
                }
                slotMap[slot] = packedPageCount;
                oldSlots[packedPageCount] = slot;
                packedPageCount++;
            }
            pageIndex = (uint16_t)((pageIndex + 1) % maxPagesPerEntry);
        }
    }

    const size_t payloadSeriesBytes =
        (size_t)usedSeries * (sizeof(SnapshotSeriesHeader) + (size_t)entrySize);
    const size_t payloadPageBytes = (size_t)packedPageCount * HISTORY_PAGE_BYTES;
    const size_t totalLen = sizeof(SnapshotFileHeader) + payloadSeriesBytes + payloadPageBytes;
    historyLogInfo(
        "History stream snapshot: series=%u packedPages=%u total=%lu KiB",
        (unsigned)usedSeries,
        (unsigned)packedPageCount,
        (unsigned long)((totalLen + 1023u) / 1024u)
    );

    SnapshotFileHeader fileHeader{};
    fileHeader.magic = kSnapshotMagic;
    fileHeader.formatVersion = kSnapshotFormatVersion;
    fileHeader.entrySize = entrySize;
    fileHeader.pageBytes = HISTORY_PAGE_BYTES;
    fileHeader.seriesCount = usedSeries;
    fileHeader.packedPageCount = packedPageCount;
    fileHeader.reserved0 = 0;
    fileHeader.valuesStored = countValuesInPages();
    fileHeader.payloadCrc = 0;

    auto writeAll = [](File &out, const uint8_t *data, size_t len) -> bool {
        size_t offset = 0;
        while (offset < len) {
            const size_t wrote = out.write(data + offset, len - offset);
            if (wrote == 0) {
                return false;
            }
            offset += wrote;
        }
        return true;
    };

    auto finishCommit = [&](File &out, bool onSd) -> bool {
        uint32_t crc = 0xFFFFFFFFu;
        // Payload CRC while streaming series + pages (header already written with crc=0).
        for (uint16_t index = 0; index < seriesCapacity; index++) {
            if (!series[index].used || series[index].entryBytes == nullptr) {
                continue;
            }
            SnapshotSeriesHeader seriesHeader{};
            memcpy(seriesHeader.ieee, series[index].key.ieee, 8);
            seriesHeader.kind = (uint8_t)series[index].key.kind;
            seriesHeader.channel = series[index].key.channel;
            seriesHeader.cluster = series[index].key.cluster;
            seriesHeader.attribute = series[index].key.attribute;
            seriesHeader.valueType = (uint8_t)series[index].valueType;
            seriesHeader.blockLength = series[index].blockLength;
            seriesHeader.hasLast = series[index].hasLast ? 1 : 0;
            seriesHeader.epsilon = series[index].epsilon;
            seriesHeader.lastFloat = series[index].lastFloat;
            seriesHeader.lastInt = series[index].lastInt;
            seriesHeader.lastBool = series[index].lastBool ? 1 : 0;
            memset(seriesHeader.lastString, 0, kHistoryValueTextMaxLen);
            if (series[index].lastString != nullptr) {
                memcpy(seriesHeader.lastString, series[index].lastString, kHistoryValueTextMaxLen);
                seriesHeader.lastString[kHistoryValueTextMaxChars] = '\0';
            }
            if (!writeAll(out, (const uint8_t *)&seriesHeader, sizeof(seriesHeader))) {
                return false;
            }
            crc = crc32Update(crc, (const uint8_t *)&seriesHeader, sizeof(seriesHeader));

            uint8_t *entryCopy = (uint8_t *)malloc(entrySize);
            if (entryCopy == nullptr) {
                return false;
            }
            memcpy(entryCopy, series[index].entryBytes, entrySize);
            PageRecord *outRecords = (PageRecord *)(entryCopy + HISTORY_ENTRY_HEADER_BYTES);
            for (uint16_t pageIndex = 0; pageIndex < maxPagesPerEntry; pageIndex++) {
                const uint32_t slot = outRecords[pageIndex].pageSlot;
                if (slot != 0xFFFFFFFFu && slot < mapCap && slotMap[slot] != 0xFFFFu) {
                    outRecords[pageIndex].pageSlot = slotMap[slot];
                } else if (slot != 0xFFFFFFFFu) {
                    outRecords[pageIndex].pageSlot = 0xFFFFFFFFu;
                }
            }
            if (!writeAll(out, entryCopy, entrySize)) {
                free(entryCopy);
                return false;
            }
            crc = crc32Update(crc, entryCopy, entrySize);
            free(entryCopy);
        }
        for (uint16_t packed = 0; packed < packedPageCount; packed++) {
            const uint8_t *src = pagePtr((uint16_t)oldSlots[packed]);
            if (src == nullptr) {
                return false;
            }
            if (!writeAll(out, src, HISTORY_PAGE_BYTES)) {
                return false;
            }
            crc = crc32Update(crc, src, HISTORY_PAGE_BYTES);
        }
        fileHeader.payloadCrc = crc32Finish(crc);
        out.flush();
        if (!out.seek(offsetof(SnapshotFileHeader, payloadCrc))) {
            return false;
        }
        if (!writeAll(out, (const uint8_t *)&fileHeader.payloadCrc, sizeof(fileHeader.payloadCrc))) {
            return false;
        }
        out.flush();
        out.close();
        (void)onSd;
        return true;
    };

#if defined(BOARD_HOST_P4)
    if (persistOnSd()) {
        if (sdBackend == nullptr || !sdBackend->remount()) {
            historyLogWarning("History stream SD: remount failed");
            free(slotMap);
            free(oldSlots);
            return false;
        }
        SD_MMC.mkdir(kSnapshotDir);
        if (SD_MMC.exists(kSnapshotTempPath)) {
            SD_MMC.remove(kSnapshotTempPath);
        }
        sdBackend->refreshSizeCache();
        const uint64_t totalBytes = SD_MMC.totalBytes();
        const uint64_t usedBytes = SD_MMC.usedBytes();
        uint64_t freeBytes = totalBytes > usedBytes ? (totalBytes - usedBytes) : 0;
        size_t oldSize = 0;
        if (SD_MMC.exists(kSnapshotPath)) {
            File oldFile = SD_MMC.open(kSnapshotPath, "r");
            if (oldFile) {
                oldSize = (size_t)oldFile.size();
                oldFile.close();
            }
        }
        if (freeBytes < (uint64_t)totalLen) {
            if (freeBytes + (uint64_t)oldSize >= (uint64_t)totalLen) {
                if (!SD_MMC.remove(kSnapshotPath)) {
                    sdBackend->unmount();
                    free(slotMap);
                    free(oldSlots);
                    return false;
                }
            } else {
                historyLogWarning(
                    "History stream SD insufficient space: free=%llu need=%lu",
                    (unsigned long long)freeBytes,
                    (unsigned long)totalLen
                );
                sdBackend->unmount();
                free(slotMap);
                free(oldSlots);
                return false;
            }
        }
        File out = SD_MMC.open(kSnapshotTempPath, "w");
        if (!out || !writeAll(out, (const uint8_t *)&fileHeader, sizeof(fileHeader))) {
            if (out) {
                out.close();
            }
            SD_MMC.remove(kSnapshotTempPath);
            LOGGER.warning("History stream SD: open/header write failed");
            sdBackend->unmount();
            free(slotMap);
            free(oldSlots);
            return false;
        }
        if (!finishCommit(out, true)) {
            out.close();
            SD_MMC.remove(kSnapshotTempPath);
            LOGGER.warning("History stream SD: payload write failed");
            sdBackend->unmount();
            free(slotMap);
            free(oldSlots);
            return false;
        }
        if (SD_MMC.exists(kSnapshotPath) && !SD_MMC.remove(kSnapshotPath)) {
            LOGGER.warning("History stream SD: remove old failed");
            sdBackend->unmount();
            free(slotMap);
            free(oldSlots);
            return false;
        }
        if (!SD_MMC.rename(kSnapshotTempPath, kSnapshotPath)) {
            LOGGER.error("History stream SD: rename failed");
            sdBackend->unmount();
            free(slotMap);
            free(oldSlots);
            return false;
        }
        sdBackend->setHistorySnapshotBytes(totalLen);
        sdBackend->refreshSizeCache();
        sdBackend->unmount();
        free(slotMap);
        free(oldSlots);
        LOGGER.info("History stream SD snapshot ok");
        return true;
    }
#endif

    if (LittleFS.exists(kSnapshotTempPath)) {
        LittleFS.remove(kSnapshotTempPath);
    }
    size_t oldFlashSize = 0;
    if (LittleFS.exists(kSnapshotPath)) {
        File oldFlash = LittleFS.open(kSnapshotPath, "r");
        if (oldFlash) {
            oldFlashSize = (size_t)oldFlash.size();
            oldFlash.close();
        }
    }
    if (!littleFsHasConfigSafeSpace(totalLen)) {
        const size_t total = LittleFS.totalBytes();
        const size_t used = LittleFS.usedBytes();
        const size_t freeBytes = total > used ? (total - used) : 0;
        if (freeBytes + oldFlashSize >= totalLen + kSnapshotConfigHeadroomBytes) {
            if (!LittleFS.remove(kSnapshotPath)) {
                free(slotMap);
                free(oldSlots);
                return false;
            }
        } else {
            free(slotMap);
            free(oldSlots);
            return false;
        }
        if (!littleFsHasConfigSafeSpace(totalLen)) {
            free(slotMap);
            free(oldSlots);
            return false;
        }
    }
    LittleFS.mkdir(kSnapshotDir);
    File out = LittleFS.open(kSnapshotTempPath, "w");
    if (!out || !writeAll(out, (const uint8_t *)&fileHeader, sizeof(fileHeader))) {
        if (out) {
            out.close();
        }
        LittleFS.remove(kSnapshotTempPath);
        free(slotMap);
        free(oldSlots);
        return false;
    }
    if (!finishCommit(out, false)) {
        out.close();
        LittleFS.remove(kSnapshotTempPath);
        free(slotMap);
        free(oldSlots);
        return false;
    }
    if (LittleFS.exists(kSnapshotPath)) {
        LittleFS.remove(kSnapshotPath);
    }
    if (!LittleFS.rename(kSnapshotTempPath, kSnapshotPath)) {
        LittleFS.remove(kSnapshotTempPath);
        free(slotMap);
        free(oldSlots);
        return false;
    }
    cachedFlashSnapshotKiB = (uint32_t)((totalLen + 512u) / 1024u);
    free(slotMap);
    free(oldSlots);
    historyLogInfo("History stream LittleFS snapshot ok (%lu KiB)", (unsigned long)cachedFlashSnapshotKiB);
    return true;
#endif
}

bool HistoryStore::writeSnapshotFile(const uint8_t *bytes, size_t len) const {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)bytes;
    (void)len;
    return false;
#else
    if (bytes == nullptr || len == 0) {
        LOGGER.warning("History writeSnapshotFile: empty buffer");
        return false;
    }
#if defined(BOARD_HOST_P4)
    if (persistOnSd()) {
        if (sdBackend == nullptr) {
            LOGGER.warning("History SD save: sdBackend null");
            return false;
        }
        historyLogInfo("History SD save: mount then 3-step commit (snapshot=%lu B / %lu KiB)",
            (unsigned long)len,
            (unsigned long)((len + 1023u) / 1024u)
        );
        if (!sdBackend->remount()) {
            LOGGER.warning("History SD remount failed before save");
            return false;
        }
        SD_MMC.mkdir(kSnapshotDir);
        if (SD_MMC.exists(kSnapshotTempPath)) {
            LOGGER.info("History SD reclaim leftover temp before save");
            SD_MMC.remove(kSnapshotTempPath);
        }

        sdBackend->refreshSizeCache();
        const uint64_t totalBytes = SD_MMC.totalBytes();
        const uint64_t usedBytes = SD_MMC.usedBytes();
        uint64_t freeBytes = totalBytes > usedBytes ? (totalBytes - usedBytes) : 0;
        size_t oldSize = 0;
        if (SD_MMC.exists(kSnapshotPath)) {
            File oldFile = SD_MMC.open(kSnapshotPath, "r");
            if (oldFile) {
                oldSize = (size_t)oldFile.size();
                oldFile.close();
            }
        }
        historyLogInfo("History SD space: free=%llu B old=%lu B need=%lu B (cap=%u MB freeMb=%u)",
            (unsigned long long)freeBytes,
            (unsigned long)oldSize,
            (unsigned long)len,
            (unsigned)sdBackend->capacityMb(),
            (unsigned)sdBackend->freeMb()
        );
        if (freeBytes < (uint64_t)len) {
            if (freeBytes + (uint64_t)oldSize >= (uint64_t)len) {
                historyLogWarning("History SD free %llu < snapshot %lu; removing old (%lu) to make room",
                    (unsigned long long)freeBytes,
                    (unsigned long)len,
                    (unsigned long)oldSize
                );
                if (!SD_MMC.remove(kSnapshotPath)) {
                    LOGGER.warning("History SD could not remove old snapshot for space");
                    sdBackend->unmount();
                    return false;
                }
                freeBytes += (uint64_t)oldSize;
                oldSize = 0;
            } else {
                historyLogWarning("History SD insufficient space: free=%llu old=%lu need=%lu",
                    (unsigned long long)freeBytes,
                    (unsigned long)oldSize,
                    (unsigned long)len
                );
                sdBackend->unmount();
                return false;
            }
        }

        // Step 1: write all temp files. On any failure, leave old files intact when still present.
        File out = SD_MMC.open(kSnapshotTempPath, "w");
        if (!out) {
            LOGGER.warning("History SD step1 open temp failed; old files kept");
            sdBackend->unmount();
            return false;
        }
        const size_t written = out.write(bytes, len);
        out.flush();
        out.close();
        if (written != len) {
            SD_MMC.remove(kSnapshotTempPath);
            historyLogWarning("History SD step1 write incomplete: wrote=%lu need=%lu; old files kept",
                (unsigned long)written,
                (unsigned long)len
            );
            sdBackend->unmount();
            return false;
        }
        {
            File verify = SD_MMC.open(kSnapshotTempPath, "r");
            const size_t tempSize = verify ? verify.size() : 0;
            if (verify) {
                verify.close();
            }
            if (tempSize != len) {
                SD_MMC.remove(kSnapshotTempPath);
                historyLogWarning("History SD step1 size check failed: temp=%lu need=%lu; old files kept",
                    (unsigned long)tempSize,
                    (unsigned long)len
                );
                sdBackend->unmount();
                return false;
            }
        }
        LOGGER.info("History SD step1 temp write ok");

        // Step 2: only after all temps succeeded — remove old normal files.
        if (SD_MMC.exists(kSnapshotPath)) {
            if (!SD_MMC.remove(kSnapshotPath)) {
                LOGGER.warning("History SD step2 remove old failed; keeping temp");
                sdBackend->unmount();
                return false;
            }
        }
        LOGGER.info("History SD step2 old files removed");

        // Step 3: rename temp → normal. Keep temp on failure so data is not lost.
        if (!SD_MMC.rename(kSnapshotTempPath, kSnapshotPath)) {
            LOGGER.error("History SD step3 rename failed; temp left on card");
            sdBackend->unmount();
            return false;
        }
        LOGGER.info("History SD step3 rename ok; unmount");
        sdBackend->setHistorySnapshotBytes(len);
        sdBackend->refreshSizeCache();
        sdBackend->unmount();
        return true;
    }
#endif
    if (LittleFS.exists(kSnapshotTempPath)) {
        LOGGER.info("History LittleFS reclaim leftover temp before save");
        LittleFS.remove(kSnapshotTempPath);
    }
    size_t oldFlashSize = 0;
    if (LittleFS.exists(kSnapshotPath)) {
        File oldFlash = LittleFS.open(kSnapshotPath, "r");
        if (oldFlash) {
            oldFlashSize = (size_t)oldFlash.size();
            oldFlash.close();
        }
    }
    if (!littleFsHasConfigSafeSpace(len)) {
        const size_t total = LittleFS.totalBytes();
        const size_t used = LittleFS.usedBytes();
        const size_t freeBytes = total > used ? (total - used) : 0;
        if (freeBytes + oldFlashSize >= len + kSnapshotConfigHeadroomBytes) {
            historyLogWarning("History LittleFS free %lu < need %lu; removing old snapshot (%lu) to make room",
                (unsigned long)freeBytes,
                (unsigned long)(len + kSnapshotConfigHeadroomBytes),
                (unsigned long)oldFlashSize
            );
            if (!LittleFS.remove(kSnapshotPath)) {
                LOGGER.warning("History LittleFS could not remove old snapshot for space");
                return false;
            }
            oldFlashSize = 0;
        } else {
            historyLogWarning("History LittleFS insufficient space even with old reclaim: free=%lu old=%lu need=%lu",
                (unsigned long)freeBytes,
                (unsigned long)oldFlashSize,
                (unsigned long)len
            );
            return false;
        }
        if (!littleFsHasConfigSafeSpace(len)) {
            return false;
        }
    }
    LittleFS.mkdir(kSnapshotDir);
    File out = LittleFS.open(kSnapshotTempPath, "w");
    if (!out) {
        LOGGER.warning("History LittleFS open temp failed");
        return false;
    }
    const size_t written = out.write(bytes, len);
    out.flush();
    out.close();
    if (written != len) {
        LittleFS.remove(kSnapshotTempPath);
        historyLogWarning("History LittleFS write incomplete: wrote=%lu need=%lu",
            (unsigned long)written,
            (unsigned long)len
        );
        return false;
    }
    if (LittleFS.exists(kSnapshotPath)) {
        LittleFS.remove(kSnapshotPath);
    }
    if (!LittleFS.rename(kSnapshotTempPath, kSnapshotPath)) {
        LittleFS.remove(kSnapshotTempPath);
        LOGGER.warning("History LittleFS rename temp→snapshot failed");
        return false;
    }
    cachedFlashSnapshotKiB = (uint32_t)((len + 512u) / 1024u);
    historyLogInfo("History LittleFS snapshot saved (%lu KiB)",
        (unsigned long)cachedFlashSnapshotKiB
    );
    return true;
#endif
}

bool HistoryStore::readSnapshotFile(uint8_t **outBytes, size_t *outLen) const {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)outBytes;
    (void)outLen;
    return false;
#else
    if (outBytes == nullptr || outLen == nullptr) {
        historyLogWarning("History readSnapshotFile: reject null out pointers");
        return false;
    }
    *outBytes = nullptr;
    *outLen = 0;
#if defined(BOARD_HOST_P4)
    if (persistOnSd()) {
        if (sdBackend == nullptr || !sdBackend->remount()) {
            historyLogWarning("History readSnapshotFile: SD remount failed");
            return false;
        }
        File in = SD_MMC.open(kSnapshotPath, "r");
        if (!in) {
            sdBackend->clearHistorySnapshotSize();
            sdBackend->refreshSizeCache();
            sdBackend->unmount();
            return false;
        }
        const size_t len = in.size();
        if (len < sizeof(SnapshotFileHeader)) {
            historyLogWarning(
                "History readSnapshotFile: SD truncated len=%lu",
                (unsigned long)len
            );
            in.close();
            sdBackend->clearHistorySnapshotSize();
            sdBackend->refreshSizeCache();
            sdBackend->unmount();
            return false;
        }
        uint8_t *bytes = (uint8_t *)heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (bytes == nullptr) {
            bytes = (uint8_t *)malloc(len);
        }
        if (bytes == nullptr) {
            historyLogWarning(
                "History readSnapshotFile: SD alloc failed len=%lu",
                (unsigned long)len
            );
            in.close();
            sdBackend->unmount();
            return false;
        }
        const size_t got = in.read(bytes, len);
        in.close();
        if (got != len) {
            historyLogWarning(
                "History readSnapshotFile: SD short read got=%lu need=%lu",
                (unsigned long)got,
                (unsigned long)len
            );
            free(bytes);
            sdBackend->unmount();
            return false;
        }
        sdBackend->setHistorySnapshotBytes(len);
        sdBackend->refreshSizeCache();
        sdBackend->unmount();
        *outBytes = bytes;
        *outLen = len;
        return true;
    }
#endif
    File in = LittleFS.open(kSnapshotPath, "r");
    if (!in) {
        return false;
    }
    const size_t len = in.size();
    if (len < sizeof(SnapshotFileHeader)) {
        historyLogWarning(
            "History readSnapshotFile: LittleFS truncated len=%lu",
            (unsigned long)len
        );
        in.close();
        return false;
    }
    uint8_t *bytes = (uint8_t *)heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (bytes == nullptr) {
        bytes = (uint8_t *)malloc(len);
    }
    if (bytes == nullptr) {
        historyLogWarning(
            "History readSnapshotFile: LittleFS alloc failed len=%lu",
            (unsigned long)len
        );
        in.close();
        return false;
    }
    const size_t got = in.read(bytes, len);
    in.close();
    if (got != len) {
        historyLogWarning(
            "History readSnapshotFile: LittleFS short read got=%lu need=%lu",
            (unsigned long)got,
            (unsigned long)len
        );
        free(bytes);
        return false;
    }
    cachedFlashSnapshotKiB = (uint32_t)((len + 512u) / 1024u);
    *outBytes = bytes;
    *outLen = len;
    return true;
#endif
}

bool HistoryStore::buildSnapshot(uint8_t **outBytes, size_t *outLen) const {
    if (outBytes == nullptr || outLen == nullptr || !available() || series == nullptr) {
#if !defined(HISTORY_STORE_UNIT_TEST)
        historyLogWarning("History buildSnapshot: unavailable (out=%d avail=%d series=%d)",
            outBytes != nullptr && outLen != nullptr ? 1 : 0,
            available() ? 1 : 0,
            series != nullptr ? 1 : 0
        );
#endif
        return false;
    }
    *outBytes = nullptr;
    *outLen = 0;

    uint16_t usedSeries = 0;
    const uint16_t mapCap = pageCount > 0 ? pageCount : 1;
    uint16_t *slotMap = (uint16_t *)heap_caps_malloc(
        (size_t)mapCap * sizeof(uint16_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (slotMap == nullptr) {
        slotMap = (uint16_t *)malloc((size_t)mapCap * sizeof(uint16_t));
    }
    uint32_t *oldSlots = (uint32_t *)heap_caps_malloc(
        (size_t)mapCap * sizeof(uint32_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (oldSlots == nullptr) {
        oldSlots = (uint32_t *)malloc((size_t)mapCap * sizeof(uint32_t));
    }
    if (slotMap == nullptr || oldSlots == nullptr) {
#if !defined(HISTORY_STORE_UNIT_TEST)
        historyLogWarning("History buildSnapshot: map alloc failed (mapCap=%u spiram=%u free=%u)",
            (unsigned)mapCap,
            (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
            (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT)
        );
#endif
        free(slotMap);
        free(oldSlots);
        return false;
    }
    for (uint16_t i = 0; i < mapCap; i++) {
        slotMap[i] = 0xFFFFu;
    }
    uint16_t packedPageCount = 0;
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (!series[index].used || series[index].entryBytes == nullptr) {
            continue;
        }
        usedSeries++;
        const uint16_t count = entryPageCount(&series[index]);
        if (count == 0) {
            continue;
        }
        EntryHeader *header = entryHeader(&series[index]);
        PageRecord *records = entryPageRecords(&series[index]);
        uint16_t pageIndex = header->oldestIndex;
        for (uint16_t n = 0; n < count; n++) {
            const uint32_t slot = records[pageIndex].pageSlot;
            if (slot != 0xFFFFFFFFu && slot < mapCap && slotMap[slot] == 0xFFFFu) {
                if (packedPageCount >= mapCap) {
#if !defined(HISTORY_STORE_UNIT_TEST)
                    historyLogWarning("History buildSnapshot: packedPageCount overflow (mapCap=%u)",
                        (unsigned)mapCap
                    );
#endif
                    free(slotMap);
                    free(oldSlots);
                    return false;
                }
                slotMap[slot] = packedPageCount;
                oldSlots[packedPageCount] = slot;
                packedPageCount++;
            }
            pageIndex = (uint16_t)((pageIndex + 1) % maxPagesPerEntry);
        }
    }

    const size_t payloadSeriesBytes =
        (size_t)usedSeries * (sizeof(SnapshotSeriesHeader) + (size_t)entrySize);
    const size_t payloadPageBytes = (size_t)packedPageCount * HISTORY_PAGE_BYTES;
    const size_t totalLen = sizeof(SnapshotFileHeader) + payloadSeriesBytes + payloadPageBytes;
#if !defined(HISTORY_STORE_UNIT_TEST)
    historyLogInfo("History buildSnapshot: series=%u packedPages=%u total=%lu B (%lu KiB) spiramFree=%u",
        (unsigned)usedSeries,
        (unsigned)packedPageCount,
        (unsigned long)totalLen,
        (unsigned long)((totalLen + 1023u) / 1024u),
        (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM)
    );
#endif
    uint8_t *bytes = (uint8_t *)heap_caps_malloc(totalLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (bytes == nullptr) {
        bytes = (uint8_t *)malloc(totalLen);
    }
    if (bytes == nullptr) {
#if !defined(HISTORY_STORE_UNIT_TEST)
        historyLogWarning("History buildSnapshot: buffer alloc failed for %lu B (spiram=%u heap=%u)",
            (unsigned long)totalLen,
            (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
            (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT)
        );
#endif
        free(slotMap);
        free(oldSlots);
        return false;
    }
    memset(bytes, 0, totalLen);

    SnapshotFileHeader *fileHeader = (SnapshotFileHeader *)bytes;
    fileHeader->magic = kSnapshotMagic;
    fileHeader->formatVersion = kSnapshotFormatVersion;
    fileHeader->entrySize = entrySize;
    fileHeader->pageBytes = HISTORY_PAGE_BYTES;
    fileHeader->seriesCount = usedSeries;
    fileHeader->packedPageCount = packedPageCount;
    fileHeader->reserved0 = 0;
    fileHeader->valuesStored = countValuesInPages();
    fileHeader->payloadCrc = 0;

    uint8_t *cursor = bytes + sizeof(SnapshotFileHeader);
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (!series[index].used || series[index].entryBytes == nullptr) {
            continue;
        }
        SnapshotSeriesHeader *seriesHeader = (SnapshotSeriesHeader *)cursor;
        cursor += sizeof(SnapshotSeriesHeader);
        memcpy(seriesHeader->ieee, series[index].key.ieee, 8);
        seriesHeader->kind = (uint8_t)series[index].key.kind;
        seriesHeader->channel = series[index].key.channel;
        seriesHeader->cluster = series[index].key.cluster;
        seriesHeader->attribute = series[index].key.attribute;
        seriesHeader->valueType = (uint8_t)series[index].valueType;
        seriesHeader->blockLength = series[index].blockLength;
        seriesHeader->hasLast = series[index].hasLast ? 1 : 0;
        seriesHeader->epsilon = series[index].epsilon;
        seriesHeader->lastFloat = series[index].lastFloat;
        seriesHeader->lastInt = series[index].lastInt;
        seriesHeader->lastBool = series[index].lastBool ? 1 : 0;
        memset(seriesHeader->lastString, 0, kHistoryValueTextMaxLen);
        if (series[index].lastString != nullptr) {
            memcpy(seriesHeader->lastString, series[index].lastString, kHistoryValueTextMaxLen);
            seriesHeader->lastString[kHistoryValueTextMaxChars] = '\0';
        }

        memcpy(cursor, series[index].entryBytes, entrySize);
        PageRecord *outRecords =
            (PageRecord *)(cursor + HISTORY_ENTRY_HEADER_BYTES);
        for (uint16_t pageIndex = 0; pageIndex < maxPagesPerEntry; pageIndex++) {
            const uint32_t slot = outRecords[pageIndex].pageSlot;
            if (slot != 0xFFFFFFFFu && slot < mapCap && slotMap[slot] != 0xFFFFu) {
                outRecords[pageIndex].pageSlot = slotMap[slot];
            } else if (slot != 0xFFFFFFFFu) {
                outRecords[pageIndex].pageSlot = 0xFFFFFFFFu;
            }
        }
        cursor += entrySize;
    }

    for (uint16_t packed = 0; packed < packedPageCount; packed++) {
        const uint8_t *src = pagePtr((uint16_t)oldSlots[packed]);
        if (src == nullptr) {
#if !defined(HISTORY_STORE_UNIT_TEST)
            historyLogWarning("History buildSnapshot: missing page slot=%lu at packed=%u",
                (unsigned long)oldSlots[packed],
                (unsigned)packed
            );
#endif
            free(slotMap);
            free(oldSlots);
            free(bytes);
            return false;
        }
        memcpy(cursor, src, HISTORY_PAGE_BYTES);
        cursor += HISTORY_PAGE_BYTES;
    }

    free(slotMap);
    free(oldSlots);
    const size_t payloadLen = totalLen - sizeof(SnapshotFileHeader);
    fileHeader->payloadCrc = crc32Finish(
        crc32Update(0xFFFFFFFFu, bytes + sizeof(SnapshotFileHeader), payloadLen)
    );
    *outBytes = bytes;
    *outLen = totalLen;
    return true;
}

bool HistoryStore::applySnapshot(const uint8_t *bytes, size_t len) {
    if (bytes == nullptr || len < sizeof(SnapshotFileHeader) || !available() || series == nullptr) {
        historyLogWarning(
            "History applySnapshot: reject unavailable (bytes=%d len=%lu avail=%d)",
            bytes != nullptr ? 1 : 0,
            (unsigned long)len,
            available() ? 1 : 0
        );
        return false;
    }
    const SnapshotFileHeader *fileHeader = (const SnapshotFileHeader *)bytes;
    if (fileHeader->magic != kSnapshotMagic || fileHeader->formatVersion != kSnapshotFormatVersion) {
        historyLogWarning(
            "History applySnapshot: reject magic/version magic=0x%08lx ver=%u",
            (unsigned long)fileHeader->magic,
            (unsigned)fileHeader->formatVersion
        );
        return false;
    }
    if (fileHeader->pageBytes != HISTORY_PAGE_BYTES) {
        historyLogWarning(
            "History applySnapshot: reject pageBytes=%u expected=%u",
            (unsigned)fileHeader->pageBytes,
            (unsigned)HISTORY_PAGE_BYTES
        );
        return false;
    }
    if (!historyIsValidEntrySize(fileHeader->entrySize)) {
        historyLogWarning(
            "History applySnapshot: reject entrySize=%u",
            (unsigned)fileHeader->entrySize
        );
        return false;
    }
    const uint16_t savedEntrySize = fileHeader->entrySize;
    const uint16_t savedMaxPages = maxPagesForEntrySize(savedEntrySize);
    if (savedMaxPages == 0) {
        historyLogWarning("History applySnapshot: reject savedMaxPages=0 entrySize=%u",
            (unsigned)savedEntrySize
        );
        return false;
    }
    const size_t expected = sizeof(SnapshotFileHeader)
        + (size_t)fileHeader->seriesCount * (sizeof(SnapshotSeriesHeader) + (size_t)savedEntrySize)
        + (size_t)fileHeader->packedPageCount * HISTORY_PAGE_BYTES;
    if (len < expected) {
        historyLogWarning(
            "History applySnapshot: reject truncated len=%lu expected=%lu series=%u pages=%u",
            (unsigned long)len,
            (unsigned long)expected,
            (unsigned)fileHeader->seriesCount,
            (unsigned)fileHeader->packedPageCount
        );
        return false;
    }
    const size_t payloadLen = expected - sizeof(SnapshotFileHeader);
    const uint32_t crc = crc32Finish(
        crc32Update(0xFFFFFFFFu, bytes + sizeof(SnapshotFileHeader), payloadLen)
    );
    if (crc != fileHeader->payloadCrc) {
        historyLogWarning(
            "History applySnapshot: reject CRC got=0x%08lx want=0x%08lx payload=%lu",
            (unsigned long)crc,
            (unsigned long)fileHeader->payloadCrc,
            (unsigned long)payloadLen
        );
        return false;
    }

    historyLogInfo(
        "History applySnapshot: begin fileSeries=%u packedPages=%u entrySize=%u fileValues=%lu",
        (unsigned)fileHeader->seriesCount,
        (unsigned)fileHeader->packedPageCount,
        (unsigned)savedEntrySize,
        (unsigned long)fileHeader->valuesStored
    );

    // Keep-page scratch must not live on the main-task stack (3x256 uint32 ≈ 3 KiB);
    // P4 hardware stack guard panics when SP leaves the task stack during large restores.
    constexpr uint16_t kKeepCap = 256;
    uint32_t *keepScratch = (uint32_t *)heap_caps_malloc(
        (size_t)kKeepCap * sizeof(uint32_t) * 3u,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (keepScratch == nullptr) {
        keepScratch = (uint32_t *)malloc((size_t)kKeepCap * sizeof(uint32_t) * 3u);
    }
    if (keepScratch == nullptr) {
        historyLogWarning("History applySnapshot: reject keepScratch alloc");
        return false;
    }
    uint32_t *keepPacked = keepScratch;
    uint32_t *keepStart = keepScratch + kKeepCap;
    uint32_t *keepLast = keepScratch + (kKeepCap * 2u);

    const uint8_t *pageBase = bytes + sizeof(SnapshotFileHeader)
        + (size_t)fileHeader->seriesCount * (sizeof(SnapshotSeriesHeader) + (size_t)savedEntrySize);

    // Drop existing series so restore owns the slab.
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (series[index].used) {
            dropSeries(&series[index]);
        }
    }
    valuesStored = 0;

    uint16_t skippedSeries = 0;
    uint16_t restoredPages = 0;
    uint32_t overallStart = 0;
    uint32_t overallLast = 0;
    bool haveOverallRange = false;

    const uint8_t *cursor = bytes + sizeof(SnapshotFileHeader);
    for (uint16_t seriesIndex = 0; seriesIndex < fileHeader->seriesCount; seriesIndex++) {
        const SnapshotSeriesHeader *seriesHeader = (const SnapshotSeriesHeader *)cursor;
        cursor += sizeof(SnapshotSeriesHeader);
        const uint8_t *savedEntry = cursor;
        cursor += savedEntrySize;

        HistorySeriesKey key{};
        memcpy(key.ieee, seriesHeader->ieee, 8);
        key.kind = (HistorySeriesKind)seriesHeader->kind;
        key.channel = seriesHeader->channel;
        key.cluster = seriesHeader->cluster;
        key.attribute = seriesHeader->attribute;

        char ieeeFallback[20];
        const char *deviceName = historyDeviceLogName(
            deviceMapForLogs,
            key.ieee,
            ieeeFallback,
            sizeof(ieeeFallback)
        );

        const EntryHeader *savedHeader = (const EntryHeader *)savedEntry;
        const PageRecord *savedRecords =
            (const PageRecord *)(savedEntry + HISTORY_ENTRY_HEADER_BYTES);

        // Collect ring pages newest-first, then keep only what fits current entry size.
        uint16_t ringCount = 0;
        if (!(savedHeader->startDate == 0 && savedHeader->lastDate == 0
                && savedHeader->oldestIndex == 0 && savedHeader->newestIndex == 0
                && savedRecords[0].pageSlot == 0xFFFFFFFFu)) {
            if (savedHeader->newestIndex < savedMaxPages) {
                if (savedHeader->oldestIndex <= savedHeader->newestIndex) {
                    ringCount = (uint16_t)(savedHeader->newestIndex - savedHeader->oldestIndex + 1);
                } else {
                    ringCount =
                        (uint16_t)(savedMaxPages - savedHeader->oldestIndex + savedHeader->newestIndex
                                   + 1);
                }
            }
        }
        if (ringCount > savedMaxPages) {
            ringCount = savedMaxPages;
        }

        uint16_t keepCount = ringCount;
        if (keepCount > maxPagesPerEntry) {
            const uint16_t dropped = (uint16_t)(keepCount - maxPagesPerEntry);
            keepCount = maxPagesPerEntry;
            historyLogInfo(
                "History shrink entry %s ring=%u keep=%u droppedOldest=%u",
                deviceName,
                (unsigned)ringCount,
                (unsigned)keepCount,
                (unsigned)dropped
            );
        }

        uint16_t keepFilled = 0;
        if (ringCount > 0 && keepCount > 0) {
            const uint16_t skipOldest = (uint16_t)(ringCount - keepCount);
            uint16_t pageIndex = savedHeader->oldestIndex;
            for (uint16_t skip = 0; skip < skipOldest; skip++) {
                pageIndex = (uint16_t)((pageIndex + 1) % savedMaxPages);
            }
            for (uint16_t n = 0; n < keepCount; n++) {
                const PageRecord &rec = savedRecords[pageIndex];
                if (rec.pageSlot != 0xFFFFFFFFu
                    && rec.pageSlot < fileHeader->packedPageCount
                    && keepFilled < kKeepCap) {
                    keepPacked[keepFilled] = rec.pageSlot;
                    keepStart[keepFilled] = rec.startDate;
                    keepLast[keepFilled] = rec.lastDate;
                    keepFilled++;
                }
                pageIndex = (uint16_t)((pageIndex + 1) % savedMaxPages);
            }
        }

        uint16_t slabDropped = 0;
        while (keepFilled > 0) {
            const HistoryStoreStats now = stats();
            const uint16_t freePages =
                now.pagesTotal > now.pagesUsed ? (uint16_t)(now.pagesTotal - now.pagesUsed) : 0;
            if (freePages >= keepFilled) {
                break;
            }
            for (uint16_t i = 1; i < keepFilled; i++) {
                keepPacked[i - 1] = keepPacked[i];
                keepStart[i - 1] = keepStart[i];
                keepLast[i - 1] = keepLast[i];
            }
            keepFilled--;
            slabDropped++;
        }
        if (slabDropped > 0) {
            historyLogInfo(
                "History shrink slab %s droppedOldestPages=%u keep=%u",
                deviceName,
                (unsigned)slabDropped,
                (unsigned)keepFilled
            );
        }
        if (keepFilled == 0 && ringCount > 0) {
            skippedSeries++;
            historyLogWarning(
                "History skip %s ch=%u cl=0x%04x attr=0x%04x reason=slab",
                deviceName,
                (unsigned)key.channel,
                (unsigned)key.cluster,
                (unsigned)key.attribute
            );
            continue;
        }

        SeriesRuntime *slot = nullptr;
        for (uint16_t index = 0; index < seriesCapacity; index++) {
            if (!series[index].used) {
                slot = &series[index];
                break;
            }
        }
        if (slot == nullptr) {
            skippedSeries++;
            historyLogWarning(
                "History skip %s reason=seriesCapacity full=%u",
                deviceName,
                (unsigned)seriesCapacity
            );
            continue;
        }
        memset(slot, 0, sizeof(SeriesRuntime));
        slot->key = key;
        slot->valueType = (HistoryValueType)seriesHeader->valueType;
        slot->blockLength = seriesHeader->blockLength;
        slot->epsilon = seriesHeader->epsilon;
        slot->hasLast = seriesHeader->hasLast != 0;
        slot->lastFloat = seriesHeader->lastFloat;
        slot->lastInt = seriesHeader->lastInt;
        slot->lastBool = seriesHeader->lastBool != 0;
        slot->lastString = nullptr;
        if (slot->valueType == HistoryValueString) {
            if (!ensureLastStringBuffer(slot)) {
                skippedSeries++;
                historyLogWarning(
                    "History skip %s reason=stringBufferAlloc",
                    deviceName
                );
                continue;
            }
            memcpy(slot->lastString, seriesHeader->lastString, kHistoryValueTextMaxLen);
            slot->lastString[kHistoryValueTextMaxChars] = '\0';
        }
        slot->entryBytes = (uint8_t *)heap_caps_malloc(entrySize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (slot->entryBytes == nullptr) {
            if (slot->lastString != nullptr) {
                free(slot->lastString);
                slot->lastString = nullptr;
            }
            skippedSeries++;
            historyLogWarning(
                "History skip %s reason=entryAlloc entrySize=%u",
                deviceName,
                (unsigned)entrySize
            );
            continue;
        }
        memset(slot->entryBytes, 0, entrySize);
        PageRecord *records = entryPageRecords(slot);
        for (uint16_t pageIndex = 0; pageIndex < maxPagesPerEntry; pageIndex++) {
            records[pageIndex].pageSlot = 0xFFFFFFFFu;
        }

        EntryHeader *header = entryHeader(slot);
        header->startDate = 0;
        header->lastDate = 0;
        header->oldestIndex = 0;
        header->newestIndex = 0;

        uint16_t written = 0;
        for (uint16_t n = 0; n < keepFilled; n++) {
            const int16_t newSlot = acquirePage();
            if (newSlot < 0) {
                historyLogWarning(
                    "History pageAlloc fail %s written=%u keep=%u",
                    deviceName,
                    (unsigned)written,
                    (unsigned)keepFilled
                );
                break;
            }
            uint8_t *dst = pagePtr((uint16_t)newSlot);
            const uint8_t *src = pageBase + ((size_t)keepPacked[n] * HISTORY_PAGE_BYTES);
            memcpy(dst, src, HISTORY_PAGE_BYTES);
            records[written].pageSlot = (uint32_t)newSlot;
            records[written].startDate = keepStart[n];
            records[written].lastDate = keepLast[n];
            if (written == 0) {
                header->startDate = keepStart[n];
                header->oldestIndex = 0;
            }
            header->lastDate = keepLast[n];
            header->newestIndex = written;
            written++;
        }
        if (written == 0) {
            const int16_t firstSlot = acquirePage();
            if (firstSlot < 0) {
                heap_caps_free(slot->entryBytes);
                slot->entryBytes = nullptr;
                if (slot->lastString != nullptr) {
                    free(slot->lastString);
                    slot->lastString = nullptr;
                }
                skippedSeries++;
                historyLogWarning(
                    "History skip %s reason=emptyFirstPageAlloc",
                    deviceName
                );
                continue;
            }
            PageHeader *pageHeader = (PageHeader *)pagePtr((uint16_t)firstSlot);
            pageHeader->recordsCount = 0;
            pageHeader->blockLength = slot->blockLength;
            pageHeader->reserved = 0;
            records[0].pageSlot = (uint32_t)firstSlot;
            records[0].startDate = 0;
            records[0].lastDate = 0;
        }
        slot->used = true;
        seriesCount++;
        restoredPages = (uint16_t)(restoredPages + (written > 0 ? written : 1));

        uint32_t seriesValues = 0;
        const uint16_t pageCountForEntry = entryPageCount(slot);
        for (uint16_t pageIndex = 0; pageIndex < pageCountForEntry; pageIndex++) {
            if (records[pageIndex].pageSlot == 0xFFFFFFFFu) {
                continue;
            }
            const PageHeader *pageHeader =
                (const PageHeader *)pagePtr((uint16_t)records[pageIndex].pageSlot);
            if (pageHeader != nullptr) {
                seriesValues += pageHeader->recordsCount;
            }
        }
        if (seriesValues > 0 && (header->startDate != 0 || header->lastDate != 0)) {
            if (!haveOverallRange || header->startDate < overallStart) {
                overallStart = header->startDate;
            }
            if (!haveOverallRange || header->lastDate > overallLast) {
                overallLast = header->lastDate;
            }
            haveOverallRange = true;
        }

        if (seriesValues == 0) {
            historyLogInfo(
                "History %s ch=%u cl=0x%04x attr=0x%04x pages=%u values=0",
                deviceName,
                (unsigned)key.channel,
                (unsigned)key.cluster,
                (unsigned)key.attribute,
                (unsigned)(written > 0 ? written : 1)
            );
        } else {
            char startText[24];
            char lastText[24];
            historyFormatEpoch2010(header->startDate, startText, sizeof(startText));
            historyFormatEpoch2010(header->lastDate, lastText, sizeof(lastText));
            historyLogInfo(
                "History %s ch=%u cl=0x%04x attr=0x%04x pages=%u values=%lu start=%s last=%s",
                deviceName,
                (unsigned)key.channel,
                (unsigned)key.cluster,
                (unsigned)key.attribute,
                (unsigned)(written > 0 ? written : 1),
                (unsigned long)seriesValues,
                startText,
                lastText
            );
        }
    }

    refreshValuesStored();
    recomputeRestoredNewestFloor();

    if (fileHeader->seriesCount > 0 && seriesCount == 0) {
        historyLogWarning(
            "History applySnapshot: incomplete fileSeries=%u restored=0 skipped=%u (not coherent)",
            (unsigned)fileHeader->seriesCount,
            (unsigned)skippedSeries
        );
        heap_caps_free(keepScratch);
        return false;
    }

    char overallStartText[24];
    char overallLastText[24];
    historyFormatEpoch2010(haveOverallRange ? overallStart : 0, overallStartText, sizeof(overallStartText));
    historyFormatEpoch2010(haveOverallRange ? overallLast : 0, overallLastText, sizeof(overallLastText));
    if (seriesCount == 0) {
        historyLogInfo("History restore summary: empty (no series in snapshot or after load)");
    } else {
        historyLogInfo(
            "History restore summary: series=%u/%u skipped=%u pages=%u values=%lu start=%s last=%s",
            (unsigned)seriesCount,
            (unsigned)fileHeader->seriesCount,
            (unsigned)skippedSeries,
            (unsigned)restoredPages,
            (unsigned long)valuesStored,
            overallStartText,
            overallLastText
        );
    }
    heap_caps_free(keepScratch);
    return true;
}

bool HistoryStore::persistSnapshot() {
#if !defined(HISTORY_STORE_UNIT_TEST)
    HostForensicsScope forensics(
        HOST_FORENSICS_HISTORY_PERSIST_START,
        HOST_FORENSICS_HISTORY_PERSIST_END
    );
#endif
    if (!available()) {
        historyLogWarning("History persistSnapshot: store unavailable");
        return false;
    }
    // Pause live ingest for the whole build/write so the durable image is coherent.
    struct PersistQuiesceGuard {
        bool &flag;
        explicit PersistQuiesceGuard(bool &persistFlag) : flag(persistFlag) {
            flag = true;
        }
        ~PersistQuiesceGuard() {
            flag = false;
        }
    };
    PersistQuiesceGuard quiesce(persistQuiesced);

#if !defined(HISTORY_STORE_UNIT_TEST)
    // Prefer streaming: the live slab already occupies PSRAM; a second full copy often OOMs.
    if (writeSnapshotStreaming()) {
        return true;
    }
    historyLogWarning(
        "History persistSnapshot: streaming write failed; trying buffered only if free SPIRAM allows"
    );
#endif
    uint8_t *bytes = nullptr;
    size_t len = 0;
    if (!buildSnapshot(&bytes, &len) || bytes == nullptr) {
        // Large stores: buffered fallback is optional; streaming is the success path.
        historyLogWarning(
            "History persistSnapshot: buildSnapshot failed (buffered OOM or unavailable; slab already in PSRAM)"
        );
        return false;
    }
    const bool ok = writeSnapshotFile(bytes, len);
    if (!ok) {
        historyLogWarning("History persistSnapshot: writeSnapshotFile failed (len=%lu)",
            (unsigned long)len
        );
    }
    free(bytes);
    return ok;
}

bool HistoryStore::applySnapshotFromFile(File &in, size_t fileLen) {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)in;
    (void)fileLen;
    return false;
#else
    if (!available() || series == nullptr) {
        historyLogWarning("History stream restore: store unavailable");
        return false;
    }
    if (fileLen < sizeof(SnapshotFileHeader)) {
        historyLogWarning(
            "History stream restore: truncated fileLen=%lu",
            (unsigned long)fileLen
        );
        return false;
    }

    auto readExact = [](File &file, uint8_t *dest, size_t length) -> bool {
        size_t got = 0;
        while (got < length) {
            const size_t chunk = file.read(dest + got, length - got);
            if (chunk == 0) {
                return false;
            }
            got += chunk;
        }
        return true;
    };

    SnapshotFileHeader fileHeader{};
    if (!readExact(in, (uint8_t *)&fileHeader, sizeof(fileHeader))) {
        historyLogWarning("History stream restore: short header read");
        return false;
    }
    if (fileHeader.magic != kSnapshotMagic || fileHeader.formatVersion != kSnapshotFormatVersion) {
        historyLogWarning(
            "History stream restore: reject magic/version magic=0x%08lx ver=%u",
            (unsigned long)fileHeader.magic,
            (unsigned)fileHeader.formatVersion
        );
        return false;
    }
    if (fileHeader.pageBytes != HISTORY_PAGE_BYTES) {
        historyLogWarning(
            "History stream restore: reject pageBytes=%u expected=%u",
            (unsigned)fileHeader.pageBytes,
            (unsigned)HISTORY_PAGE_BYTES
        );
        return false;
    }
    if (!historyIsValidEntrySize(fileHeader.entrySize)) {
        historyLogWarning(
            "History stream restore: reject entrySize=%u",
            (unsigned)fileHeader.entrySize
        );
        return false;
    }
    const uint16_t savedEntrySize = fileHeader.entrySize;
    const uint16_t savedMaxPages = maxPagesForEntrySize(savedEntrySize);
    if (savedMaxPages == 0) {
        historyLogWarning(
            "History stream restore: reject savedMaxPages=0 entrySize=%u",
            (unsigned)savedEntrySize
        );
        return false;
    }
    const size_t expected = sizeof(SnapshotFileHeader)
        + (size_t)fileHeader.seriesCount * (sizeof(SnapshotSeriesHeader) + (size_t)savedEntrySize)
        + (size_t)fileHeader.packedPageCount * HISTORY_PAGE_BYTES;
    if (fileLen < expected) {
        historyLogWarning(
            "History stream restore: reject truncated len=%lu expected=%lu series=%u pages=%u",
            (unsigned long)fileLen,
            (unsigned long)expected,
            (unsigned)fileHeader.seriesCount,
            (unsigned)fileHeader.packedPageCount
        );
        return false;
    }
    const size_t payloadLen = expected - sizeof(SnapshotFileHeader);

    // Pass 1: chunked CRC (bounded buffer — slab already occupies PSRAM).
    constexpr size_t kCrcChunk = 4096;
    uint8_t *crcBuf = (uint8_t *)heap_caps_malloc(kCrcChunk, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (crcBuf == nullptr) {
        crcBuf = (uint8_t *)malloc(kCrcChunk);
    }
    if (crcBuf == nullptr) {
        historyLogWarning("History stream restore: CRC buffer alloc failed");
        return false;
    }
    uint32_t crc = 0xFFFFFFFFu;
    size_t remaining = payloadLen;
    while (remaining > 0) {
        const size_t want = remaining < kCrcChunk ? remaining : kCrcChunk;
        if (!readExact(in, crcBuf, want)) {
            historyLogWarning(
                "History stream restore: CRC short read remain=%lu",
                (unsigned long)remaining
            );
            free(crcBuf);
            return false;
        }
        crc = crc32Update(crc, crcBuf, want);
        remaining -= want;
    }
    free(crcBuf);
    crcBuf = nullptr;
    const uint32_t finishedCrc = crc32Finish(crc);
    if (finishedCrc != fileHeader.payloadCrc) {
        historyLogWarning(
            "History stream restore: reject CRC got=0x%08lx want=0x%08lx payload=%lu",
            (unsigned long)finishedCrc,
            (unsigned long)fileHeader.payloadCrc,
            (unsigned long)payloadLen
        );
        return false;
    }

    if (!in.seek(sizeof(SnapshotFileHeader))) {
        historyLogWarning("History stream restore: seek to payload failed");
        return false;
    }

    historyLogInfo(
        "History stream restore: begin fileSeries=%u packedPages=%u entrySize=%u fileValues=%lu",
        (unsigned)fileHeader.seriesCount,
        (unsigned)fileHeader.packedPageCount,
        (unsigned)savedEntrySize,
        (unsigned long)fileHeader.valuesStored
    );

    constexpr uint16_t kKeepCap = 256;
    uint32_t *keepScratch = (uint32_t *)heap_caps_malloc(
        (size_t)kKeepCap * sizeof(uint32_t) * 3u,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (keepScratch == nullptr) {
        keepScratch = (uint32_t *)malloc((size_t)kKeepCap * sizeof(uint32_t) * 3u);
    }
    if (keepScratch == nullptr) {
        historyLogWarning("History stream restore: keepScratch alloc failed");
        return false;
    }
    uint32_t *keepPacked = keepScratch;
    uint32_t *keepStart = keepScratch + kKeepCap;
    uint32_t *keepLast = keepScratch + (kKeepCap * 2u);

    uint16_t *packedToSlot = nullptr;
    if (fileHeader.packedPageCount > 0) {
        packedToSlot = (uint16_t *)heap_caps_malloc(
            (size_t)fileHeader.packedPageCount * sizeof(uint16_t),
            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
        );
        if (packedToSlot == nullptr) {
            packedToSlot = (uint16_t *)malloc((size_t)fileHeader.packedPageCount * sizeof(uint16_t));
        }
        if (packedToSlot == nullptr) {
            historyLogWarning("History stream restore: packedToSlot alloc failed");
            heap_caps_free(keepScratch);
            return false;
        }
        for (uint16_t packed = 0; packed < fileHeader.packedPageCount; packed++) {
            packedToSlot[packed] = 0xFFFFu;
        }
    }

    SnapshotSeriesHeader *seriesHeaderBuf = (SnapshotSeriesHeader *)heap_caps_malloc(
        sizeof(SnapshotSeriesHeader),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (seriesHeaderBuf == nullptr) {
        seriesHeaderBuf = (SnapshotSeriesHeader *)malloc(sizeof(SnapshotSeriesHeader));
    }
    uint8_t *savedEntryBuf = (uint8_t *)heap_caps_malloc(
        savedEntrySize,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (savedEntryBuf == nullptr) {
        savedEntryBuf = (uint8_t *)malloc(savedEntrySize);
    }
    if (seriesHeaderBuf == nullptr || savedEntryBuf == nullptr) {
        historyLogWarning("History stream restore: series/entry buffer alloc failed");
        free(seriesHeaderBuf);
        free(savedEntryBuf);
        free(packedToSlot);
        heap_caps_free(keepScratch);
        return false;
    }

    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (series[index].used) {
            dropSeries(&series[index]);
        }
    }
    valuesStored = 0;

    uint16_t skippedSeries = 0;
    uint16_t restoredPages = 0;
    uint32_t overallStart = 0;
    uint32_t overallLast = 0;
    bool haveOverallRange = false;

    for (uint16_t seriesIndex = 0; seriesIndex < fileHeader.seriesCount; seriesIndex++) {
        if (!readExact(in, (uint8_t *)seriesHeaderBuf, sizeof(SnapshotSeriesHeader))
            || !readExact(in, savedEntryBuf, savedEntrySize)) {
            historyLogWarning(
                "History stream restore: short series read at index=%u",
                (unsigned)seriesIndex
            );
            free(seriesHeaderBuf);
            free(savedEntryBuf);
            free(packedToSlot);
            heap_caps_free(keepScratch);
            return false;
        }
        const SnapshotSeriesHeader *seriesHeader = seriesHeaderBuf;
        const uint8_t *savedEntry = savedEntryBuf;

        HistorySeriesKey key{};
        memcpy(key.ieee, seriesHeader->ieee, 8);
        key.kind = (HistorySeriesKind)seriesHeader->kind;
        key.channel = seriesHeader->channel;
        key.cluster = seriesHeader->cluster;
        key.attribute = seriesHeader->attribute;

        char ieeeFallback[20];
        const char *deviceName = historyDeviceLogName(
            deviceMapForLogs,
            key.ieee,
            ieeeFallback,
            sizeof(ieeeFallback)
        );

        const EntryHeader *savedHeader = (const EntryHeader *)savedEntry;
        const PageRecord *savedRecords =
            (const PageRecord *)(savedEntry + HISTORY_ENTRY_HEADER_BYTES);

        uint16_t ringCount = 0;
        if (!(savedHeader->startDate == 0 && savedHeader->lastDate == 0
                && savedHeader->oldestIndex == 0 && savedHeader->newestIndex == 0
                && savedRecords[0].pageSlot == 0xFFFFFFFFu)) {
            if (savedHeader->newestIndex < savedMaxPages) {
                if (savedHeader->oldestIndex <= savedHeader->newestIndex) {
                    ringCount = (uint16_t)(savedHeader->newestIndex - savedHeader->oldestIndex + 1);
                } else {
                    ringCount =
                        (uint16_t)(savedMaxPages - savedHeader->oldestIndex + savedHeader->newestIndex
                                   + 1);
                }
            }
        }
        if (ringCount > savedMaxPages) {
            ringCount = savedMaxPages;
        }

        uint16_t keepCount = ringCount;
        if (keepCount > maxPagesPerEntry) {
            const uint16_t dropped = (uint16_t)(keepCount - maxPagesPerEntry);
            keepCount = maxPagesPerEntry;
            historyLogInfo(
                "History shrink entry %s ring=%u keep=%u droppedOldest=%u",
                deviceName,
                (unsigned)ringCount,
                (unsigned)keepCount,
                (unsigned)dropped
            );
        }

        uint16_t keepFilled = 0;
        if (ringCount > 0 && keepCount > 0) {
            const uint16_t skipOldest = (uint16_t)(ringCount - keepCount);
            uint16_t pageIndex = savedHeader->oldestIndex;
            for (uint16_t skip = 0; skip < skipOldest; skip++) {
                pageIndex = (uint16_t)((pageIndex + 1) % savedMaxPages);
            }
            for (uint16_t n = 0; n < keepCount; n++) {
                const PageRecord &rec = savedRecords[pageIndex];
                if (rec.pageSlot != 0xFFFFFFFFu
                    && rec.pageSlot < fileHeader.packedPageCount
                    && keepFilled < kKeepCap) {
                    keepPacked[keepFilled] = rec.pageSlot;
                    keepStart[keepFilled] = rec.startDate;
                    keepLast[keepFilled] = rec.lastDate;
                    keepFilled++;
                }
                pageIndex = (uint16_t)((pageIndex + 1) % savedMaxPages);
            }
        }

        uint16_t slabDropped = 0;
        while (keepFilled > 0) {
            const HistoryStoreStats now = stats();
            const uint16_t freePages =
                now.pagesTotal > now.pagesUsed ? (uint16_t)(now.pagesTotal - now.pagesUsed) : 0;
            if (freePages >= keepFilled) {
                break;
            }
            for (uint16_t i = 1; i < keepFilled; i++) {
                keepPacked[i - 1] = keepPacked[i];
                keepStart[i - 1] = keepStart[i];
                keepLast[i - 1] = keepLast[i];
            }
            keepFilled--;
            slabDropped++;
        }
        if (slabDropped > 0) {
            historyLogInfo(
                "History shrink slab %s droppedOldestPages=%u keep=%u",
                deviceName,
                (unsigned)slabDropped,
                (unsigned)keepFilled
            );
        }
        if (keepFilled == 0 && ringCount > 0) {
            skippedSeries++;
            historyLogWarning(
                "History skip %s ch=%u cl=0x%04x attr=0x%04x reason=slab",
                deviceName,
                (unsigned)key.channel,
                (unsigned)key.cluster,
                (unsigned)key.attribute
            );
            continue;
        }

        SeriesRuntime *slot = nullptr;
        for (uint16_t index = 0; index < seriesCapacity; index++) {
            if (!series[index].used) {
                slot = &series[index];
                break;
            }
        }
        if (slot == nullptr) {
            skippedSeries++;
            historyLogWarning(
                "History skip %s reason=seriesCapacity full=%u",
                deviceName,
                (unsigned)seriesCapacity
            );
            continue;
        }
        memset(slot, 0, sizeof(SeriesRuntime));
        slot->key = key;
        slot->valueType = (HistoryValueType)seriesHeader->valueType;
        slot->blockLength = seriesHeader->blockLength;
        slot->epsilon = seriesHeader->epsilon;
        slot->hasLast = seriesHeader->hasLast != 0;
        slot->lastFloat = seriesHeader->lastFloat;
        slot->lastInt = seriesHeader->lastInt;
        slot->lastBool = seriesHeader->lastBool != 0;
        slot->lastString = nullptr;
        if (slot->valueType == HistoryValueString) {
            if (!ensureLastStringBuffer(slot)) {
                skippedSeries++;
                historyLogWarning(
                    "History skip %s reason=stringBufferAlloc",
                    deviceName
                );
                continue;
            }
            memcpy(slot->lastString, seriesHeader->lastString, kHistoryValueTextMaxLen);
            slot->lastString[kHistoryValueTextMaxChars] = '\0';
        }
        slot->entryBytes = (uint8_t *)heap_caps_malloc(entrySize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (slot->entryBytes == nullptr) {
            if (slot->lastString != nullptr) {
                free(slot->lastString);
                slot->lastString = nullptr;
            }
            skippedSeries++;
            historyLogWarning(
                "History skip %s reason=entryAlloc entrySize=%u",
                deviceName,
                (unsigned)entrySize
            );
            continue;
        }
        memset(slot->entryBytes, 0, entrySize);
        PageRecord *records = entryPageRecords(slot);
        for (uint16_t pageIndex = 0; pageIndex < maxPagesPerEntry; pageIndex++) {
            records[pageIndex].pageSlot = 0xFFFFFFFFu;
        }

        EntryHeader *header = entryHeader(slot);
        header->startDate = 0;
        header->lastDate = 0;
        header->oldestIndex = 0;
        header->newestIndex = 0;

        uint16_t written = 0;
        for (uint16_t n = 0; n < keepFilled; n++) {
            const int16_t newSlot = acquirePage();
            if (newSlot < 0) {
                historyLogWarning(
                    "History pageAlloc fail %s written=%u keep=%u",
                    deviceName,
                    (unsigned)written,
                    (unsigned)keepFilled
                );
                break;
            }
            const uint32_t packedIndex = keepPacked[n];
            if (packedToSlot != nullptr && packedIndex < fileHeader.packedPageCount) {
                packedToSlot[packedIndex] = (uint16_t)newSlot;
            }
            records[written].pageSlot = (uint32_t)newSlot;
            records[written].startDate = keepStart[n];
            records[written].lastDate = keepLast[n];
            if (written == 0) {
                header->startDate = keepStart[n];
                header->oldestIndex = 0;
            }
            header->lastDate = keepLast[n];
            header->newestIndex = written;
            written++;
        }
        if (written == 0) {
            const int16_t firstSlot = acquirePage();
            if (firstSlot < 0) {
                heap_caps_free(slot->entryBytes);
                slot->entryBytes = nullptr;
                if (slot->lastString != nullptr) {
                    free(slot->lastString);
                    slot->lastString = nullptr;
                }
                skippedSeries++;
                historyLogWarning(
                    "History skip %s reason=emptyFirstPageAlloc",
                    deviceName
                );
                continue;
            }
            PageHeader *pageHeader = (PageHeader *)pagePtr((uint16_t)firstSlot);
            pageHeader->recordsCount = 0;
            pageHeader->blockLength = slot->blockLength;
            pageHeader->reserved = 0;
            records[0].pageSlot = (uint32_t)firstSlot;
            records[0].startDate = 0;
            records[0].lastDate = 0;
        }
        slot->used = true;
        seriesCount++;
        restoredPages = (uint16_t)(restoredPages + (written > 0 ? written : 1));

        // Per-series value counts filled after pages are streamed below.
        if (written > 0 && (header->startDate != 0 || header->lastDate != 0)) {
            if (!haveOverallRange || header->startDate < overallStart) {
                overallStart = header->startDate;
            }
            if (!haveOverallRange || header->lastDate > overallLast) {
                overallLast = header->lastDate;
            }
            haveOverallRange = true;
        }

        (void)deviceName;
    }

    free(seriesHeaderBuf);
    free(savedEntryBuf);
    seriesHeaderBuf = nullptr;
    savedEntryBuf = nullptr;

    // Pass 2b: stream packed pages into already-acquired slab slots.
    uint8_t *pageBuf = (uint8_t *)heap_caps_malloc(
        HISTORY_PAGE_BYTES,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT
    );
    if (pageBuf == nullptr) {
        pageBuf = (uint8_t *)malloc(HISTORY_PAGE_BYTES);
    }
    if (pageBuf == nullptr) {
        historyLogWarning("History stream restore: page buffer alloc failed");
        free(packedToSlot);
        heap_caps_free(keepScratch);
        return false;
    }
    for (uint16_t packed = 0; packed < fileHeader.packedPageCount; packed++) {
        if (!readExact(in, pageBuf, HISTORY_PAGE_BYTES)) {
            historyLogWarning(
                "History stream restore: short page read packed=%u",
                (unsigned)packed
            );
            free(pageBuf);
            free(packedToSlot);
            heap_caps_free(keepScratch);
            return false;
        }
        if (packedToSlot != nullptr && packedToSlot[packed] != 0xFFFFu) {
            uint8_t *dst = pagePtr(packedToSlot[packed]);
            if (dst != nullptr) {
                memcpy(dst, pageBuf, HISTORY_PAGE_BYTES);
            }
        }
    }
    free(pageBuf);
    free(packedToSlot);
    packedToSlot = nullptr;

    // Emit per-series value summaries now that page bytes are present.
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (!series[index].used || series[index].entryBytes == nullptr) {
            continue;
        }
        SeriesRuntime *slot = &series[index];
        PageRecord *records = entryPageRecords(slot);
        EntryHeader *header = entryHeader(slot);
        uint32_t seriesValues = 0;
        const uint16_t pageCountForEntry = entryPageCount(slot);
        for (uint16_t pageIndex = 0; pageIndex < pageCountForEntry; pageIndex++) {
            if (records[pageIndex].pageSlot == 0xFFFFFFFFu) {
                continue;
            }
            const PageHeader *pageHeader =
                (const PageHeader *)pagePtr((uint16_t)records[pageIndex].pageSlot);
            if (pageHeader != nullptr) {
                seriesValues += pageHeader->recordsCount;
            }
        }
        char ieeeFallback[20];
        const char *deviceName = historyDeviceLogName(
            deviceMapForLogs,
            slot->key.ieee,
            ieeeFallback,
            sizeof(ieeeFallback)
        );
        if (seriesValues == 0) {
            historyLogInfo(
                "History %s ch=%u cl=0x%04x attr=0x%04x pages=%u values=0",
                deviceName,
                (unsigned)slot->key.channel,
                (unsigned)slot->key.cluster,
                (unsigned)slot->key.attribute,
                (unsigned)pageCountForEntry
            );
        } else {
            char startText[24];
            char lastText[24];
            historyFormatEpoch2010(header->startDate, startText, sizeof(startText));
            historyFormatEpoch2010(header->lastDate, lastText, sizeof(lastText));
            historyLogInfo(
                "History %s ch=%u cl=0x%04x attr=0x%04x pages=%u values=%lu start=%s last=%s",
                deviceName,
                (unsigned)slot->key.channel,
                (unsigned)slot->key.cluster,
                (unsigned)slot->key.attribute,
                (unsigned)pageCountForEntry,
                (unsigned long)seriesValues,
                startText,
                lastText
            );
        }
    }

    refreshValuesStored();
    recomputeRestoredNewestFloor();

    if (fileHeader.seriesCount > 0 && seriesCount == 0) {
        historyLogWarning(
            "History stream restore: incomplete fileSeries=%u restored=0 skipped=%u (not coherent)",
            (unsigned)fileHeader.seriesCount,
            (unsigned)skippedSeries
        );
        heap_caps_free(keepScratch);
        return false;
    }

    char overallStartText[24];
    char overallLastText[24];
    historyFormatEpoch2010(haveOverallRange ? overallStart : 0, overallStartText, sizeof(overallStartText));
    historyFormatEpoch2010(haveOverallRange ? overallLast : 0, overallLastText, sizeof(overallLastText));
    if (seriesCount == 0) {
        historyLogInfo("History restore summary: empty (no series in snapshot or after load)");
    } else {
        historyLogInfo(
            "History restore summary: series=%u/%u skipped=%u pages=%u values=%lu start=%s last=%s",
            (unsigned)seriesCount,
            (unsigned)fileHeader.seriesCount,
            (unsigned)skippedSeries,
            (unsigned)restoredPages,
            (unsigned long)valuesStored,
            overallStartText,
            overallLastText
        );
    }
    heap_caps_free(keepScratch);
    return true;
#endif
}

bool HistoryStore::restoreSnapshotStreaming() {
#if defined(HISTORY_STORE_UNIT_TEST)
    return false;
#else
    if (!available()) {
        historyLogWarning("History stream restore: store unavailable");
        return false;
    }
#if defined(BOARD_HOST_P4)
    if (persistOnSd()) {
        if (sdBackend == nullptr || !sdBackend->remount()) {
            historyLogWarning("History stream restore: SD remount failed");
            return false;
        }
        File in = SD_MMC.open(kSnapshotPath, "r");
        if (!in) {
            sdBackend->clearHistorySnapshotSize();
            sdBackend->refreshSizeCache();
            sdBackend->unmount();
            return false;
        }
        const size_t fileLen = in.size();
        const bool ok = applySnapshotFromFile(in, fileLen);
        in.close();
        if (ok) {
            sdBackend->setHistorySnapshotBytes(fileLen);
        }
        sdBackend->refreshSizeCache();
        sdBackend->unmount();
        return ok;
    }
#endif
    File in = LittleFS.open(kSnapshotPath, "r");
    if (!in) {
        return false;
    }
    const size_t fileLen = in.size();
    const bool ok = applySnapshotFromFile(in, fileLen);
    in.close();
    if (ok) {
        cachedFlashSnapshotKiB = (uint32_t)((fileLen + 512u) / 1024u);
    }
    return ok;
#endif
}

bool HistoryStore::restoreSnapshot() {
#if !defined(HISTORY_STORE_UNIT_TEST)
    HostForensicsScope forensics(
        HOST_FORENSICS_HISTORY_RESTORE_START,
        HOST_FORENSICS_HISTORY_RESTORE_END
    );
    // Prefer streaming: live slab already occupies PSRAM; a second full-file copy often OOMs.
    if (restoreSnapshotStreaming()) {
        if (persistOnSd() || persistOnFlash()) {
            historyLogInfo(
                persistOnSd()
                    ? "History SD restore keep-file (no delete-after-restore)"
                    : "History flash restore keep-file (no delete-after-restore)"
            );
        } else {
            discardSnapshotFile();
            historyLogInfo("History restore: delete-after-restore (persist off)");
        }
        return true;
    }
#endif
    uint8_t *bytes = nullptr;
    size_t len = 0;
    if (!readSnapshotFile(&bytes, &len) || bytes == nullptr) {
        // Missing file is normal on cold boot; other failures already logged in readSnapshotFile.
        historyLogInfo("History restore: no usable snapshot (empty until new samples or next keep-file)");
        return false;
    }
    const bool ok = applySnapshot(bytes, len);
    free(bytes);
    if (ok) {
        // LittleFS delete-after-restore stays on unless SD persist or S3 flash persist is on.
        if (persistOnSd() || persistOnFlash()) {
            historyLogInfo(
                persistOnSd()
                    ? "History SD restore keep-file (no delete-after-restore)"
                    : "History flash restore keep-file (no delete-after-restore)"
            );
        } else {
            // Intentional product rule: persist-OFF one-shot LittleFS flush deletes after coherent restore.
            discardSnapshotFile();
            historyLogInfo("History restore: delete-after-restore (persist off)");
        }
    } else {
        historyLogWarning(
            "History restore: apply failed; durable snapshot not deleted as successful restore"
        );
    }
    return ok;
}


bool HistoryStore::exportSnapshotToHeap(uint8_t **outBytes, size_t *outLen) const {
    return buildSnapshot(outBytes, outLen);
}

bool HistoryStore::beginExportSnapshotFile(File &outReadFile) {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)outReadFile;
    return false;
#else
    if (!available() || series == nullptr) {
        historyLogWarning("History export file: store unavailable");
        return false;
    }
    bool anySeries = false;
    for (uint16_t index = 0; index < seriesCapacity; index++) {
        if (series[index].used && series[index].entryBytes != nullptr) {
            anySeries = true;
            break;
        }
    }
    if (!anySeries) {
        return false;
    }
    // Same quiesce as persistSnapshot: coherent encode while the live slab is read.
    struct PersistQuiesceGuard {
        bool &flag;
        explicit PersistQuiesceGuard(bool &persistFlag) : flag(persistFlag) {
            flag = true;
        }
        ~PersistQuiesceGuard() {
            flag = false;
        }
    };
    PersistQuiesceGuard quiesce(persistQuiesced);
    // Encode from the live slab via streaming persist (no second full PSRAM snapshot buffer),
    // then open the durable file for ZIP member streaming.
    if (!writeSnapshotStreaming()) {
        historyLogWarning(
            "History export file: streaming persist failed (slab already in PSRAM; no buffered full copy)"
        );
        return false;
    }
#if defined(BOARD_HOST_P4)
    if (persistOnSd()) {
        if (sdBackend == nullptr || !sdBackend->remount()) {
            historyLogWarning("History export file: SD remount failed");
            return false;
        }
        outReadFile = SD_MMC.open(kSnapshotPath, "r");
        if (!outReadFile) {
            historyLogWarning("History export file: SD open snapshot failed");
            sdBackend->unmount();
            return false;
        }
        return true;
    }
#endif
    outReadFile = LittleFS.open(kSnapshotPath, "r");
    if (!outReadFile) {
        historyLogWarning("History export file: LittleFS open snapshot failed");
        return false;
    }
    return true;
#endif
}

void HistoryStore::endExportSnapshotFile(File &outReadFile) {
#if defined(HISTORY_STORE_UNIT_TEST)
    (void)outReadFile;
#else
    if (outReadFile) {
        outReadFile.close();
    }
#if defined(BOARD_HOST_P4)
    if (persistOnSd() && sdBackend != nullptr) {
        sdBackend->unmount();
    }
#endif
#endif
}

bool HistoryStore::importSnapshotFromHeap(const uint8_t *bytes, size_t len) {
    return applySnapshot(bytes, len);
}

bool HistoryStore::wipeAllSamples(uint16_t maxSizeKiB, uint16_t entrySizeBytes) {
    discardSnapshotFile();
    return begin(maxSizeKiB, entrySizeBytes);
}
