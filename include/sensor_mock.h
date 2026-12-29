/**
 * @file sensor_mock.h
 * @brief Runtime sensor override layer for hardware-free FSM testing.
 *
 * When mock mode is active, every sensor read site pulls values from the
 * Overrides table instead of polling real hardware.  All override values can
 * be changed at runtime via serial commands (see mock_commands.cpp), so you
 * can drive the state machine through any scenario without physical sensors:
 *
 * @verbatim
 *   enable mock                          -- enter mock mode (safe defaults)
 *   disable mock                         -- return to real hardware
 *   show mock                            -- print current override values
 *   set mock temp   <C>                      -- cold-stage temperature (Celsius)
 *   set mock rate   <C/min>                  -- cooling rate
 *   set mock rms    <V>                      -- RMS voltage (compressor drive)
 *   set mock current <A>                     -- INA239 current
 *   set mock voltage <V>                     -- INA239 bus voltage
 *   set mock stall  <0|1>                    -- temperature-stall flag
 * @endverbatim
 *
 * Dynamic / time-varying behaviour
 * ---------------------------------
 * Use ramps to simulate a continuously changing sensor value without sending
 * manual commands every loop tick:
 *
 * @verbatim
 *   set mock ramp temp    <startC>  <endC>  <C/min>   -- e.g. set mock ramp temp 26.85 -195.15 3.5
 *   set mock ramp rms     <startV>  <endV>  <V/min>   -- e.g. set mock ramp rms 0 1.5 0.05
 *   set mock ramp voltage <startV>  <endV>  <V/min>   -- e.g. set mock ramp voltage 24 10 1.0
 *   set mock ramp stop                                 -- cancel all active ramps
 *   set mock ramp stop temp                            -- cancel temp ramp only
 * @endverbatim
 *
 * While a temp ramp is active, sensor_mock::service() also auto-derives the
 * coolingRate field so the FSM sees a consistent dT/dt.
 *
 * Call sensor_mock::service(millis()) once per loop tick (before any module
 * reads) to advance active ramps.
 *
 * Notes:
 *  - Only compiled for the embedded target (guarded by `#ifdef ARDUINO`).
 *  - The Overrides struct is value-initialised to safe, benign defaults
 *    (room temperature, no faults) so enabling mock mode without setting
 *    any values is always safe.
 */

#ifndef SENSOR_MOCK_H
#define SENSOR_MOCK_H

#include <stdint.h>
#include <stdbool.h>
#include <time.h>
#include <Arduino.h>
#include "tick.h"

namespace sensor_mock {

/** All injectable sensor values in one flat struct. */
struct Overrides {
    // ── Cold head (PT1000 / ADS1220) ───────────────────────────────────────
    float tempC       = 26.85f;   ///< Cold-stage temperature, Celsius
    float coolingRate = 0.0f;     ///< Cooling rate, C/min (positive = cooling down)

    // ── Electrical ──────────────────────────────────────────────────────────
    float rmsVoltageV = 0.0f;     ///< Back-EMF RMS voltage (compressor drive)
    float rmsCurrentA = 0.0f;     ///< Back-EMF RMS current, Amperes
    float current    = 0.0f;     ///< INA239 current, Amperes
    float voltage    = 0.0f;     ///< INA239 bus voltage, Volts

    // ── Flags ────────────────────────────────────────────────────────────────
    bool  stalled     = false;    ///< Temperature-stall detection output

};

// =============================================================================
// Ramp subsystem
// =============================================================================

/**
 * Which field a RampSpec targets.
 * Indices are stable — used as array indices in sensor_mock.cpp.
 */
enum class RampField : uint8_t {
    Temp    = 0,  ///< Overrides::tempC  (also auto-updates coolingRate)
    Rms     = 1,  ///< Overrides::rmsVoltageV
    Voltage = 2,  ///< Overrides::voltage
    Count   = 3   ///< sentinel — total number of rampable fields
};

/**
 * Parameters for one active ramp segment.
 * The ramp moves linearly from startVal to endVal at ratePerMin units/minute.
 * When the value reaches endVal the ramp deactivates automatically.
 */
struct RampSpec {
    bool     active     = false;
    float    startVal   = 0.0f;
    float    endVal     = 0.0f;
    float    ratePerMin = 0.0f;   ///< Always > 0; direction is derived from start/end
    uint32_t startMs    = 0;
};

// =============================================================================
// Core API
// =============================================================================

/**
 * Activate mock mode.
 * Override values retain whatever was set previously (or safe defaults on the
 * first call).
 */
void enable();

/** Deactivate mock mode. Next loop tick reads all values from real hardware. */
void disable();

/** Returns true while mock mode is active. */
bool isActive();

/**
 * Returns a mutable reference to the current override table.
 * Callers may read or write individual fields directly:
 *
 *   sensor_mock::get().tempC = -188.15f;
 */
Overrides& get();

// =============================================================================
// Ramp API
// =============================================================================

/**
 * Start a linear ramp for the given field.
 *
 * @param field      Which sensor field to ramp.
 * @param startVal   Value at t=0.
 * @param endVal     Target value; ramp stops when this is reached.
 * @param ratePerMin Speed in units per minute (must be > 0).
 * The corresponding Overrides field is set to startVal immediately.
 * Calling this again for the same field replaces the previous ramp.
 */
void startRamp(RampField field,
               float startVal, float endVal, float ratePerMin);

/**
 * Cancel the ramp for the given field.
 * The current Overrides value is left as-is (frozen at the last computed
 * value), so the FSM won't see a sudden jump.
 */
void stopRamp(RampField field);

/** Cancel all active ramps. */
void stopAllRamps();

/**
 * Retrieve the RampSpec for inspection (e.g. for status output).
 * @param field  The field whose spec is requested.
 */
const RampSpec& getRamp(RampField field);

/**
 * Advance all active ramps by computing the new value for @p nowMs and
 * writing it into the Overrides table.  For Temp ramps, coolingRate is also
 * updated to match the ramp rate.
 *
 * Call once per loop tick, before any module reads.
 *
 * Has no effect when mock mode is inactive or when no ramp is active.
 *
 */
void service();

} // namespace sensor_mock

#endif // SENSOR_MOCK_H
