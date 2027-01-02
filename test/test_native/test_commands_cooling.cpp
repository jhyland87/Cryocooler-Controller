/**
 * @file test_commands_cooling.cpp
 * @brief Native unit tests for the cooling fan, pump and enable/disable commands.
 *
 * This file has no main().  It exposes run_commands_cooling_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "Print.h"
#include "serial_commands.h"
#include "cooling.h"
#include "cooling_stub.h"
#include "commands_test_helpers.h"

// ---------------------------------------------------------------------------
// set cooling fan <N>
// ---------------------------------------------------------------------------

void test_sc_cooling_fan_sets_speed() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan 40%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(40u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_zero_turns_off_fan() {
    resetAll();
    cooling::setFanSpeed(75);  // pre-set non-zero
    Print output;
    serial_commands::processLine("set cooling fan 0%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_100_percent() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan 100%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(100u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_no_arg_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
}

void test_sc_cooling_fan_out_of_range_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan 101%", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    // Fan speed must not have changed.
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_non_numeric_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan abc", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_does_not_match_cooling_on() {
    // Sending "set cooling fan 50%" must not accidentally trigger "cooling on".
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan 50%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    // cooling::enable() sets the pump on; it should NOT have been called.
    TEST_ASSERT_FALSE(cooling::isCoolingPumpOn());
    TEST_ASSERT_EQUAL_UINT8(50u, cooling::getFanSpeed());
}

// ---------------------------------------------------------------------------
// set cooling pump <N>
// ---------------------------------------------------------------------------

void test_sc_cooling_pump_sets_speed() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling pump 40%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(40u, cooling::getPumpSpeed());
}

void test_sc_cooling_pump_raw_duty() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling pump 128", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Pump duty set to 128/255"));
    TEST_ASSERT_EQUAL_UINT8(128u, cooling_stub::pumpDuty());
}

void test_sc_cooling_pump_zero_turns_off_pump() {
    resetAll();
    cooling::setPumpSpeed(75);
    Print output;
    serial_commands::processLine("set cooling pump 0%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getPumpSpeed());
}

void test_sc_cooling_pump_100_percent() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling pump 100%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(100u, cooling::getPumpSpeed());
}

void test_sc_cooling_pump_auto_resumes_lut() {
    resetAll();
    cooling::setPumpSpeed(75);
    Print output;
    serial_commands::processLine("set cooling pump auto", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Pump back on LUT control"));
    TEST_ASSERT_TRUE(cooling::isPumpAuto());
}

void test_sc_cooling_pump_no_arg_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling pump", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
}

void test_sc_cooling_pump_out_of_range_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling pump 101%", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getPumpSpeed());
}

void test_sc_cooling_pump_duty_out_of_range_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling pump 256", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    TEST_ASSERT_EQUAL_UINT8(0u, cooling_stub::pumpDuty());
}

void test_sc_cooling_pump_non_numeric_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling pump abc", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getPumpSpeed());
}

// ---------------------------------------------------------------------------
// enable / disable cooling
// ---------------------------------------------------------------------------

void test_sc_enable_cooling_enables() {
    resetAll();
    Print output;
    serial_commands::processLine("enable cooling", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Cooling enabled"));
    TEST_ASSERT_TRUE(cooling::isEnabled());
}

void test_sc_disable_cooling_disables() {
    resetAll();
    cooling::enable();
    cooling::setFanSpeed(75);
    Print output;
    serial_commands::processLine("disable cooling", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Cooling disabled"));
    TEST_ASSERT_FALSE(cooling::isEnabled());
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getFanSpeed());
}

void run_commands_cooling_tests() {
    // set cooling fan <N>
    RUN_TEST(test_sc_cooling_fan_sets_speed);
    RUN_TEST(test_sc_cooling_fan_zero_turns_off_fan);
    RUN_TEST(test_sc_cooling_fan_100_percent);
    RUN_TEST(test_sc_cooling_fan_no_arg_returns_error);
    RUN_TEST(test_sc_cooling_fan_out_of_range_returns_error);
    RUN_TEST(test_sc_cooling_fan_non_numeric_returns_error);
    RUN_TEST(test_sc_cooling_fan_does_not_match_cooling_on);

    // set cooling pump
    RUN_TEST(test_sc_cooling_pump_sets_speed);
    RUN_TEST(test_sc_cooling_pump_raw_duty);
    RUN_TEST(test_sc_cooling_pump_zero_turns_off_pump);
    RUN_TEST(test_sc_cooling_pump_100_percent);
    RUN_TEST(test_sc_cooling_pump_auto_resumes_lut);
    RUN_TEST(test_sc_cooling_pump_no_arg_returns_error);
    RUN_TEST(test_sc_cooling_pump_out_of_range_returns_error);
    RUN_TEST(test_sc_cooling_pump_duty_out_of_range_returns_error);
    RUN_TEST(test_sc_cooling_pump_non_numeric_returns_error);

    // enable / disable cooling
    RUN_TEST(test_sc_enable_cooling_enables);
    RUN_TEST(test_sc_disable_cooling_disables);
}
