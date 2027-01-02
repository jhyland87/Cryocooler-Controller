/**
 * @file test_commands_fault.cpp
 * @brief Native unit tests for `show fault history`, `set fault` and `clear fault`.
 *
 * This file has no main().  It exposes run_commands_fault_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "Print.h"
#include "serial_commands.h"
#include "state_machine.h"
#include "commands_test_helpers.h"

// ---------------------------------------------------------------------------
// show fault history / set fault / clear fault
// ---------------------------------------------------------------------------

void test_sc_fault_history_empty() {
    resetAll();
    Print output;
    serial_commands::processLine("show fault history", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Fault history: (empty)"));
}

void test_sc_fault_history_shows_active_fault() {
    resetAll();
    state_machine::triggerFault(state_machine::FaultReason::SensorFault);
    Print output;
    serial_commands::processLine("show fault history", output);
    TEST_ASSERT_TRUE(output.contains("Fault history (1/8 entries"));
    TEST_ASSERT_TRUE(output.contains("[ 0] SensorFault"));
    TEST_ASSERT_TRUE(output.contains("ACTIVE"));
}

void test_sc_fault_history_shows_manual_clear() {
    resetAll();
    state_machine::triggerFault(state_machine::FaultReason::SensorFault);
    state_machine::clearFault();
    Print output;
    serial_commands::processLine("show fault history", output);
    TEST_ASSERT_TRUE(output.contains("by: manual"));
    TEST_ASSERT_FALSE(output.contains("ACTIVE"));
}

void test_sc_set_fault_by_name_enters_fault() {
    resetAll();
    Print output;
    serial_commands::processLine("set fault RmsOvervoltage", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Fault pushed: RmsOvervoltage"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Fault),
                      static_cast<int8_t>(state_machine::getState()));
    TEST_ASSERT_EQUAL_UINT8(1u, state_machine::getFaultHistoryCount());
}

void test_sc_set_fault_by_number_enters_fault() {
    resetAll();
    Print output;
    serial_commands::processLine("set fault 2", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Fault pushed: TemperatureStall"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Fault),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_set_fault_no_arg_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set fault", output);
    TEST_ASSERT_TRUE(output.contains("[ERR] Usage: set fault <reason>"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_set_fault_unknown_reason_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set fault bogus", output);
    TEST_ASSERT_TRUE(output.contains("[ERR] Unknown fault reason: bogus"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
    TEST_ASSERT_EQUAL_UINT8(0u, state_machine::getFaultHistoryCount());
}

void test_sc_set_fault_rejects_bad_numbers() {
    const char* const lines[] = {"set fault 0", "set fault 256", "set fault 300", "set fault 9abc"};
    for (const char* line : lines) {
        resetAll();
        Print output;
        serial_commands::processLine(line, output);
        TEST_ASSERT_TRUE_MESSAGE(output.contains("[ERR] set fault: mask must be 1-255"), line);
        TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                          static_cast<int8_t>(state_machine::getState()));
        TEST_ASSERT_EQUAL_UINT8(0u, state_machine::getFaultHistoryCount());
    }
}

void test_sc_set_fault_accepts_a_combined_mask() {
    resetAll();
    Print output;
    serial_commands::processLine("set fault 255 ", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Fault pushed:"));
    TEST_ASSERT_EQUAL_UINT8(255u, static_cast<uint8_t>(state_machine::getFaultReason()));
}

void test_sc_set_fault_when_already_faulted_returns_error() {
    resetAll();
    state_machine::triggerFault(state_machine::FaultReason::SensorFault);
    Print output;
    serial_commands::processLine("set fault RmsOvervoltage", output);
    TEST_ASSERT_TRUE(output.contains("[ERR] Already in fault state"));
    TEST_ASSERT_EQUAL_UINT8(1u, state_machine::getFaultHistoryCount());
}

void test_sc_clear_fault_resumes_cooling() {
    resetAll();
    state_machine::triggerFault(state_machine::FaultReason::SensorFault);
    Print output;
    serial_commands::processLine("clear fault", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Fault cleared (SensorFault) - resumed as CoarseCooldown"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::CoarseCooldown),
                      static_cast<int8_t>(state_machine::getState()));
    TEST_ASSERT_TRUE(state_machine::isRunning());
}

void test_sc_clear_fault_honours_deferred_stop() {
    resetAll();
    state_machine::triggerFault(state_machine::FaultReason::SensorFault);
    state_machine::stop();
    Print output;
    serial_commands::processLine("clear fault", output);
    TEST_ASSERT_TRUE(output.contains("stopped (deferred stop active)"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Idle),
                      static_cast<int8_t>(state_machine::getState()));
    TEST_ASSERT_FALSE(state_machine::isRunning());
}

void test_sc_clear_fault_without_fault_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("clear fault", output);
    TEST_ASSERT_TRUE(output.contains("[ERR] Not in fault state"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
}

void run_commands_fault_tests() {
    // show fault history / set fault / clear fault
    RUN_TEST(test_sc_fault_history_empty);
    RUN_TEST(test_sc_fault_history_shows_active_fault);
    RUN_TEST(test_sc_fault_history_shows_manual_clear);
    RUN_TEST(test_sc_set_fault_by_name_enters_fault);
    RUN_TEST(test_sc_set_fault_by_number_enters_fault);
    RUN_TEST(test_sc_set_fault_no_arg_returns_error);
    RUN_TEST(test_sc_set_fault_unknown_reason_returns_error);
    RUN_TEST(test_sc_set_fault_rejects_bad_numbers);
    RUN_TEST(test_sc_set_fault_accepts_a_combined_mask);
    RUN_TEST(test_sc_set_fault_when_already_faulted_returns_error);
    RUN_TEST(test_sc_clear_fault_resumes_cooling);
    RUN_TEST(test_sc_clear_fault_honours_deferred_stop);
    RUN_TEST(test_sc_clear_fault_without_fault_returns_error);
}
