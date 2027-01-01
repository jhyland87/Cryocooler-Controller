/**
 * @file config.h
 * @brief User-facing application configuration.
 *
 * This file contains the parameters most likely to need adjustment when
 * setting up, calibrating, or operating the cryocooler:
 *   - Hardware calibration (RTD type, sensor coefficients)
 *   - Operating setpoints (target temperature, safety limits)
 *   - Timing thresholds (settle duration, stall window)
 *   - Feature flags (telemetry, autostart)
 *
 * Pin assignments live in pin_config.h.
 * Internal algorithm parameters live in config_advanced.h, which is
 * included at the bottom of this file — no need to include it separately.
 *
 * NOTE: ADS1220 enum values (gain, IDAC, mode) are defined in the
 * ADS1220_WE library header.
 */

#ifndef CONFIG_H
#define CONFIG_H

#include <stdint.h>

#include "pin_config.h"

// =============================================================================
// Compressor
// =============================================================================

// Enable the compressor relay subsystem.
// Set false to skip initialisation and service entirely (e.g. when the
// relay driver is not fitted or you want to bench-test without it).
#define ENABLE_COMPRESSOR false

// Hard upper limit on how long a timed compressor run may last.
// Any 'start compressor' duration exceeding this value is clamped to it.
// Set to 0 to disable the limit (not recommended).
#define COMPRESSOR_MAX_RUN_MS   static_cast<uint32_t>(120u * 60u * 1000u)  // 2 hours in milliseconds

// =============================================================================
// System
// =============================================================================

// Network name of the board: WiFi hostname and mDNS name (<HOSTNAME>.local).
// The web build reads this line too (dashboard/vite.config.ts,
// scripts/embed_web.py, scripts/ota-update.sh), so keep it a plain quoted string. Lowercase letters, digits and hyphens only.
#define HOSTNAME      "cryocooler"

#define ENABLE_LOGGER false

// Enable HTTP OTA firmware updates (GET /ota — upload form, POST /ota — flash).
// Requires an OTA-capable partition table (partitions.csv) and WiFi connectivity.
// Set false to compile out the OTA endpoint entirely.
#define ENABLE_OTA true

// Login for the dashboard and OTA pages (HTTP digest). The user name is fixed;
// the passwords are set from the serial console and saved in flash
// ('set dashboard password', 'set ota password'). The dashboard is open until a
// password is set. OTA starts at this default: change it.
#define WEB_AUTH_USERNAME     "admin"
#define OTA_DEFAULT_PASSWORD  "cryocooler123"

// false: /ota takes uploads with no login, so anyone on the network can flash
// the board. For bench work only; set true before the board goes on a shared network.
#define OTA_REQUIRE_PASSWORD  false

// How long a "Remember me" dashboard login lasts.
#define DASHBOARD_REMEMBER_DAYS  30

#define SERIAL_BAUD   static_cast<uint32_t>(115200)

// =============================================================================
// Network / HTTP API
// =============================================================================

#define HTTP_API_PORT static_cast<uint16_t>(80)

// =============================================================================
// ESP-NOW — peer-to-peer telemetry bridge
// =============================================================================
//
// ESP-NOW coexists with WiFi (STA mode) on the same radio.  The transmit
// channel is determined automatically by the AP association — the peer device
// must be configured to listen on the same channel.
//
// Fragmentation: ESP-NOW frames are limited to 250 bytes.  Telemetry JSON is
// split into 246-byte chunks, each prefixed with a 4-byte header:
//   [msg_id][total_chunks][chunk_index][payload_len][...JSON fragment...]
// The peer reassembles chunks that share the same msg_id (wraps at 255).

// Enable ESP-NOW telemetry forwarding.  WiFi, HTTP dashboard, and OTA all
// remain fully operational when this is true.
#define ENABLE_ESPNOW  false

// MAC address of the receiving ESP32.
// Find it by running `Serial.println(WiFi.macAddress())` on the peer.
// Format: {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF}
// IMPORTANT: replace the placeholder below before enabling ESP-NOW.
// d0:cf:13:05:6f:0c
#define ESPNOW_PEER_MAC  { 0xd0, 0xcf, 0x13, 0x05, 0x6f, 0x0c }

// Telemetry burst interval sent to the peer (milliseconds).
// 1000 ms matches the dashboard broadcast cadence.
#define ESPNOW_SEND_INTERVAL_MS  static_cast<uint32_t>(1000)

// =============================================================================
// Telemetry
// =============================================================================

// Telemetry output at power-up (frame snapshot, serial dump, WebSocket broadcast).
// `enable telemetry` / `disable telemetry` change it until the next reset.
#define TELEMETRY_ENABLED        true

// true: send telemetry frames in every state.
// false: in Idle, send one frame on entering it and then stop until the state changes.
// Requires telemetry to be enabled.
#define EMIT_TELEMETRY_WHEN_IDLE true

// =============================================================================
// RTD Sensor (ADS1220 + PT1000)
// =============================================================================

#define ANALOG_RESOLUTION static_cast<uint8_t>(12)

// Reference resistor value in ohms (external precision resistor between
// REFP0 and REFN0 on the ADS1220).  Adjust to your measured value.
#define PT1000_REF_R    static_cast<float>(3854.0f)

// ADC gain setting.  Gain 1 with PGA disabled for PT1000 (high signal).
#define PT1000_GAIN     static_cast<float>(1.0f)

// Nominal 0 °C resistance of the PT1000 RTD element.
#define PT1000_R0       static_cast<float>(1000.0f)

// 24-bit ADC full-scale value (2^23 for signed).
#define ADS1220_ADC_FULL_SCALE  static_cast<float>(8388608.0f)

// =============================================================================
// Amplifier (AD9837 waveform generator, AD9833 register set)
// =============================================================================

// Output frequency in Hz.
#define AMPLIFIER_FREQ_HZ  static_cast<uint16_t>(60)

// DDS master clock (16 MHz oscillator; the AD9837 is limited to 16 MHz).
// MD_AD9833 assumes 25 MHz unless told otherwise.
#define AMPLIFIER_DDS_MCLK_HZ  static_cast<uint32_t>(16e6)

// Maximum allowable RMS output voltage (VAC).
// This is the absolute ceiling — the system can never exceed this even at
// full cooldown.  The proportional overvoltage check uses this as the
// upper bound of a temperature-scaled limit (see AMPLIFIER_OVERVOLTAGE_MARGIN_VAC).
#define AMPLIFIER_MAX_VOLTAGE_VAC  static_cast<float>(120.0f)

// Margin (VAC) above the proportional voltage target before an overvoltage
// fault is raised.  The allowable RMS voltage is:
//   allowed = proportional_target(tempC) + AMPLIFIER_OVERVOLTAGE_MARGIN_VAC
// where proportional_target scales linearly from 0 V at AMBIENT_START_C to
// AMPLIFIER_MAX_VOLTAGE_VAC at SETPOINT_C.  A margin of 5 V means the
// system tolerates minor measurement noise / transient overshoot without
// false-faulting.
#define AMPLIFIER_OVERVOLTAGE_MARGIN_VAC  static_cast<float>(5.0f)

// Maximum allowable continuous RMS output current (A).
// Exceeding this while running immediately transitions to Fault (SensorFault).
// Set to 0.0f to disable current fault detection.
// Calibrate to your cryocooler's rated maximum current draw.
#define AMPLIFIER_MAX_CURRENT_A  static_cast<float>(5.0f)

// Time (ms) the +-15 V power-good input (PG_15V_N_PIN) must hold a new level
// before the amplifier module logs a change.
#define AMPLIFIER_POWER_GOOD_DEBOUNCE_MS  static_cast<uint32_t>(50)

// =============================================================================
// Safety — system supply voltage
// =============================================================================

// Minimum allowable DC system supply voltage (V).
// Dropping below this from any state immediately transitions to Fault.
// Set to 0.0f to disable (treated as "not monitored").
#define MIN_SYSTEM_VOLTAGE_VDC  static_cast<float>(11.5f)

// Minimum voltage (V) for 12 V-dependent control hardware modules
// (cooling, amplifier, cold_head, compressor).  When the bus voltage
// drops below this threshold, each module is individually disabled and
// demoted to UNDERVOLTAGE.  It is re-initialised once the voltage has held
// at or above MIN_SYSTEM_VOLTAGE_VDC for MODULE_VOLTAGE_RECOVERY_HOLD_MS; the
// FSM fault stays latched until cleared.
//
// This fires before the FSM-level MIN_SYSTEM_VOLTAGE_VDC fault (11.5 V)
// to give the modules a chance to shut down outputs gracefully.
#define MIN_MODULE_VOLTAGE_VDC  static_cast<float>(11.0f)

// =============================================================================
// Safety — overstroke detection
// =============================================================================

// Cryocooler motor coil, measured at the motor leads with the cooler
// disconnected.  Used to estimate back-EMF (include/back_emf.h).
#define MOTOR_COIL_RESISTANCE_OHM  static_cast<float>(3.5f)
#define MOTOR_COIL_INDUCTANCE_H    static_cast<float>(0.0025f)

// Estimated back-EMF (V RMS) above which an overstroke backoff is raised.
// Back-EMF is proportional to piston stroke at a fixed drive frequency.
// 0.0f disables the check; `set bemf limit` can lower it for a test.
#define BACK_EMF_LIMIT_VRMS  static_cast<float>(0.0f)

// Sudden fall of the load impedance (V / I) below its slow baseline, as a
// fraction of the baseline, that raises an overstroke backoff (0.2 = 20 %).
// 0.0f disables the check.
#define BACK_EMF_IMPEDANCE_DROP_FRACTION  static_cast<float>(0.0f)

// Below this RMS current the power readings are noise: no back-EMF estimate
// is reported and the electrical checks cannot trip.
#define BACK_EMF_MIN_CURRENT_A  static_cast<float>(0.3f)

// Below this RMS current no power factor is reported: the reading is a ratio
// of noise and jumps between 0 and -1.
#define POWER_FACTOR_MIN_CURRENT_A  static_cast<float>(0.3f)

// Maximum number of backoff events before the state machine enters Fault.
// Cumulative DAC reduction at this point = BACKOFF_MAX_COUNT × BACKOFF_DAC_STEP.
#define BACKOFF_MAX_COUNT  static_cast<uint8_t>(10)

// =============================================================================
// Temperature Thresholds (Celsius)
// =============================================================================

// Plausibility bounds for the cold-stage temperature sensor (Celsius).
// Readings outside this range — including the 0 K default before first read —
// indicate a sensor hardware fault (open/short circuit or no data yet).
// Checked only while the system is running to avoid false faults on startup.
// MIN is set well below liquid-nitrogen temperature (-196 °C); MAX is set above
// any ambient temperature a cryocooler environment could legitimately reach.
#define MIN_PLAUSIBLE_COLDHEAD_TEMP_C  static_cast<float>(-210.15f)
#define MAX_PLAUSIBLE_COLDHEAD_TEMP_C  static_cast<float>(50.85f)

// A PT1000 present/absent change must hold this long before it is logged.
#define COLD_HEAD_PRESENCE_DEBOUNCE_MS  static_cast<uint32_t>(500)

// The cold-head temperature is reported (telemetry, dashboard, run history)
// only after this many consecutive readings each sit within the band of the
// one before.  Until then it is reported as "no reading", not as 0.  One
// reading takes two control ticks (400 ms), so 5 readings is about 2 s.
// Applies again after any sensor fault.
#define COLD_HEAD_STABLE_READINGS  static_cast<uint8_t>(5)
#define COLD_HEAD_STABLE_BAND_C    static_cast<float>(0.5f)


#define MIN_PLAUSIBLE_AMBIENT_TEMP_C  static_cast<float>(0.0f)
#define MAX_PLAUSIBLE_AMBIENT_TEMP_C  static_cast<float>(33.0f)

// Target cold-stage temperature.  The system aims to reach and hold this.
#define SETPOINT_C              static_cast<float>(-195.15f) // 78 kelvin.

// Temperature boundary between Coarse Cool-down (state 2) and
// Fine Cool-down (state 3).
#define COARSE_FINE_THRESHOLD_C static_cast<float>(-188.15f)

// Assumed ambient / start temperature — top of the DAC ramp range.
// DAC output = 0 at AMBIENT_START_C and AMPLIFIER_RESOLUTION at SETPOINT_C.
#define AMBIENT_START_C         static_cast<float>(21.85f)

// Cold-stage is considered "at setpoint" when within this many Celsius of
// SETPOINT_C (used for overshoot / settle transitions).
#define SETPOINT_TOLERANCE_C    static_cast<float>(3.0f)

// =============================================================================
// Cooldown Rate Limiting
// =============================================================================

// Maximum allowable cooling rate (C/min).
// If the measured rate exceeds this the DAC is held (not incremented).
#define MAX_COOLDOWN_RATE_C_PER_MIN  static_cast<float>(20.0f)

// =============================================================================
// Temperature Stall Detection
// =============================================================================

// Observation window for stall detection (milliseconds).
// If the cold stage has not dropped by STALL_MIN_DROP_C within this window
// while in a cool-down state, the system transitions to Fault.
#define STALL_DETECT_WINDOW_MS  static_cast<uint32_t>(6e5)     // 10 minutes

// Minimum temperature drop required within STALL_DETECT_WINDOW_MS.
#define STALL_MIN_DROP_C        static_cast<float>(2.0f)

// =============================================================================
// Settling / Baseline Timing
// =============================================================================

// Temperature must remain within SETPOINT_TOLERANCE_C for this duration
// before the state machine advances from Settle (5) → Baseline (6).
#define SETTLE_DURATION_MS    static_cast<uint32_t>(6e4)     // 60 s

// Duration of the Baseline (6) data-collection state before advancing to
// Operating (7).
#define BASELINE_DURATION_MS  static_cast<uint32_t>(3e5)     // 5 minutes

// =============================================================================
// Shutdown Sequence
// =============================================================================

// Duration of the Shutdown (9) state during which the DAC ramps to 0
// before returning to Idle.  Prevents motor stress from abrupt stops.
#define SHUTDOWN_DURATION_MS  static_cast<uint32_t>(5000)    // 5 s

// =============================================================================
// Power-up behaviour
// =============================================================================

// true: if the system was running when power was lost, start cooling again by
// itself at the next power-up (power-on or brown-out reset only).
// false: always power up in Off; the operator sends `start`.
#define RESUME_AFTER_RESET  false

// =============================================================================
// Cooling — behaviour
// =============================================================================

// While the cryocooler is not running, the fan and pump stop once the coolant
// is below this value (°C).  They run again when the cooler starts.
#define COOLING_OFF_BELOW_COOLANT_TEMP  static_cast<float>(30.0f)

// =============================================================================
// Coolant sensor — hardware calibration (Alphacool ES)
// =============================================================================

// ── NTC thermistor ────────────────────────────────────────────────────────
// Source: https://download.alphacool.com/legacy/kOhm_Sensor_Table_Alphacool.pdf

// Supply voltage for the thermistor voltage divider (V).
#define COOLING_TEMP_SUPPLY_V       static_cast<float>(3.3f)

// Series reference resistor in the voltage divider (Ω).
// Match to the actual resistor fitted on your board.
#define COOLING_TEMP_REF_RESISTOR  static_cast<float>(1e4f)

// NTC nominal resistance at the reference temperature T0 (Ω).
#define COOLING_TEMP_R0            static_cast<float>(1e4f)

// Reference temperature for the Beta equation (K).  25 °C = 298.15 K.
#define COOLING_TEMP_T0            static_cast<float>(298.15f)

// Beta coefficient of the NTC element (K).
#define COOLING_TEMP_BETA          static_cast<float>(3435.0f)

// ── Flow sensor ───────────────────────────────────────────────────────────
// Hall-effect pulses emitted per impeller revolution.
#define COOLING_FLOW_PULSES_PER_REV  static_cast<uint8_t>(1)

// Maximum pump flow rate (L/h).  The Alphacool lookup table is extrapolated
// linearly above 300 L/h and clamped at this ceiling.
#define COOLING_FLOW_MAX_LPH         1200.0f

// =============================================================================
// Coolant tracking setpoints
// =============================================================================

// Nominal coolant operating temperature (°C) — centre of the in-range band.
#define COOLING_COOLANT_NOMINAL_TEMP_C  static_cast<float>(25.0f)

// Expected coolant flow rate (L/min) at 100 % normalised pump speed.
// The flow tracking monitor scales this proportionally to the current pump
// duty so the setpoint tracks what the pump *should* be delivering.
// Calibrated from measured data: 35 % norm → ~16.4 LPM → 100 % ≈ 47 LPM.
#define COOLING_FLOW_NOMINAL_LPM        static_cast<float>(47.0f)

// =============================================================================
// Advanced parameters
// =============================================================================
// Internal algorithm constants, ADC/DAC tuning, loop timing, tracking-monitor
// thresholds, and FSM diagnostics.  Calibrated for the reference hardware;
// edit only when modifying hardware or retuning control algorithms.
#include "config_advanced.h"

#endif // CONFIG_H
