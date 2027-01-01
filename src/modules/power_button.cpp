/**
 * @file power_button.cpp
 * @brief Graceful power-off from the LTC2954 push-button controller.
 */

#include "power_button.h"

#include <Arduino.h>

#include "amplifier.h"
#include "config.h"
#include "logger.h"
#include "pin_config.h"
#include "power_good.h"
#include "state_machine.h"
#include "tick.h"

namespace power_button {

static LogStream _Log = Log.createChildLogger("power_button");

static bool     sArmed = false;
static bool     sHolding = false;
static bool     sPoweringOff = false;
static bool     sKillAsserted = false;
static uint32_t sHoldStartMs = 0;
static uint32_t sPowerOffStartMs = 0;
static uint32_t sKillStartMs = 0;

// Float KILL# (the 5 V bias pulls it high) and wait for the next hold.  Only
// reached when USB keeps the ESP32 running after the 12 V side has gone.
static void releaseKillAndRearm() {
    pinMode(PWR_KILL_PIN, INPUT);
    sKillAsserted = false;
    sPoweringOff = false;
    sHolding = false;
    sArmed = false;
    _Log.println(F("Still running after KILL (USB power): KILL released, button re-armed"));
}

// True once INT# has been low for POWER_HOLD_MS.  A hold only counts after INT#
// has been seen high, so a press that is already down at boot or re-arm is ignored.
static bool holdReached(uint32_t now) {
    if (digitalRead(PWR_INT_PIN) == HIGH) {
        sArmed = true;
        sHolding = false;
        return false;
    }
    if (!sArmed) {
        return false;
    }
    if (!sHolding) {
        sHolding = true;
        sHoldStartMs = now;
        return false;
    }
    return static_cast<uint32_t>(now - sHoldStartMs) >= POWER_HOLD_MS;
}

module::InitStatus init() {
    // R8 pulls INT# up; the LTC2954 output is open drain.
    pinMode(PWR_INT_PIN, INPUT);
    return module::MODULE_INIT_SUCCESS;
}

module::ServiceStatus service() {
    const uint32_t now = tick::nowMs();
    if (sKillAsserted) {
        if (static_cast<uint32_t>(now - sKillStartMs) >= POWER_KILL_PULSE_MS) {
            releaseKillAndRearm();
        }
        return module::MODULE_SERVICE_OK;
    }
    if (!sPoweringOff) {
        if (!holdReached(now)) {
            return module::MODULE_SERVICE_SKIPPED;
        }
        sPoweringOff = true;
        sPowerOffStartMs = now;
        _Log.println(F("Power button held: stopping, then releasing the supply"));
        // The Shutdown state ramps the DAC to zero; every other state already holds it there.
        state_machine::stop();
        return module::MODULE_SERVICE_OK;
    }
    const uint16_t dacCounts = amplifier::getDacCurrent();
    const uint32_t elapsedMs = static_cast<uint32_t>(now - sPowerOffStartMs);
    if (!powerOffReady(dacCounts, elapsedMs, POWER_OFF_TIMEOUT_MS)) {
        return module::MODULE_SERVICE_OK;
    }
    if (dacCounts != 0) {
        _Log.printf("WARNING: power-off timed out with DAC at %u, forcing it to zero\n", dacCounts);
    }
    amplifier::hardStop();
    sKillAsserted = true;
    sKillStartMs = now;
    _Log.println(F("Releasing the supply (KILL low)"));
    digitalWrite(PWR_KILL_PIN, LOW);
    pinMode(PWR_KILL_PIN, OUTPUT);
    return module::MODULE_SERVICE_OK;
}

}  // namespace power_button
