/**
 * @file test_run_history_ring.cpp
 * @brief Native unit tests for the run recorder's sample ring.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "run_history_ring.h"

#include <cstring>

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static constexpr uint32_t TEST_CAPACITY = 4;
static run_history::Sample sStorage[TEST_CAPACITY];

/** Values whose first channel encodes @p marker so samples can be told apart. */
static void fillValues(float* values, float marker) {
    for (size_t index = 0; index < run_history::CHANNEL_COUNT; ++index) {
        values[index] = marker + static_cast<float>(index) * 0.5f;
    }
}

/** Push @p count samples with uptime seq*1000 and first value seq. */
static void pushSamples(run_history::Ring& ring, uint32_t count) {
    float values[run_history::CHANNEL_COUNT];
    for (uint32_t index = 0; index < count; ++index) {
        const uint32_t seq = ring.endSeq();
        fillValues(values, static_cast<float>(seq));
        ring.push(seq * 1000u, static_cast<int8_t>(seq % 3), values);
    }
}

// ---------------------------------------------------------------------------
// Tests
// ---------------------------------------------------------------------------

void test_rhr_unattached_has_nothing(void) {
    run_history::Ring ring;
    run_history::Sample sample{};
    TEST_ASSERT_FALSE(ring.isAttached());
    TEST_ASSERT_FALSE(ring.copyAt(0, sample));
}

void test_rhr_starts_empty(void) {
    run_history::Ring ring;
    ring.attach(sStorage, TEST_CAPACITY);
    run_history::Sample sample{};
    TEST_ASSERT_TRUE(ring.isAttached());
    TEST_ASSERT_EQUAL_UINT32(0, ring.oldestSeq());
    TEST_ASSERT_EQUAL_UINT32(0, ring.endSeq());
    TEST_ASSERT_FALSE(ring.copyAt(0, sample));
}

void test_rhr_push_returns_sequential_seq(void) {
    run_history::Ring ring;
    ring.attach(sStorage, TEST_CAPACITY);
    float values[run_history::CHANNEL_COUNT];
    fillValues(values, 0.0f);
    TEST_ASSERT_EQUAL_UINT32(0, ring.push(10, 1, values));
    TEST_ASSERT_EQUAL_UINT32(1, ring.push(20, 1, values));
    TEST_ASSERT_EQUAL_UINT32(2, ring.endSeq());
}

void test_rhr_copy_returns_stored_fields(void) {
    run_history::Ring ring;
    ring.attach(sStorage, TEST_CAPACITY);
    pushSamples(ring, 3);
    run_history::Sample sample{};
    TEST_ASSERT_TRUE(ring.copyAt(2, sample));
    TEST_ASSERT_EQUAL_UINT32(2, sample.seq);
    TEST_ASSERT_EQUAL_UINT32(2000, sample.uptimeMs);
    TEST_ASSERT_EQUAL_INT8(2, sample.stateId);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, sample.values[0]);
    TEST_ASSERT_EQUAL_FLOAT(2.0f + static_cast<float>(run_history::CHANNEL_COUNT - 1) * 0.5f,
                            sample.values[run_history::CHANNEL_COUNT - 1]);
}

void test_rhr_copy_past_end_fails(void) {
    run_history::Ring ring;
    ring.attach(sStorage, TEST_CAPACITY);
    pushSamples(ring, 2);
    run_history::Sample sample{};
    TEST_ASSERT_FALSE(ring.copyAt(2, sample));
    TEST_ASSERT_FALSE(ring.copyAt(100, sample));
}

void test_rhr_wrap_drops_oldest(void) {
    run_history::Ring ring;
    ring.attach(sStorage, TEST_CAPACITY);
    pushSamples(ring, TEST_CAPACITY + 2);
    run_history::Sample sample{};
    TEST_ASSERT_EQUAL_UINT32(2, ring.oldestSeq());
    TEST_ASSERT_EQUAL_UINT32(TEST_CAPACITY + 2, ring.endSeq());
    TEST_ASSERT_FALSE(ring.copyAt(1, sample));   // overwritten
    TEST_ASSERT_TRUE(ring.copyAt(2, sample));
    TEST_ASSERT_EQUAL_UINT32(2, sample.seq);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, sample.values[0]);
    TEST_ASSERT_TRUE(ring.copyAt(TEST_CAPACITY + 1, sample));
    TEST_ASSERT_EQUAL_UINT32(TEST_CAPACITY + 1, sample.seq);
    TEST_ASSERT_EQUAL_UINT32((TEST_CAPACITY + 1) * 1000u, sample.uptimeMs);
}

void test_rhr_attach_clears(void) {
    run_history::Ring ring;
    ring.attach(sStorage, TEST_CAPACITY);
    pushSamples(ring, 3);
    ring.attach(sStorage, TEST_CAPACITY);
    run_history::Sample sample{};
    TEST_ASSERT_EQUAL_UINT32(0, ring.endSeq());
    TEST_ASSERT_FALSE(ring.copyAt(0, sample));
}

void test_rhr_restore_keeps_samples_across_a_new_ring(void) {
    run_history::Ring before;
    before.attach(sStorage, TEST_CAPACITY);
    pushSamples(before, TEST_CAPACITY + 2);   // seq 2..5 held

    run_history::Ring after;                  // same memory, as after a soft reboot
    TEST_ASSERT_EQUAL_UINT32(TEST_CAPACITY, after.restore(sStorage, TEST_CAPACITY));
    TEST_ASSERT_EQUAL_UINT32(2, after.oldestSeq());
    TEST_ASSERT_EQUAL_UINT32(TEST_CAPACITY + 2, after.endSeq());
    run_history::Sample sample{};
    TEST_ASSERT_TRUE(after.copyAt(5, sample));
    TEST_ASSERT_EQUAL_UINT32(5000, sample.uptimeMs);
    TEST_ASSERT_EQUAL_FLOAT(5.0f, sample.values[0]);

    // Recording carries on with the next sequence number.
    pushSamples(after, 1);
    TEST_ASSERT_TRUE(after.copyAt(6, sample));
    TEST_ASSERT_FALSE(after.copyAt(2, sample));
}

void test_rhr_restore_of_blank_or_random_memory_is_empty(void) {
    memset(sStorage, 0, sizeof(sStorage));
    run_history::Ring ring;
    TEST_ASSERT_EQUAL_UINT32(0, ring.restore(sStorage, TEST_CAPACITY));
    TEST_ASSERT_EQUAL_UINT32(0, ring.endSeq());

    memset(sStorage, 0xA5, sizeof(sStorage));
    TEST_ASSERT_EQUAL_UINT32(0, ring.restore(sStorage, TEST_CAPACITY));
    run_history::Sample sample{};
    TEST_ASSERT_FALSE(ring.copyAt(0, sample));
}

void test_rhr_restore_drops_a_damaged_sample_only(void) {
    run_history::Ring before;
    before.attach(sStorage, TEST_CAPACITY);
    pushSamples(before, 3);                   // seq 0..2
    sStorage[1].values[4] += 1.0f;            // damage seq 1

    run_history::Ring after;
    TEST_ASSERT_EQUAL_UINT32(2, after.restore(sStorage, TEST_CAPACITY));
    run_history::Sample sample{};
    TEST_ASSERT_TRUE(after.copyAt(0, sample));
    TEST_ASSERT_FALSE(after.copyAt(1, sample));
    TEST_ASSERT_TRUE(after.copyAt(2, sample));
}

void test_rhr_restore_ignores_a_sample_from_an_older_lap(void) {
    run_history::Ring before;
    before.attach(sStorage, TEST_CAPACITY);
    pushSamples(before, 2);                   // seq 0..1 in slots 0..1
    // An intact sample from another recording, in the slot its seq maps to.
    sStorage[3].seq   = 3 + 5 * TEST_CAPACITY;
    sStorage[3].check = run_history::sampleCheck(sStorage[3]);

    run_history::Ring after;
    after.restore(sStorage, TEST_CAPACITY);
    // It is the newest, so the window ends there and the two older ones fall outside it.
    run_history::Sample sample{};
    TEST_ASSERT_EQUAL_UINT32(3 + 5 * TEST_CAPACITY + 1, after.endSeq());
    TEST_ASSERT_FALSE(after.copyAt(0, sample));
    TEST_ASSERT_FALSE(after.copyAt(after.endSeq() - 2, sample));
    TEST_ASSERT_TRUE(after.copyAt(after.endSeq() - 1, sample));
}

void run_run_history_ring_tests() {
    RUN_TEST(test_rhr_unattached_has_nothing);
    RUN_TEST(test_rhr_starts_empty);
    RUN_TEST(test_rhr_push_returns_sequential_seq);
    RUN_TEST(test_rhr_copy_returns_stored_fields);
    RUN_TEST(test_rhr_copy_past_end_fails);
    RUN_TEST(test_rhr_wrap_drops_oldest);
    RUN_TEST(test_rhr_attach_clears);
    RUN_TEST(test_rhr_restore_keeps_samples_across_a_new_ring);
    RUN_TEST(test_rhr_restore_of_blank_or_random_memory_is_empty);
    RUN_TEST(test_rhr_restore_drops_a_damaged_sample_only);
    RUN_TEST(test_rhr_restore_ignores_a_sample_from_an_older_lap);
}
