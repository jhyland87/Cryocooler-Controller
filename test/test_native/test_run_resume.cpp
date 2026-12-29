/**
 * @file test_run_resume.cpp
 * @brief Native unit tests for the RESUME_AFTER_RESET decisions (run_resume.h).
 *
 * This file has no main().  It exposes run_run_resume_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>

#include "run_resume.h"

using run_resume::Action;
using state_machine::FaultReason;
using state_machine::State;

void test_resume_waits_during_initialize(void) {
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Wait),
                      static_cast<int>(run_resume::decide(State::Initialize, true, 100)));
}

void test_resume_waits_in_off_until_ready(void) {
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Wait),
                      static_cast<int>(run_resume::decide(State::Off, false, 2000)));
}

void test_resume_starts_from_off_when_ready(void) {
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Start),
                      static_cast<int>(run_resume::decide(State::Off, true, 2000)));
}

void test_resume_abandoned_on_fault(void) {
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Abandon),
                      static_cast<int>(run_resume::decide(State::Fault, true, 2000)));
}

void test_resume_abandoned_when_operator_acted(void) {
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Abandon),
                      static_cast<int>(run_resume::decide(State::Idle, true, 2000)));
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Abandon),
                      static_cast<int>(run_resume::decide(State::CoarseCooldown, true, 2000)));
}

void test_resume_abandoned_after_timeout(void) {
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Abandon),
                      static_cast<int>(run_resume::decide(State::Off, false,
                                                          RESUME_AFTER_RESET_TIMEOUT_MS)));
    TEST_ASSERT_EQUAL(static_cast<int>(Action::Abandon),
                      static_cast<int>(run_resume::decide(State::Off, true,
                                                          RESUME_AFTER_RESET_TIMEOUT_MS)));
}

void test_record_set_while_running(void) {
    TEST_ASSERT_TRUE(run_resume::shouldRecordRunning(true, State::CoarseCooldown,
                                                     FaultReason::None, false));
}

void test_record_cleared_on_stop_and_off(void) {
    TEST_ASSERT_FALSE(run_resume::shouldRecordRunning(false, State::Shutdown,
                                                      FaultReason::None, true));
    TEST_ASSERT_FALSE(run_resume::shouldRecordRunning(false, State::Off,
                                                      FaultReason::None, true));
}

void test_record_cleared_on_other_faults(void) {
    TEST_ASSERT_FALSE(run_resume::shouldRecordRunning(false, State::Fault,
                                                      FaultReason::RmsOvercurrent, true));
    TEST_ASSERT_FALSE(run_resume::shouldRecordRunning(
        false, State::Fault, FaultReason::LowSystemVoltage | FaultReason::SensorFault, true));
}

void test_record_kept_on_low_voltage_fault_only(void) {
    TEST_ASSERT_TRUE(run_resume::shouldRecordRunning(false, State::Fault,
                                                     FaultReason::LowSystemVoltage, true));
    // A low-voltage fault while not running does not create a record.
    TEST_ASSERT_FALSE(run_resume::shouldRecordRunning(false, State::Fault,
                                                      FaultReason::LowSystemVoltage, false));
}

void run_run_resume_tests() {
    RUN_TEST(test_resume_waits_during_initialize);
    RUN_TEST(test_resume_waits_in_off_until_ready);
    RUN_TEST(test_resume_starts_from_off_when_ready);
    RUN_TEST(test_resume_abandoned_on_fault);
    RUN_TEST(test_resume_abandoned_when_operator_acted);
    RUN_TEST(test_resume_abandoned_after_timeout);
    RUN_TEST(test_record_set_while_running);
    RUN_TEST(test_record_cleared_on_stop_and_off);
    RUN_TEST(test_record_cleared_on_other_faults);
    RUN_TEST(test_record_kept_on_low_voltage_fault_only);
}
