/**
 * @file cold_head.h
 * @brief Cold-head temperature sensor interface
 *
 * Manages the ADS1220 24-bit ADC with PT1000 RTD connected to the cold head.
 */

#ifndef COLD_HEAD_H
#define COLD_HEAD_H

#include <stdint.h>
#include <optional>
#include "config.h"
#include "module.h"
#include "tracking.h"
#include "tick.h"

namespace cold_head {

/**
 * Initialize the ADS1220 ADC for PT1000 RTD measurement.
 * Prints a diagnostic message to Serial.
 * @return MODULE_INIT_SUCCESS if begin() succeeds, MODULE_INIT_HARDWARE_ERROR otherwise.
 */
module::InitStatus init();
module::InitStatus initACS();
module::InitStatus initRTD();

/**
 * Read RTD resistance and temperature from hardware.
 * Stores the result internally and prints to Serial.
 * Must be called periodically (every LOOP_INTERVAL_MS).
 *
 */
void read();
/**
 * Inject mock sensor readings directly into the module's cached state without
 * touching any hardware.  Call every control tick instead of read() when the
 * sensor is not physically present (e.g. hardware-free FSM testing).
 *
 * After this call, getLastTempC(), getCoolingRateCPerMin(), and isStalled()
 * all return the injected values until the next real read() is called.
 *
 * @param tempC              Cold-stage temperature in Celsius
 * @param coolingRateCPerMin Cooling rate in C/min (negative = cooling)
 * @param stalled            True if the stage should appear stalled
 * @param rmsVoltageV        Back-EMF RMS voltage in volts
 * @param rmsCurrentA        Back-EMF RMS current in amps
 */
void setLastReadings(float tempC,
                     float coolingRateCPerMin, bool stalled, float rmsVoltageV, float rmsCurrentA);

//float readAmbientTemperature();

/**
 * Return the most recently measured ambient temperature in Celsius.
 * Returns 0.0f before the first successful read.
 */
float getLastAmbientTempC();

float getLastTempCBelowAmbient();


/**
 * No-op kept for API compatibility: service() detects ADS1220 faults and logs
 * only PT1000 found/dropped transitions.
 */
void checkFaults();

/**
 * Return true if the most recent read() detected a sensor fault:
 * either the ADS1220 returned an empty SPI frame, or the computed temperature
 * was outside [MIN_PLAUSIBLE_COLDHEAD_TEMP_C, MAX_PLAUSIBLE_COLDHEAD_TEMP_C].
 *
 * The flag self-clears as soon as a clean, in-range reading is obtained,
 * but the state machine latches into Fault state until clearFault() is called.
 */
bool hasSensorFault();

/**
 * Whether getLastTempC() is fit to report: no sensor fault, and the readings
 * have settled since boot or since the last fault. Reporting only: the state
 * machine's fault check still uses hasSensorFault().
 * @return true if the temperature should be shown.
 */
bool hasValidTemp();

/**
 * Return the most recently measured temperature in Celsius.
 * Returns 0.0f before the first successful read.
 */
float getLastTempC();

/** One PT1000 measurement, before and after the PT1000_R0 correction. */
struct Pt1000Reading {
    int32_t rawCount;        ///< ADS1220 result, signed 24-bit
    float   measuredOhms;    ///< Resistance from the raw count
    float   measuredTempC;   ///< Temperature without the correction
    float   correctedOhms;   ///< Resistance scaled by PT1000_R0
    float   correctedTempC;  ///< Temperature the firmware uses
};

/**
 * Return the latest PT1000 measurement, for calibration.
 * @return nullopt if the ADS1220 gave no reading or the temperature is mocked.
 */
std::optional<Pt1000Reading> getPt1000Reading();

/**
 * Return the current cooling rate in Celsius per minute (positive = cooling).
 * Computed over the oldest and newest samples in the ring buffer.
 * Returns 0.0f if fewer than 2 samples are available.
 */
float getCoolingRateCPerMin();

float getLastRmsVoltage();

float getLastRmsCurrent();

/**
 * Return true if the temperature has stalled: the cold stage has not dropped
 * by STALL_MIN_DROP_C within the most recent STALL_DETECT_WINDOW_MS.
 *
 * Only meaningful during cool-down states -- the caller (state machine)
 * is responsible for checking this only when actively cooling.
 */
bool isStalled();

/**
 * Return the temperature as a percentage of the maximum temperature.
 * 0% = 21.85°C, 100% = -195.15°C
 */
float getTemperatureToPercent();

// ---------------------------------------------------------------------------
// Setpoint tracking
// ---------------------------------------------------------------------------

/**
 * Set the temperature the system is currently trying to reach.
 * Should be called by the state machine whenever the target changes
 * (e.g. CoarseCooldown → FineCooldown → Settle).
 *
 * Resets the tracking timer when the new target differs from the current
 * one by more than the hysteresis band, so the monitor does not inherit
 * stale elapsed time from the previous setpoint.
 *
 * @param targetC  Desired cold-stage temperature in Celsius.
 */
void setTargetTempC(float targetC);

/**
 * Return the current target temperature in Celsius.
 */
float getTargetTempC();

/**
 * Construct the temperature tracking monitor and begin tracking.
 * Must be called when the FSM enters the Operating state.
 */
void startTemperatureTracking();

/**
 * Destroy the temperature tracking monitor and stop tracking.
 * Must be called when the FSM leaves the Operating state.
 */
void stopTemperatureTracking();

/**
 * Tracking score for the cold-stage temperature.
 * 1.0 = measured temperature exactly matches the target.
 * 0.0 = error >= COLD_HEAD_TRACK_FULL_SCALE_C.
 */
float getTemperatureScore();

/**
 * Current state of the temperature tracking monitor.
 * IN_RANGE → value is within the hysteresis band.
 * WARNING  → value has been outside the band for >= COLD_HEAD_TRACK_WARNING_MS.
 * FAULT    → value has been outside the band for >= COLD_HEAD_TRACK_FAULT_MS.
 */
TrackingMonitor<float>::State getTemperatureTrackingState();

// ---------------------------------------------------------------------------
// Module-local RTD mock
//
// Enables the cold_head module to operate without a physical ADS1220/PT1000 probe,
// independently of the global sensor_mock layer.  Only the temperature
// reading is faked; all other hardware (amplifier, cooling fan, relay) runs
// normally on real hardware.
//
// Typical use (probe not yet installed):
//   set mock coldhead 26.85   — enable at 26.85°C (room temperature)
//   run reinit                — cold_head init bypasses ADS1220 hardware
//   start                     — rest of system runs normally
//   set mock coldhead -188.15 — adjust temperature at any time, even while running
//   set mock coldhead off     — disable; next 'run reinit' uses real probe
// ---------------------------------------------------------------------------

/**
 * Enable the module-local RTD mock.
 *
 * While active, init() skips all ADS1220 hardware access and succeeds
 * immediately, and read() returns @p tempC instead of a real RTD reading.
 * The global sensor_mock layer takes precedence if it is also active.
 *
 * Safe to call at any time; takes effect on the next read() tick.
 * Changing the temperature while running is allowed and takes effect
 * immediately without requiring a reinit.
 *
 * @param tempC  Temperature to report in Celsius.  Defaults to 26.85°C.
 */
void enableMock(float tempC = 26.85f);

/**
 * Disable the module-local RTD mock.
 * Takes full effect after the next reinit() — init() will attempt to
 * communicate with the real ADS1220 hardware.
 */
void disableMock();

/** Returns true while the module-local RTD mock is active. */
bool isMockEnabled();

module::ServiceStatus service();

// ── Module interface ──────────────────────────────────────────────────────────

#ifdef ARDUINO
struct Module : ModuleBase<Module> {
    static module::InitStatus init() { return _initStatus = cold_head::init(); }
    static module::ServiceStatus service() { return _serviceStatus = cold_head::service(); }
    static constexpr float minSystemVoltage() { return MIN_MODULE_VOLTAGE_VDC; }
};

ASSERT_MODULE_INTERFACE(Module);
#endif // ARDUINO

} // namespace cold_head

#endif // COLD_HEAD_H
