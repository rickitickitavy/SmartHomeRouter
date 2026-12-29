#include <unity.h>

#include "HistoryStore.h"

#include <math.h>
#include <string.h>

namespace {

constexpr time_t kBaseUnix = 1735689600; // 2025-01-01 UTC (sane)
constexpr uint16_t kEntrySize = 256; // (256-12)/12 = 20 pages max per series
constexpr uint16_t kMaxPagesPerEntry = (kEntrySize - HISTORY_ENTRY_HEADER_BYTES) / HISTORY_PAGE_RECORD_BYTES;
// float sample: 4 epoch + 4 value; page header 4 bytes → 511 samples / page
constexpr uint16_t kFloatSamplesPerPage = (HISTORY_PAGE_BYTES - 4) / 8;

HistorySeriesKey makeKey() {
    HistorySeriesKey key{};
    memset(key.ieee, 0xA5, sizeof(key.ieee));
    key.kind = HistorySeriesMainState;
    key.channel = 1;
    key.cluster = 0;
    key.attribute = 0;
    return key;
}

void fillPages(HistoryStore &store, const HistorySeriesKey &key, uint16_t pageTarget, float *valueOut) {
    float value = *valueOut;
    const uint32_t samplesNeeded = (uint32_t)pageTarget * (uint32_t)kFloatSamplesPerPage;
    for (uint32_t index = 0; index < samplesNeeded; index++) {
        value += 1.0f;
        HistoryStore::setTestUnixNow(kBaseUnix + (time_t)index);
        TEST_ASSERT_TRUE_MESSAGE(
            store.noteFloat(key, value, 0.0f, HistoryValueFloat),
            "noteFloat failed while filling pages"
        );
    }
    *valueOut = value;
}

void seedSamples(
    HistoryStore &store,
    const HistorySeriesKey &key,
    uint32_t count,
    time_t startUnix,
    float startValue
) {
    for (uint32_t index = 0; index < count; index++) {
        HistoryStore::setTestUnixNow(startUnix + (time_t)index);
        TEST_ASSERT_TRUE_MESSAGE(
            store.noteFloat(key, startValue + (float)index, 0.0f, HistoryValueFloat),
            "noteFloat failed while seeding samples"
        );
    }
}

} // namespace

void setUp() {
    HistoryStore::clearTestUnixNow();
}

void tearDown() {
    HistoryStore::clearTestUnixNow();
}

void test_max_pages_for_entry_size_256() {
    TEST_ASSERT_EQUAL_UINT16(20, HistoryStore::maxPagesForEntrySize(256));
    TEST_ASSERT_EQUAL_UINT16(kMaxPagesPerEntry, HistoryStore::maxPagesForEntrySize(kEntrySize));
}

void test_overflow_purges_oldest_and_wraps_tail_past_head() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(256, kEntrySize)); // 64 slab pages
    store.setRetention(20, 10);

    const HistorySeriesKey key = makeKey();
    float value = 0.0f;

    // Fill exactly max pages (oldest=0, newest=max-1, no wrap yet).
    fillPages(store, key, kMaxPagesPerEntry, &value);

    uint16_t oldest = 0;
    uint16_t newest = 0;
    uint16_t pageCount = 0;
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(kMaxPagesPerEntry, pageCount);
    TEST_ASSERT_EQUAL_UINT16(0, oldest);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)(kMaxPagesPerEntry - 1), newest);
    TEST_ASSERT_TRUE(oldest <= newest);

    // One more page forces purge of oldest and wrap of newest to 0.
    // Tail (oldest) then sits past Head (newest): oldest > newest.
    fillPages(store, key, 1, &value);
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(kMaxPagesPerEntry, pageCount);
    TEST_ASSERT_EQUAL_UINT16(0, newest);
    TEST_ASSERT_TRUE_MESSAGE(oldest > newest, "expected wrapped ring: oldestIndex > newestIndex");
    TEST_ASSERT_EQUAL_UINT16(1, oldest);

    // Keep overflowing: page count stays capped; ring stays wrapped.
    fillPages(store, key, 3, &value);
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(kMaxPagesPerEntry, pageCount);
    TEST_ASSERT_TRUE(oldest > newest);

    HistoryStoreStats stats = store.stats();
    TEST_ASSERT_EQUAL_UINT16(1, stats.entriesCount);
    TEST_ASSERT_EQUAL_UINT16(kMaxPagesPerEntry, stats.pagesUsed);

    store.end();
}

void test_global_outdated_purge_drops_old_pages() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(1, 1); // 1 day retention

    const HistorySeriesKey key = makeKey();
    float value = 0.0f;

    // Seed a few pages at day 0.
    HistoryStore::setTestUnixNow(kBaseUnix);
    fillPages(store, key, 3, &value);

    uint16_t oldest = 0;
    uint16_t newest = 0;
    uint16_t pageCountBefore = 0;
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCountBefore));
    TEST_ASSERT_EQUAL_UINT16(3, pageCountBefore);

    // Jump > 1 day past the oldest page lastDate and run global sweep.
    HistoryStore::setTestUnixNow(kBaseUnix + (2 * 86400));
    store.forceSweepForTest();

    uint16_t pageCountAfter = 0;
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCountAfter));
    TEST_ASSERT_TRUE_MESSAGE(
        pageCountAfter < pageCountBefore,
        "outdated global sweep should purge old pages"
    );
    TEST_ASSERT_EQUAL_UINT16(0, pageCountAfter);

    store.end();
}

void test_sixty_day_retention_keeps_45_day_page_and_purges_older() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(60, 10);

    const HistorySeriesKey key = makeKey();
    float value = 0.0f;

    HistoryStore::setTestUnixNow(kBaseUnix);
    fillPages(store, key, 2, &value);

    uint16_t oldest = 0;
    uint16_t newest = 0;
    uint16_t pageCount = 0;
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(2, pageCount);

    // 45 days old: inside the 60-day retention window, page must survive sweep.
    HistoryStore::setTestUnixNow(kBaseUnix + (45 * 86400));
    store.forceSweepForTest();
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(2, pageCount);

    // 61 days old: past the 60-day window, pages must be purged.
    HistoryStore::setTestUnixNow(kBaseUnix + (61 * 86400));
    store.forceSweepForTest();
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(0, pageCount);

    store.end();
}

void test_slab_overflow_reclaims_by_purging_oldest() {
    // Only a few slab pages total — smaller than entry capacity — so acquirePage
    // fails and append must purgeOldest until a free slab slot appears.
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(16, kEntrySize)); // 4 slab pages
    store.setRetention(20, 10);

    const HistorySeriesKey key = makeKey();
    float value = 0.0f;
    fillPages(store, key, 4, &value);

    uint16_t oldest = 0;
    uint16_t newest = 0;
    uint16_t pageCount = 0;
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(4, pageCount);

    const HistoryStoreStats before = store.stats();
    TEST_ASSERT_EQUAL_UINT16(4, before.pagesUsed);

    fillPages(store, key, 1, &value);
    TEST_ASSERT_TRUE(store.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(4, pageCount);
    TEST_ASSERT_TRUE(oldest > 0 || newest < 3);

    const HistoryStoreStats after = store.stats();
    TEST_ASSERT_EQUAL_UINT16(4, after.pagesUsed);
    // Full-page reclaim replaces one packed page with another; count stays equal.
    TEST_ASSERT_TRUE(after.valuesStored >= before.valuesStored);

    store.end();
}

void test_snapshot_round_trip_and_shrink_entry_size() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(256, 1024));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    float value = 0.0f;
    fillPages(store, key, 8, &value);

    uint8_t *bytes = nullptr;
    size_t len = 0;
    TEST_ASSERT_TRUE(store.exportSnapshotToHeap(&bytes, &len));
    TEST_ASSERT_NOT_NULL(bytes);
    TEST_ASSERT_TRUE(len > 0);
    store.end();

    HistoryStore smaller;
    TEST_ASSERT_TRUE(smaller.begin(256, 256)); // fewer page records per entry
    TEST_ASSERT_TRUE(smaller.importSnapshotFromHeap(bytes, len));
    free(bytes);

    uint16_t oldest = 0;
    uint16_t newest = 0;
    uint16_t pageCount = 0;
    TEST_ASSERT_TRUE(smaller.seriesRingState(key, &oldest, &newest, &pageCount));
    TEST_ASSERT_TRUE(pageCount > 0);
    TEST_ASSERT_TRUE(pageCount <= HistoryStore::maxPagesForEntrySize(256));
    smaller.end();
}

void test_query_returns_one_context_sample_each_side() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    seedSamples(store, key, 10, kBaseUnix, 1.0f);

    HistoryFloatSample samples[16];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix + 3);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 6);
    TEST_ASSERT_TRUE(store.queryFloat(key, from, to, 256, samples, &count, 1, 1));
    TEST_ASSERT_EQUAL_UINT16(6, count);
    for (uint16_t index = 0; index < count; index++) {
        TEST_ASSERT_EQUAL_UINT32(
            HistoryStore::unixToEpoch2010(kBaseUnix + 2 + index),
            samples[index].epoch2010
        );
        TEST_ASSERT_EQUAL_FLOAT((float)(3 + index), samples[index].value);
    }
    store.end();
}

void test_query_returns_exact_smooth_window_context() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    seedSamples(store, key, 20, kBaseUnix, 1.0f);

    HistoryFloatSample samples[32];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix + 8);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 10);
    TEST_ASSERT_TRUE(store.queryFloat(key, from, to, 256, samples, &count, 4, 4));
    TEST_ASSERT_EQUAL_UINT16(11, count);
    for (uint16_t index = 0; index < count; index++) {
        TEST_ASSERT_EQUAL_UINT32(
            HistoryStore::unixToEpoch2010(kBaseUnix + 4 + index),
            samples[index].epoch2010
        );
        TEST_ASSERT_EQUAL_FLOAT((float)(5 + index), samples[index].value);
    }
    store.end();
}

void test_query_context_respects_max_points_and_keeps_range() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    seedSamples(store, key, 30, kBaseUnix, 1.0f);

    HistoryFloatSample samples[32];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix + 10);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 20);
    TEST_ASSERT_TRUE(store.queryFloat(key, from, to, 8, samples, &count, 5, 5));
    TEST_ASSERT_EQUAL_UINT16(8, count);
    bool sawInRange = false;
    for (uint16_t index = 0; index < count; index++) {
        if (samples[index].epoch2010 >= from && samples[index].epoch2010 <= to) {
            sawInRange = true;
        }
        if (index > 0) {
            TEST_ASSERT_TRUE(samples[index].epoch2010 > samples[index - 1].epoch2010);
        }
    }
    TEST_ASSERT_TRUE(sawInRange);
    TEST_ASSERT_EQUAL_UINT32(HistoryStore::unixToEpoch2010(kBaseUnix + 5), samples[0].epoch2010);
    TEST_ASSERT_EQUAL_UINT32(HistoryStore::unixToEpoch2010(kBaseUnix + 22), samples[7].epoch2010);

    count = 0;
    TEST_ASSERT_TRUE(store.queryFloat(key, from, to, 2, samples, &count, 4, 4));
    TEST_ASSERT_EQUAL_UINT16(2, count);
    TEST_ASSERT_TRUE(samples[1].epoch2010 >= from && samples[1].epoch2010 <= to);
    TEST_ASSERT_TRUE(samples[0].epoch2010 < from);
    store.end();
}

void test_query_context_boundary_timestamps_stay_in_range() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    seedSamples(store, key, 10, kBaseUnix, 1.0f);

    HistoryFloatSample samples[16];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix + 4);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 6);
    TEST_ASSERT_TRUE(store.queryFloat(key, from, to, 256, samples, &count, 1, 1));
    TEST_ASSERT_EQUAL_UINT16(5, count);
    for (uint16_t index = 0; index < count; index++) {
        TEST_ASSERT_EQUAL_UINT32(
            HistoryStore::unixToEpoch2010(kBaseUnix + 3 + index),
            samples[index].epoch2010
        );
    }
    TEST_ASSERT_EQUAL_UINT32(from, samples[1].epoch2010);
    TEST_ASSERT_EQUAL_UINT32(to, samples[3].epoch2010);
    store.end();
}

void test_query_default_context_and_missing_side() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    seedSamples(store, key, 10, kBaseUnix, 1.0f);

    HistoryFloatSample samples[16];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix + 3);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 6);
    TEST_ASSERT_TRUE(store.queryFloat(key, from, to, 256, samples, &count));
    TEST_ASSERT_EQUAL_UINT16(4, count);
    TEST_ASSERT_EQUAL_UINT32(from, samples[0].epoch2010);
    TEST_ASSERT_EQUAL_UINT32(to, samples[3].epoch2010);

    count = 0;
    const uint32_t earliestFrom = HistoryStore::unixToEpoch2010(kBaseUnix);
    const uint32_t earliestTo = HistoryStore::unixToEpoch2010(kBaseUnix + 2);
    TEST_ASSERT_TRUE(store.queryFloat(key, earliestFrom, earliestTo, 256, samples, &count, 2, 2));
    TEST_ASSERT_EQUAL_UINT16(5, count);
    TEST_ASSERT_EQUAL_UINT32(earliestFrom, samples[0].epoch2010);
    TEST_ASSERT_EQUAL_UINT32(HistoryStore::unixToEpoch2010(kBaseUnix + 4), samples[4].epoch2010);
    store.end();
}

void test_binary_classifier_tokens() {
    TEST_ASSERT_EQUAL(HistoryBinaryOn, historyClassifyBinaryToken("on"));
    TEST_ASSERT_EQUAL(HistoryBinaryOn, historyClassifyBinaryToken("  OPEN "));
    TEST_ASSERT_EQUAL(HistoryBinaryOn, historyClassifyBinaryToken("true"));
    TEST_ASSERT_EQUAL(HistoryBinaryOn, historyClassifyBinaryToken("Leak"));
    TEST_ASSERT_EQUAL(HistoryBinaryOn, historyClassifyBinaryToken("1"));

    TEST_ASSERT_EQUAL(HistoryBinaryOff, historyClassifyBinaryToken("off"));
    TEST_ASSERT_EQUAL(HistoryBinaryOff, historyClassifyBinaryToken("CLOSED\t"));
    TEST_ASSERT_EQUAL(HistoryBinaryOff, historyClassifyBinaryToken("False"));
    TEST_ASSERT_EQUAL(HistoryBinaryOff, historyClassifyBinaryToken("dry"));
    TEST_ASSERT_EQUAL(HistoryBinaryOff, historyClassifyBinaryToken("0"));

    TEST_ASSERT_EQUAL(HistoryBinaryUnknown, historyClassifyBinaryToken(nullptr));
    TEST_ASSERT_EQUAL(HistoryBinaryUnknown, historyClassifyBinaryToken(""));
    TEST_ASSERT_EQUAL(HistoryBinaryUnknown, historyClassifyBinaryToken("   "));
    TEST_ASSERT_EQUAL(HistoryBinaryUnknown, historyClassifyBinaryToken("MOVING"));
    TEST_ASSERT_EQUAL(HistoryBinaryUnknown, historyClassifyBinaryToken("2"));
}

void test_binary_summary_bool_totals_beyond_point_cap() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();

    for (uint32_t index = 0; index <= 320; index++) {
        HistoryStore::setTestUnixNow(kBaseUnix + (time_t)index);
        TEST_ASSERT_TRUE(store.noteBool(key, (index % 2) == 0));
    }

    HistoryBoolSample samples[256];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 320);
    TEST_ASSERT_TRUE(store.queryBool(key, from, to, 256, samples, &count));
    TEST_ASSERT_TRUE(count <= 256);

    HistoryBinarySummary summary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(key, from, to, false, 0.0f, &summary));
    TEST_ASSERT_TRUE(summary.valid);
    TEST_ASSERT_EQUAL_UINT64(160, summary.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(160, summary.offSeconds);
    store.end();
}

void test_binary_summary_string_tokens() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey leakKey = makeKey();

    HistoryStore::setTestUnixNow(kBaseUnix);
    TEST_ASSERT_TRUE(store.noteString(leakKey, "LEAK"));
    HistoryStore::setTestUnixNow(kBaseUnix + 30);
    TEST_ASSERT_TRUE(store.noteString(leakKey, "DRY"));

    HistoryBinarySummary summary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        leakKey,
        HistoryStore::unixToEpoch2010(kBaseUnix),
        HistoryStore::unixToEpoch2010(kBaseUnix + 100),
        false,
        0.0f,
        &summary
    ));
    TEST_ASSERT_TRUE(summary.valid);
    TEST_ASSERT_EQUAL_UINT64(30, summary.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(70, summary.offSeconds);

    HistorySeriesKey contactKey = makeKey();
    contactKey.ieee[0] = 0xB2;
    HistoryStore::setTestUnixNow(kBaseUnix + 100);
    TEST_ASSERT_TRUE(store.noteString(contactKey, "OPEN"));
    HistoryStore::setTestUnixNow(kBaseUnix + 110);
    TEST_ASSERT_TRUE(store.noteString(contactKey, "CLOSED"));
    HistoryBinarySummary contactSummary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        contactKey,
        HistoryStore::unixToEpoch2010(kBaseUnix + 100),
        HistoryStore::unixToEpoch2010(kBaseUnix + 120),
        false,
        0.0f,
        &contactSummary
    ));
    TEST_ASSERT_TRUE(contactSummary.valid);
    TEST_ASSERT_EQUAL_UINT64(10, contactSummary.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(10, contactSummary.offSeconds);
    store.end();
}

void test_binary_summary_unknown_token_omits_summary() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    HistoryStore::setTestUnixNow(kBaseUnix);
    TEST_ASSERT_TRUE(store.noteString(key, "LEAK"));
    HistoryStore::setTestUnixNow(kBaseUnix + 10);
    TEST_ASSERT_TRUE(store.noteString(key, "IDLE"));
    HistoryStore::setTestUnixNow(kBaseUnix + 20);
    TEST_ASSERT_TRUE(store.noteString(key, "DRY"));
    HistoryStore::setTestUnixNow(kBaseUnix + 40);
    TEST_ASSERT_TRUE(store.noteString(key, "IDLE"));

    HistoryBinarySummary summary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        key,
        HistoryStore::unixToEpoch2010(kBaseUnix),
        HistoryStore::unixToEpoch2010(kBaseUnix + 30),
        false,
        0.0f,
        &summary
    ));
    TEST_ASSERT_FALSE(summary.valid);

    HistoryBinarySummary earlySummary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        key,
        HistoryStore::unixToEpoch2010(kBaseUnix),
        HistoryStore::unixToEpoch2010(kBaseUnix + 5),
        false,
        0.0f,
        &earlySummary
    ));
    TEST_ASSERT_TRUE(earlySummary.valid);
    TEST_ASSERT_EQUAL_UINT64(5, earlySummary.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(0, earlySummary.offSeconds);
    store.end();
}

void test_binary_summary_numeric_threshold_and_invalid_thresholds() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    const float values[] = {9.0f, 10.0f, 9.5f, 12.0f};
    for (uint32_t index = 0; index < 4; index++) {
        HistoryStore::setTestUnixNow(kBaseUnix + (time_t)(index * 10));
        TEST_ASSERT_TRUE(store.noteFloat(key, values[index], 0.0f, HistoryValueFloat));
    }

    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 40);
    HistoryBinarySummary summary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(key, from, to, true, 10.0f, &summary));
    TEST_ASSERT_TRUE(summary.valid);
    TEST_ASSERT_EQUAL_UINT64(20, summary.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(20, summary.offSeconds);

    HistoryBinarySummary absent{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(key, from, to, false, 10.0f, &absent));
    TEST_ASSERT_FALSE(absent.valid);
    HistoryBinarySummary nanSummary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(key, from, to, true, NAN, &nanSummary));
    TEST_ASSERT_FALSE(nanSummary.valid);
    HistoryBinarySummary infSummary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(key, from, to, true, INFINITY, &infSummary));
    TEST_ASSERT_FALSE(infSummary.valid);
    store.end();
}

void test_binary_summary_constant_pre_range_and_pre_history() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    HistoryStore::setTestUnixNow(kBaseUnix);
    TEST_ASSERT_TRUE(store.noteBool(key, true));

    HistoryBinarySummary constant{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        key,
        HistoryStore::unixToEpoch2010(kBaseUnix + 100),
        HistoryStore::unixToEpoch2010(kBaseUnix + 200),
        false,
        0.0f,
        &constant
    ));
    TEST_ASSERT_TRUE(constant.valid);
    TEST_ASSERT_EQUAL_UINT64(100, constant.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(0, constant.offSeconds);

    HistorySeriesKey preKey = makeKey();
    preKey.ieee[0] = 0xB3;
    HistoryStore::setTestUnixNow(kBaseUnix + 20);
    TEST_ASSERT_TRUE(store.noteBool(preKey, false));
    HistoryStore::setTestUnixNow(kBaseUnix + 50);
    TEST_ASSERT_TRUE(store.noteBool(preKey, true));
    HistoryBinarySummary preHistory{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        preKey,
        HistoryStore::unixToEpoch2010(kBaseUnix),
        HistoryStore::unixToEpoch2010(kBaseUnix + 100),
        false,
        0.0f,
        &preHistory
    ));
    TEST_ASSERT_TRUE(preHistory.valid);
    TEST_ASSERT_EQUAL_UINT64(50, preHistory.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(30, preHistory.offSeconds);
    store.end();
}

void test_binary_summary_boundaries_and_empty_history() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);
    const HistorySeriesKey key = makeKey();
    HistoryStore::setTestUnixNow(kBaseUnix);
    TEST_ASSERT_TRUE(store.noteBool(key, false));
    HistoryStore::setTestUnixNow(kBaseUnix + 10);
    TEST_ASSERT_TRUE(store.noteBool(key, true));

    HistoryBinarySummary boundary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        key,
        HistoryStore::unixToEpoch2010(kBaseUnix),
        HistoryStore::unixToEpoch2010(kBaseUnix + 10),
        false,
        0.0f,
        &boundary
    ));
    TEST_ASSERT_TRUE(boundary.valid);
    TEST_ASSERT_EQUAL_UINT64(0, boundary.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(10, boundary.offSeconds);

    HistoryBinarySummary afterBoundary{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        key,
        HistoryStore::unixToEpoch2010(kBaseUnix + 10),
        HistoryStore::unixToEpoch2010(kBaseUnix + 20),
        false,
        0.0f,
        &afterBoundary
    ));
    TEST_ASSERT_TRUE(afterBoundary.valid);
    TEST_ASSERT_EQUAL_UINT64(10, afterBoundary.onSeconds);
    TEST_ASSERT_EQUAL_UINT64(0, afterBoundary.offSeconds);

    HistorySeriesKey emptyKey = makeKey();
    emptyKey.ieee[0] = 0xB4;
    HistoryBinarySummary empty{};
    TEST_ASSERT_TRUE(store.queryBinarySummary(
        emptyKey,
        HistoryStore::unixToEpoch2010(kBaseUnix),
        HistoryStore::unixToEpoch2010(kBaseUnix + 10),
        false,
        0.0f,
        &empty
    ));
    TEST_ASSERT_FALSE(empty.valid);
    store.end();
}

void test_history_channel_mask_helpers() {
    TEST_ASSERT_EQUAL_UINT16(0x00FFu, historySupportedChannelMask(0));
    TEST_ASSERT_EQUAL_UINT16(0x0001u, historySupportedChannelMask(1));
    TEST_ASSERT_EQUAL_UINT16(0x0007u, historySupportedChannelMask(3));
    TEST_ASSERT_EQUAL_UINT16(0xFFFFu, historySupportedChannelMask(16));

    // Legacy mask 0 expands to all supported channels when enabled.
    TEST_ASSERT_TRUE(historyChannelEnabled(0, 3, 2, true));
    TEST_ASSERT_FALSE(historyChannelEnabled(0, 3, 2, false));
    TEST_ASSERT_FALSE(historyChannelEnabled(0, 3, 4, true));
    TEST_ASSERT_TRUE(historyChannelEnabled(0, 0, 8, true));
    TEST_ASSERT_FALSE(historyChannelEnabled(0, 0, 9, true));

    // Explicit mask selects only its bits within supported channels.
    TEST_ASSERT_TRUE(historyChannelEnabled(0x0005u, 3, 1, true));
    TEST_ASSERT_FALSE(historyChannelEnabled(0x0005u, 3, 2, true));
    TEST_ASSERT_TRUE(historyChannelEnabled(0x0005u, 3, 3, true));
    TEST_ASSERT_FALSE(historyChannelEnabled(0x0005u, 3, 4, true));

    // Out-of-range bits are ignored; single-channel ignores the mask.
    TEST_ASSERT_TRUE(historyChannelEnabled(0xFFFFu, 2, 2, true));
    TEST_ASSERT_FALSE(historyChannelEnabled((uint16_t)(1u << 8), 2, 1, true));
    TEST_ASSERT_TRUE(historyChannelEnabled(0x0002u, 1, 1, true));
    TEST_ASSERT_TRUE(historyChannelEnabled(0x0002u, 1, 2, true));
    TEST_ASSERT_FALSE(historyChannelEnabled(0x0002u, 1, 2, false));
}

void test_reportable_history_per_channel_keys() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);

    HistorySeriesKey channel1 = makeKey();
    channel1.kind = HistorySeriesReportable;
    channel1.channel = 1;
    channel1.cluster = 0x0402;
    channel1.attribute = 0x0000;
    HistorySeriesKey channel2 = channel1;
    channel2.channel = 2;

    HistoryStore::setTestUnixNow(kBaseUnix);
    TEST_ASSERT_TRUE(store.noteFloat(channel1, 10.0f, 0.0f, HistoryValueFloat));
    HistoryStore::setTestUnixNow(kBaseUnix + 1);
    TEST_ASSERT_TRUE(store.noteFloat(channel2, 20.0f, 0.0f, HistoryValueFloat));

    HistoryFloatSample samples[8];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 10);
    TEST_ASSERT_TRUE(store.queryFloat(channel1, from, to, 8, samples, &count));
    TEST_ASSERT_EQUAL_UINT16(1, count);
    TEST_ASSERT_EQUAL_FLOAT(10.0f, samples[0].value);

    count = 0;
    TEST_ASSERT_TRUE(store.queryFloat(channel2, from, to, 8, samples, &count));
    TEST_ASSERT_EQUAL_UINT16(1, count);
    TEST_ASSERT_EQUAL_FLOAT(20.0f, samples[0].value);

    TEST_ASSERT_EQUAL_UINT16(2, store.stats().entriesCount);
    store.end();
}

void test_legacy_reportable_channel_zero_fallback() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(128, kEntrySize));
    store.setRetention(20, 10);

    HistorySeriesKey legacy = makeKey();
    legacy.kind = HistorySeriesReportable;
    legacy.channel = 0;
    legacy.cluster = 0x0402;
    legacy.attribute = 0x0000;
    HistoryStore::setTestUnixNow(kBaseUnix);
    TEST_ASSERT_TRUE(store.noteFloat(legacy, 42.0f, 0.0f, HistoryValueFloat));

    HistorySeriesKey channel1 = legacy;
    channel1.channel = 1;
    HistoryValueType valueType = HistoryValueBool;
    TEST_ASSERT_TRUE(store.seriesValueType(channel1, &valueType));
    TEST_ASSERT_EQUAL(HistoryValueFloat, valueType);

    HistoryFloatSample samples[8];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 10);
    TEST_ASSERT_TRUE(store.queryFloat(channel1, from, to, 8, samples, &count));
    TEST_ASSERT_EQUAL_UINT16(1, count);
    TEST_ASSERT_EQUAL_FLOAT(42.0f, samples[0].value);

    HistorySeriesKey channel2 = legacy;
    channel2.channel = 2;
    count = 0;
    TEST_ASSERT_TRUE(store.queryFloat(channel2, from, to, 8, samples, &count));
    TEST_ASSERT_EQUAL_UINT16(0, count);
    store.end();
}

void test_snapshot_v1_round_trip_retains_all_channels() {
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(256, kEntrySize));
    store.setRetention(20, 10);

    HistorySeriesKey mainChannel2 = makeKey();
    mainChannel2.channel = 2;
    HistorySeriesKey legacyReportable = makeKey();
    legacyReportable.kind = HistorySeriesReportable;
    legacyReportable.channel = 0;
    legacyReportable.cluster = 0x0402;
    legacyReportable.attribute = 0x0000;
    HistorySeriesKey reportableChannel2 = legacyReportable;
    reportableChannel2.channel = 2;

    HistoryStore::setTestUnixNow(kBaseUnix);
    TEST_ASSERT_TRUE(store.noteFloat(mainChannel2, 5.0f, 0.0f, HistoryValueFloat));
    HistoryStore::setTestUnixNow(kBaseUnix + 1);
    TEST_ASSERT_TRUE(store.noteFloat(legacyReportable, 42.0f, 0.0f, HistoryValueFloat));
    HistoryStore::setTestUnixNow(kBaseUnix + 2);
    TEST_ASSERT_TRUE(store.noteFloat(reportableChannel2, 77.0f, 0.0f, HistoryValueFloat));

    uint8_t *bytes = nullptr;
    size_t len = 0;
    TEST_ASSERT_TRUE(store.exportSnapshotToHeap(&bytes, &len));
    TEST_ASSERT_NOT_NULL(bytes);
    TEST_ASSERT_TRUE(len >= 6);
    uint32_t magic = 0;
    uint16_t version = 0;
    memcpy(&magic, bytes, sizeof(magic));
    memcpy(&version, bytes + sizeof(magic), sizeof(version));
    TEST_ASSERT_EQUAL_UINT32(0x53485A48u, magic);
    TEST_ASSERT_EQUAL_UINT16(1, version);
    store.end();

    HistoryStore restored;
    TEST_ASSERT_TRUE(restored.begin(256, kEntrySize));
    TEST_ASSERT_TRUE(restored.importSnapshotFromHeap(bytes, len));
    free(bytes);

    HistoryFloatSample samples[8];
    uint16_t count = 0;
    const uint32_t from = HistoryStore::unixToEpoch2010(kBaseUnix);
    const uint32_t to = HistoryStore::unixToEpoch2010(kBaseUnix + 10);
    TEST_ASSERT_TRUE(restored.queryFloat(mainChannel2, from, to, 8, samples, &count));
    TEST_ASSERT_EQUAL_UINT16(1, count);
    TEST_ASSERT_EQUAL_FLOAT(5.0f, samples[0].value);

    HistorySeriesKey channel1Lookup = legacyReportable;
    channel1Lookup.channel = 1;
    count = 0;
    TEST_ASSERT_TRUE(restored.queryFloat(channel1Lookup, from, to, 8, samples, &count));
    TEST_ASSERT_EQUAL_UINT16(1, count);
    TEST_ASSERT_EQUAL_FLOAT(42.0f, samples[0].value);

    count = 0;
    TEST_ASSERT_TRUE(restored.queryFloat(reportableChannel2, from, to, 8, samples, &count));
    TEST_ASSERT_EQUAL_UINT16(1, count);
    TEST_ASSERT_EQUAL_FLOAT(77.0f, samples[0].value);
    restored.end();
}

void test_new_series_and_data_reclaim_oldest_pages_globally() {
    // 4 pages total: old series A fills the entire slab; a new series must
    // reclaim A's oldest page instead of failing to create an entry.
    HistoryStore store;
    TEST_ASSERT_TRUE(store.begin(16, kEntrySize));
    store.setRetention(20, 10);

    HistorySeriesKey oldKey = makeKey();
    oldKey.ieee[0] = 0xA1;
    float value = 0.0f;
    HistoryStore::setTestUnixNow(kBaseUnix);
    fillPages(store, oldKey, 4, &value);

    HistorySeriesKey newKey = makeKey();
    newKey.ieee[0] = 0xA2;
    HistoryStore::setTestUnixNow(kBaseUnix + 100000);
    TEST_ASSERT_TRUE(store.noteFloat(newKey, 12.0f, 0.0f, HistoryValueFloat));

    uint16_t oldest = 0;
    uint16_t newest = 0;
    uint16_t pageCount = 0;
    TEST_ASSERT_TRUE(store.seriesRingState(oldKey, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(3, pageCount);
    TEST_ASSERT_TRUE(store.seriesRingState(newKey, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(1, pageCount);
    const HistoryStoreStats stats = store.stats();
    TEST_ASSERT_EQUAL_UINT16(2, stats.entriesCount);
    TEST_ASSERT_EQUAL_UINT16(4, stats.pagesUsed);

    // A third series must still be able to acquire a page by evicting the
    // globally oldest remaining page (old series A), not by failing.
    HistorySeriesKey thirdKey = makeKey();
    thirdKey.ieee[0] = 0xA3;
    HistoryStore::setTestUnixNow(kBaseUnix + 100001);
    TEST_ASSERT_TRUE(store.noteFloat(thirdKey, 13.0f, 0.0f, HistoryValueFloat));
    TEST_ASSERT_TRUE(store.seriesRingState(oldKey, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(2, pageCount);
    TEST_ASSERT_EQUAL_UINT16(3, store.stats().entriesCount);

    // New data on the third series fills its page and then pushes more old
    // data out of the slab when a second page is required.
    const uint16_t floatSamplesPerPage = (HISTORY_PAGE_BYTES - 4) / 8;
    for (uint16_t index = 0; index < floatSamplesPerPage + 2; index++) {
        HistoryStore::setTestUnixNow(kBaseUnix + 100002 + index);
        TEST_ASSERT_TRUE(
            store.noteFloat(thirdKey, 20.0f + (float)index, 0.0f, HistoryValueFloat)
        );
    }
    TEST_ASSERT_TRUE(store.seriesRingState(thirdKey, &oldest, &newest, &pageCount));
    TEST_ASSERT_EQUAL_UINT16(2, pageCount);
    TEST_ASSERT_TRUE(store.seriesRingState(oldKey, &oldest, &newest, &pageCount));
    TEST_ASSERT_TRUE(pageCount < 2);
    TEST_ASSERT_EQUAL_UINT16(4, store.stats().pagesUsed);
    store.end();
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_max_pages_for_entry_size_256);
    RUN_TEST(test_overflow_purges_oldest_and_wraps_tail_past_head);
    RUN_TEST(test_global_outdated_purge_drops_old_pages);
    RUN_TEST(test_sixty_day_retention_keeps_45_day_page_and_purges_older);
    RUN_TEST(test_slab_overflow_reclaims_by_purging_oldest);
    RUN_TEST(test_snapshot_round_trip_and_shrink_entry_size);
    RUN_TEST(test_query_returns_one_context_sample_each_side);
    RUN_TEST(test_query_returns_exact_smooth_window_context);
    RUN_TEST(test_query_context_respects_max_points_and_keeps_range);
    RUN_TEST(test_query_context_boundary_timestamps_stay_in_range);
    RUN_TEST(test_query_default_context_and_missing_side);
    RUN_TEST(test_binary_classifier_tokens);
    RUN_TEST(test_binary_summary_bool_totals_beyond_point_cap);
    RUN_TEST(test_binary_summary_string_tokens);
    RUN_TEST(test_binary_summary_unknown_token_omits_summary);
    RUN_TEST(test_binary_summary_numeric_threshold_and_invalid_thresholds);
    RUN_TEST(test_binary_summary_constant_pre_range_and_pre_history);
    RUN_TEST(test_binary_summary_boundaries_and_empty_history);
    RUN_TEST(test_history_channel_mask_helpers);
    RUN_TEST(test_reportable_history_per_channel_keys);
    RUN_TEST(test_legacy_reportable_channel_zero_fallback);
    RUN_TEST(test_snapshot_v1_round_trip_retains_all_channels);
    RUN_TEST(test_new_series_and_data_reclaim_oldest_pages_globally);
    return UNITY_END();
}
