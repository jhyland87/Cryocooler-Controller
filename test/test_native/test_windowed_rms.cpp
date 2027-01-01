/**
 * @file test_windowed_rms.cpp
 * @brief Native unit tests for WindowedRms (per-axis vibration RMS).
 *
 * This file has no main().  It exposes run_windowed_rms_tests(), which is
 * called from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <math.h>
#include <unity.h>
#include "windowed_rms.h"

void test_wrms_no_value_before_first_window(void) {
    WindowedRms rms(4);
    TEST_ASSERT_TRUE(isnan(rms.value()));
    TEST_ASSERT_FALSE(rms.add(1.0f));
    TEST_ASSERT_TRUE(isnan(rms.value()));
}

void test_wrms_constant_input(void) {
    WindowedRms rms(4);
    for (int sampleIndex = 0; sampleIndex < 3; ++sampleIndex) {
        TEST_ASSERT_FALSE(rms.add(-2.0f));
    }
    TEST_ASSERT_TRUE(rms.add(-2.0f));
    TEST_ASSERT_EQUAL_FLOAT(2.0f, rms.value());
}

void test_wrms_sine_is_amplitude_over_root_two(void) {
    // Ten whole cycles of a sine of amplitude 3.
    const uint16_t windowSamples = 200;
    WindowedRms rms(windowSamples);
    for (uint16_t sampleIndex = 0; sampleIndex < windowSamples; ++sampleIndex) {
        rms.add(3.0f * sinf(2.0f * static_cast<float>(M_PI) * 10.0f
                            * static_cast<float>(sampleIndex) / static_cast<float>(windowSamples)));
    }
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 3.0f / sqrtf(2.0f), rms.value());
}

void test_wrms_windows_do_not_overlap(void) {
    WindowedRms rms(2);
    rms.add(4.0f);
    rms.add(4.0f);
    TEST_ASSERT_EQUAL_FLOAT(4.0f, rms.value());
    TEST_ASSERT_FALSE(rms.add(0.0f));
    TEST_ASSERT_EQUAL_FLOAT(4.0f, rms.value());   // held until the next window ends
    TEST_ASSERT_TRUE(rms.add(0.0f));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, rms.value());
}

void test_wrms_reset_clears_value_and_partial_window(void) {
    WindowedRms rms(2);
    rms.add(4.0f);
    rms.add(4.0f);
    rms.add(9.0f);
    rms.reset();
    TEST_ASSERT_TRUE(isnan(rms.value()));
    TEST_ASSERT_FALSE(rms.add(1.0f));
    TEST_ASSERT_TRUE(rms.add(1.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, rms.value());
}

void run_windowed_rms_tests() {
    RUN_TEST(test_wrms_no_value_before_first_window);
    RUN_TEST(test_wrms_constant_input);
    RUN_TEST(test_wrms_sine_is_amplitude_over_root_two);
    RUN_TEST(test_wrms_windows_do_not_overlap);
    RUN_TEST(test_wrms_reset_clears_value_and_partial_window);
}
