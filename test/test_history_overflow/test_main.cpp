#include <unity.h>

#include "HistoryStore.h"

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
    return UNITY_END();
}
