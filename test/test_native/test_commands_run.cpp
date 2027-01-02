/**
 * @file test_commands_run.cpp
 * @brief Native unit tests for the `start`, `stop`, `off` and `reboot` commands.
 *
 * This file has no main().  It exposes run_commands_run_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "Print.h"
#include "serial_commands.h"
#include "state_machine.h"
#include "config.h"
#include "tick.h"
#include "commands_test_helpers.h"

// ---------------------------------------------------------------------------
// start
// ---------------------------------------------------------------------------

void test_sc_start_from_off_succeeds() {
    resetAll();
    Print output;
    serial_commands::processLine("start", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::CoarseCooldown),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_start_from_idle_succeeds() {
    resetAll();
    tick::setNowMs(100); state_machine::start();    // → CoarseCooldown
    tick::setNowMs(200); state_machine::stop();     // → Shutdown (not Idle directly)
    // Advance through the Shutdown duration so the state machine reaches Idle.
    const uint32_t tIdle = 200 + SHUTDOWN_DURATION_MS;
    stub_setMillis(tIdle);
    tick::setNowMs(tIdle);
    state_machine::update(295.0f, 0.0f, 0.0f, false);
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Idle),
                      static_cast<int8_t>(state_machine::getState()));
    Print output;
    stub_setMillis(tIdle + 100);
    serial_commands::processLine("start", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::CoarseCooldown),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_start_when_already_running_returns_error() {
    resetAll();
    tick::setNowMs(100); state_machine::start();  // already running
    Print output;
    serial_commands::processLine("start", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    // State must not change.
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::CoarseCooldown),
                      static_cast<int8_t>(state_machine::getState()));
}

// ---------------------------------------------------------------------------
// stop
// ---------------------------------------------------------------------------

void test_sc_stop_when_running_succeeds() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    stub_setMillis(200);
    tick::setNowMs(200);
    Print output;
    serial_commands::processLine("stop", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(state_machine::isRunning());
    // stop() enters Shutdown first; Idle is only reached after SHUTDOWN_DURATION_MS.
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Shutdown),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_stop_when_not_running_returns_error() {
    resetAll();  // Off, not running
    Print output;
    serial_commands::processLine("stop", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
}

// ---------------------------------------------------------------------------
// reboot
// ---------------------------------------------------------------------------

void test_sc_reboot_reports_request() {
    resetAll();
    Print output;
    serial_commands::processLine("reboot", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Rebooting requested"));
    TEST_ASSERT_TRUE(output.contains("[OK] System rebooted"));
}

// ---------------------------------------------------------------------------
// off
// ---------------------------------------------------------------------------

void test_sc_off_from_running_succeeds() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    stub_setMillis(200);
    tick::setNowMs(200);
    Print output;
    serial_commands::processLine("off", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_off_from_idle_succeeds() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    tick::setNowMs(200); state_machine::stop();   // → Shutdown
    Print output;
    stub_setMillis(300);
    tick::setNowMs(300);
    serial_commands::processLine("off", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_off_when_already_off_returns_error() {
    resetAll();  // starts in Off
    Print output;
    serial_commands::processLine("off", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
}

void run_commands_run_tests() {
    // start
    RUN_TEST(test_sc_start_from_off_succeeds);
    RUN_TEST(test_sc_start_from_idle_succeeds);
    RUN_TEST(test_sc_start_when_already_running_returns_error);

    // stop
    RUN_TEST(test_sc_stop_when_running_succeeds);
    RUN_TEST(test_sc_stop_when_not_running_returns_error);

    // reboot
    RUN_TEST(test_sc_reboot_reports_request);

    // off
    RUN_TEST(test_sc_off_from_running_succeeds);
    RUN_TEST(test_sc_off_from_idle_succeeds);
    RUN_TEST(test_sc_off_when_already_off_returns_error);
}
