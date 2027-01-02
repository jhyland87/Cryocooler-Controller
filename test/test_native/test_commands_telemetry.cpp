/**
 * @file test_commands_telemetry.cpp
 * @brief Native unit tests for the telemetry commands and telemetry::frameDue().
 *
 * This file has no main().  It exposes run_commands_telemetry_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "Print.h"
#include "serial_commands.h"
#include "state_machine.h"
#include "telemetry.h"
#include "commands_test_helpers.h"

// ---------------------------------------------------------------------------
// enable / disable telemetry
// ---------------------------------------------------------------------------

void test_sc_telemetry_off_disables() {
    resetAll();
    TEST_ASSERT_TRUE(telemetry::isEnabled());
    Print output;
    serial_commands::processLine("disable telemetry", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(telemetry::isEnabled());
}

void test_sc_telemetry_on_enables() {
    resetAll();
    telemetry::disable();  // start disabled
    Print output;
    serial_commands::processLine("enable telemetry", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(telemetry::isEnabled());
}

void test_sc_telemetry_off_idempotent() {
    // Disabling twice should not error.
    resetAll();
    Print output;
    serial_commands::processLine("disable telemetry", output);
    output.reset();
    serial_commands::processLine("disable telemetry", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(telemetry::isEnabled());
}

// ---------------------------------------------------------------------------
// enable / disable telemetry serial
// ---------------------------------------------------------------------------

void test_sc_telemetry_serial_on_enables() {
    resetAll();
    telemetry::disableSerial();
    Print output;
    serial_commands::processLine("enable telemetry serial", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(telemetry::isSerialEnabled());
    // Must not be swallowed by the shorter "enable telemetry" command.
    TEST_ASSERT_TRUE(telemetry::isEnabled());
}

void test_sc_telemetry_serial_off_disables() {
    resetAll();
    telemetry::enableSerial();
    Print output;
    serial_commands::processLine("disable telemetry serial", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(telemetry::isSerialEnabled());
}

// ---------------------------------------------------------------------------
// enable / disable telemetry delta
// ---------------------------------------------------------------------------

void test_sc_telemetry_delta_on_enables() {
    resetAll();
    telemetry::disableDelta();
    Print output;
    serial_commands::processLine("enable telemetry delta", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(telemetry::isDeltaEnabled());
}

void test_sc_telemetry_delta_off_disables() {
    resetAll();
    telemetry::enableDelta();
    Print output;
    serial_commands::processLine("disable telemetry delta", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(telemetry::isDeltaEnabled());
    // Must not be swallowed by the shorter "disable telemetry" command.
    TEST_ASSERT_TRUE(telemetry::isEnabled());
}

// ---------------------------------------------------------------------------
// telemetry::frameDue
// ---------------------------------------------------------------------------

void test_frame_due_every_state_by_default(void) {
    state_machine::State lastSent = state_machine::State::Off;
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::Idle, lastSent, true));
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::Idle, lastSent, true));
}

void test_frame_due_idle_sends_once_when_idle_off(void) {
    state_machine::State lastSent = state_machine::State::Shutdown;
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::Idle, lastSent, false));
    TEST_ASSERT_FALSE(telemetry::frameDue(state_machine::State::Idle, lastSent, false));
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::CoarseCooldown, lastSent, false));
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::CoarseCooldown, lastSent, false));
}

void run_commands_telemetry_tests() {
    // telemetry::frameDue
    RUN_TEST(test_frame_due_every_state_by_default);
    RUN_TEST(test_frame_due_idle_sends_once_when_idle_off);

    // enable / disable telemetry
    RUN_TEST(test_sc_telemetry_off_disables);
    RUN_TEST(test_sc_telemetry_on_enables);
    RUN_TEST(test_sc_telemetry_off_idempotent);
    RUN_TEST(test_sc_telemetry_serial_on_enables);
    RUN_TEST(test_sc_telemetry_serial_off_disables);

    // telemetry delta
    RUN_TEST(test_sc_telemetry_delta_on_enables);
    RUN_TEST(test_sc_telemetry_delta_off_disables);
}
