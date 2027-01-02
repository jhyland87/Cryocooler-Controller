/**
 * @file test_commands_show.cpp
 * @brief Native unit tests for the `show` status, summary, board, fsm and pt1000 commands.
 *
 * This file has no main().  It exposes run_commands_show_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "Print.h"
#include "serial_commands.h"
#include "state_machine.h"
#include "tick.h"
#include "commands_test_helpers.h"

// ---------------------------------------------------------------------------
// show status
// ---------------------------------------------------------------------------

void test_sc_status_returns_ok() {
    resetAll();
    Print output;
    serial_commands::processLine("show status", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
}

void test_sc_status_contains_state_name() {
    resetAll();
    Print output;
    serial_commands::processLine("show status", output);
    // In Off state the state name is "Off"
    TEST_ASSERT_TRUE(output.contains("Off"));
}

void test_sc_status_shows_running_yes_when_running() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    Print output;
    serial_commands::processLine("show status", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(output.contains("yes"));
}

void test_sc_status_shows_running_no_when_stopped() {
    resetAll();
    Print output;
    serial_commands::processLine("show status", output);
    TEST_ASSERT_TRUE(output.contains("no"));
}

// ---------------------------------------------------------------------------
// show fsm / show fsm history
// ---------------------------------------------------------------------------

void test_sc_show_fsm_when_off() {
    resetAll();
    Print output;
    serial_commands::processLine("show fsm", output);
    TEST_ASSERT_TRUE(output.contains("[OK] Off (-1) | running: no"));
    TEST_ASSERT_TRUE(output.contains("System is off"));
}

void test_sc_show_fsm_when_running() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    stub_setMillis(350);
    Print output;
    serial_commands::processLine("show fsm", output);
    TEST_ASSERT_TRUE(output.contains("[OK] CoarseCooldown (2) | running: yes | in state: 250ms"));
}

void test_sc_show_fsm_history_lists_newest_first() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    Print output;
    serial_commands::processLine("show fsm history", output);
    TEST_ASSERT_TRUE(output.contains("[OK] FSM history ("));
    TEST_ASSERT_TRUE(output.contains("[ 0] CoarseCooldown"));
    TEST_ASSERT_TRUE(output.contains("T+100 ms"));
    TEST_ASSERT_TRUE(output.contains("[ 1] "));
}

// ---------------------------------------------------------------------------
// show board
// ---------------------------------------------------------------------------

void test_sc_board_returns_ok() {
    resetAll();
    Print output;
    serial_commands::processLine("show board", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
}

// ---------------------------------------------------------------------------
// show summary
// ---------------------------------------------------------------------------

void test_sc_summary_returns_ok() {
    resetAll();
    Print output;
    serial_commands::processLine("show summary", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
}

void test_sc_summary_contains_state_name() {
    resetAll();
    Print output;
    serial_commands::processLine("show summary", output);
    // In Off state the machine reports "Off"
    TEST_ASSERT_TRUE(output.contains("Off"));
}

void test_sc_summary_shows_running_status() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    Print output;
    serial_commands::processLine("show summary", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(output.contains("yes"));  // running: yes
}

// ---------------------------------------------------------------------------
// show pt1000
// ---------------------------------------------------------------------------

void test_sc_show_pt1000_prints_measured_and_corrected() {
    Print output;
    serial_commands::processLine("show pt1000", output);
    TEST_ASSERT_TRUE(output.contains("Raw count : 2179166"));
    TEST_ASSERT_TRUE(output.contains("Measured  : 1001.17 ohm = 0.299 C"));
    TEST_ASSERT_TRUE(output.contains("Corrected : 1000.00 ohm = 0.001 C"));
}

void run_commands_show_tests() {
    // show status
    RUN_TEST(test_sc_status_returns_ok);
    RUN_TEST(test_sc_status_contains_state_name);
    RUN_TEST(test_sc_status_shows_running_yes_when_running);
    RUN_TEST(test_sc_status_shows_running_no_when_stopped);

    // show fsm / show fsm history
    RUN_TEST(test_sc_show_fsm_when_off);
    RUN_TEST(test_sc_show_fsm_when_running);
    RUN_TEST(test_sc_show_fsm_history_lists_newest_first);

    // show board
    RUN_TEST(test_sc_board_returns_ok);

    // show summary
    RUN_TEST(test_sc_summary_returns_ok);
    RUN_TEST(test_sc_summary_contains_state_name);
    RUN_TEST(test_sc_summary_shows_running_status);

    // show pt1000
    RUN_TEST(test_sc_show_pt1000_prints_measured_and_corrected);
}
