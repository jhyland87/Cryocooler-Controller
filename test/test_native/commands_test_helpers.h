/**
 * @file commands_test_helpers.h
 * @brief Shared state reset for the serial command tests (test_commands_*.cpp).
 */
#pragma once

#include "serial_commands.h"
#include "state_machine.h"
#include "telemetry.h"
#include "cooling.h"
#include "tick.h"
#include "wifi_stub.h"
#include "web_auth_stub.h"

extern "C" void stub_setMillis(uint32_t ms);

// ---------------------------------------------------------------------------
// Test helper: reset all state before each serial command test.
// ---------------------------------------------------------------------------

static inline void resetAll() {
    stub_setMillis(0);
    tick::setNowMs(0); state_machine::init();
    serial_commands::init();
    telemetry::enable();  // always start with telemetry on
    cooling::disable();   // reset fan speed and enabled state
    wifi_stub::reset();
    web_auth_stub::reset();
}
