/**
 * @file test_display_ui.cpp
 * @brief Native unit tests for the touch display helpers (display_ui.h).
 *
 * This file has no main().  It exposes run_display_ui_tests(), which is
 * called from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "display_ui.h"

using display_ui::Point;
using display_ui::Rect;
using display_ui::TouchCalibration;

void test_ui_rect_contains_edges(void) {
    const Rect box{10, 20, 30, 40};
    TEST_ASSERT_TRUE(box.contains({10, 20}));
    TEST_ASSERT_TRUE(box.contains({39, 59}));
    TEST_ASSERT_FALSE(box.contains({40, 20}));
    TEST_ASSERT_FALSE(box.contains({10, 60}));
    TEST_ASSERT_FALSE(box.contains({9, 20}));
}

void test_ui_calibration_maps_targets_back(void) {
    // swapped and mirrored panel: raw X runs along screen Y, raw Y against screen X
    const Point screen[3] = {{30, 30}, {290, 120}, {160, 210}};
    const Point raw[3]    = {{600, 3600}, {2000, 500}, {3400, 2050}};
    TouchCalibration calibration{};
    TEST_ASSERT_TRUE(display_ui::solveTouchCalibration(raw, screen, calibration));
    for (size_t index = 0; index < 3; ++index) {
        const Point mapped = calibration.toScreen(raw[index].xPx, raw[index].yPx);
        TEST_ASSERT_INT16_WITHIN(1, screen[index].xPx, mapped.xPx);
        TEST_ASSERT_INT16_WITHIN(1, screen[index].yPx, mapped.yPx);
    }
}

void test_ui_calibration_interpolates(void) {
    // plain scaled panel: 10 raw counts per pixel plus an offset of 200
    const Point screen[3] = {{30, 30}, {290, 120}, {160, 210}};
    const Point raw[3]    = {{500, 500}, {3100, 1400}, {1800, 2300}};
    TouchCalibration calibration{};
    TEST_ASSERT_TRUE(display_ui::solveTouchCalibration(raw, screen, calibration));
    const Point mapped = calibration.toScreen(1200, 1700);
    TEST_ASSERT_INT16_WITHIN(1, 100, mapped.xPx);
    TEST_ASSERT_INT16_WITHIN(1, 150, mapped.yPx);
}

void test_ui_calibration_rejects_collinear_taps(void) {
    const Point screen[3] = {{30, 30}, {290, 120}, {160, 210}};
    const Point raw[3]    = {{500, 500}, {1000, 1000}, {2000, 2000}};
    TouchCalibration calibration{};
    TEST_ASSERT_FALSE(display_ui::solveTouchCalibration(raw, screen, calibration));
}

void test_ui_slider_percent_clamps_and_rounds(void) {
    TEST_ASSERT_EQUAL_UINT8(0, display_ui::sliderPercent(5, 20, 200));
    TEST_ASSERT_EQUAL_UINT8(0, display_ui::sliderPercent(20, 20, 200));
    TEST_ASSERT_EQUAL_UINT8(50, display_ui::sliderPercent(120, 20, 200));
    TEST_ASSERT_EQUAL_UINT8(100, display_ui::sliderPercent(220, 20, 200));
    TEST_ASSERT_EQUAL_UINT8(100, display_ui::sliderPercent(319, 20, 200));
    TEST_ASSERT_EQUAL_UINT8(1, display_ui::sliderPercent(21, 20, 200));  // 0.5 % rounds up
}

void test_ui_ring_drops_oldest_when_full(void) {
    display_ui::SampleRing<3> history;
    history.push(1.0f);
    history.push(2.0f);
    TEST_ASSERT_EQUAL_UINT32(2, history.size());
    history.push(3.0f);
    history.push(4.0f);
    TEST_ASSERT_EQUAL_UINT32(3, history.size());
    TEST_ASSERT_EQUAL_FLOAT(2.0f, history.at(0));
    TEST_ASSERT_EQUAL_FLOAT(4.0f, history.at(2));
}

void test_ui_ring_range_skips_missing_readings(void) {
    display_ui::SampleRing<4> history;
    float lowest = 0.0f;
    float highest = 0.0f;
    TEST_ASSERT_FALSE(history.range(lowest, highest));
    history.push(NAN);
    TEST_ASSERT_FALSE(history.range(lowest, highest));
    history.push(-5.0f);
    history.push(NAN);
    history.push(7.5f);
    TEST_ASSERT_TRUE(history.range(lowest, highest));
    TEST_ASSERT_EQUAL_FLOAT(-5.0f, lowest);
    TEST_ASSERT_EQUAL_FLOAT(7.5f, highest);
}

void test_ui_widen_range_keeps_centre(void) {
    float lowest = 10.0f;
    float highest = 10.5f;
    display_ui::widenRange(lowest, highest, 2.0f);
    TEST_ASSERT_EQUAL_FLOAT(9.25f, lowest);
    TEST_ASSERT_EQUAL_FLOAT(11.25f, highest);

    lowest = 0.0f;
    highest = 50.0f;
    display_ui::widenRange(lowest, highest, 2.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, lowest);
    TEST_ASSERT_EQUAL_FLOAT(50.0f, highest);
}

void test_ui_chart_row_clamps(void) {
    TEST_ASSERT_EQUAL_INT16(0, display_ui::chartRowAbove(-10.0f, 0.0f, 100.0f, 70));
    TEST_ASSERT_EQUAL_INT16(0, display_ui::chartRowAbove(0.0f, 0.0f, 100.0f, 70));
    TEST_ASSERT_EQUAL_INT16(69, display_ui::chartRowAbove(100.0f, 0.0f, 100.0f, 70));
    TEST_ASSERT_EQUAL_INT16(69, display_ui::chartRowAbove(500.0f, 0.0f, 100.0f, 70));
    TEST_ASSERT_EQUAL_INT16(35, display_ui::chartRowAbove(50.0f, 0.0f, 100.0f, 70));
}

void test_ui_tap_counter_completes_on_last_tap(void) {
    display_ui::TapCounter taps;
    for (uint32_t tapIndex = 0; tapIndex < 9; ++tapIndex) {
        TEST_ASSERT_FALSE(taps.tap(1000 + tapIndex * 300, 10, 5000));
    }
    TEST_ASSERT_TRUE(taps.tap(1000 + 9 * 300, 10, 5000));
    // starts over afterwards
    TEST_ASSERT_FALSE(taps.tap(4000, 10, 5000));
}

void test_ui_tap_counter_restarts_after_window(void) {
    display_ui::TapCounter taps;
    for (uint32_t tapIndex = 0; tapIndex < 9; ++tapIndex) {
        TEST_ASSERT_FALSE(taps.tap(tapIndex * 300, 10, 5000));
    }
    // too late: this tap becomes the first of a new run
    TEST_ASSERT_FALSE(taps.tap(5001, 10, 5000));
    TEST_ASSERT_EQUAL_UINT8(1, taps.count);
}

void test_ui_tap_counter_reset_forgets_taps(void) {
    display_ui::TapCounter taps;
    for (uint32_t tapIndex = 0; tapIndex < 9; ++tapIndex) { taps.tap(tapIndex * 100, 10, 5000); }
    taps.reset();
    TEST_ASSERT_FALSE(taps.tap(1000, 10, 5000));
}

void test_ui_wrapped_row_count(void) {
    TEST_ASSERT_EQUAL_UINT8(1, display_ui::wrappedRowCount(0, 52));
    TEST_ASSERT_EQUAL_UINT8(1, display_ui::wrappedRowCount(52, 52));
    TEST_ASSERT_EQUAL_UINT8(2, display_ui::wrappedRowCount(53, 52));
    TEST_ASSERT_EQUAL_UINT8(3, display_ui::wrappedRowCount(127, 52));
    TEST_ASSERT_EQUAL_UINT8(0, display_ui::wrappedRowCount(10, 0));
}

void run_display_ui_tests(void) {
    RUN_TEST(test_ui_rect_contains_edges);
    RUN_TEST(test_ui_calibration_maps_targets_back);
    RUN_TEST(test_ui_calibration_interpolates);
    RUN_TEST(test_ui_calibration_rejects_collinear_taps);
    RUN_TEST(test_ui_slider_percent_clamps_and_rounds);
    RUN_TEST(test_ui_ring_drops_oldest_when_full);
    RUN_TEST(test_ui_ring_range_skips_missing_readings);
    RUN_TEST(test_ui_widen_range_keeps_centre);
    RUN_TEST(test_ui_chart_row_clamps);
    RUN_TEST(test_ui_tap_counter_completes_on_last_tap);
    RUN_TEST(test_ui_tap_counter_restarts_after_window);
    RUN_TEST(test_ui_tap_counter_reset_forgets_taps);
    RUN_TEST(test_ui_wrapped_row_count);
}
