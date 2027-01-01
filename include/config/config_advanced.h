/**
 * @file config_advanced.h
 * @brief Advanced / implementation-level parameters.
 *
 * This file is included automatically by config.h — do not include it
 * directly.  All symbols defined here are available to any translation
 * unit that includes config.h.
 *
 * These parameters govern internal algorithmic behaviour (ramp tuning,
 * ADC internals, loop timing, tracking-monitor thresholds, FSM diagnostics,
 * etc.).  They have been calibrated for the reference hardware and should
 * not need adjustment during normal operation.  Change them only if you
 * are modifying the underlying hardware or retuning the control algorithms.
 */

#ifndef CONFIG_ADVANCED_H
#define CONFIG_ADVANCED_H

#include <stdint.h>


// =============================================================================
// Relays
// =============================================================================
// Compressor relay: GPIO-driven high-side switch (COMPRESSOR_RELAY_PIN in pin_config.h)
// Amplifier relay:  GPIO-driven (AMPLIFIER_RELAY_PIN in pin_config.h)

// =============================================================================
// ADC / DAC internals
// =============================================================================

// ADC read resolution in bits (9–12 on ESP32).
#define ADC_RESOLUTION    static_cast<uint8_t>(12)

// ADC readings below this raw count are treated as 0 (noise floor / off).
#define ADC_MIN_VOLTAGE   static_cast<uint8_t>(15)

// 14-bit DAC full scale (0–16383).  Fixed by the AD5453 hardware.
// Voltage resolution is ~0.007 V/step (120 V / 16383).
#define AMPLIFIER_RESOLUTION  static_cast<uint16_t>(16383)

// ACS37800KMACTR-015B5-SPI scale: +-15 A range, and the voltage divider on the
// Amp Current sheet (R64-R67 = 4 x 1 MOhm, R63 = 4.02 kOhm).
#define ACS37800_CURRENT_RANGE_A  static_cast<uint8_t>(15)
#define ACS37800_RISO_OHMS        static_cast<uint32_t>(4000000UL)
#define ACS37800_RSENSE_OHMS      static_cast<uint32_t>(4020)

// How long the power button must be held (INT# low) before power-off starts.
// A shorter press is ignored.
#define POWER_HOLD_MS             static_cast<uint32_t>(500)

// Longest wait for the amplitude to reach zero once power-off has started.
// POWER_HOLD_MS plus this is about the LTC2954 forced-off time (3.1 s with
// C41 = 470 nF), which cuts power by itself if the button stays held.
#define POWER_OFF_TIMEOUT_MS      static_cast<uint32_t>(2500)

// How long KILL# is held low before it is released.  On USB power the ESP32
// outlives the 12 V side, and a KILL# left low would cut the next power-on.
#define POWER_KILL_PULSE_MS       static_cast<uint32_t>(100)

// =============================================================================
// Amplifier ramp rates (DAC counts per LOOP_INTERVAL_MS tick)
// =============================================================================
//
// Four times the former 12-bit values, which keeps the same wall-clock ramp speed
// at 14-bit resolution.

// Maximum DAC increment per main-loop tick (soft ramp-rate cap).
// At LOOP_INTERVAL_MS = 200 ms, 64 counts/tick → full-scale in ~51 s.
#define AMPLIFIER_MAX_STEP_PER_INTERVAL       static_cast<uint16_t>(64)

#define AMPLIFIER_RAMP_RATE_VERY_FAST         static_cast<uint16_t>(64)
#define AMPLIFIER_RAMP_RATE_FAST              static_cast<uint16_t>(64)
#define AMPLIFIER_RAMP_RATE_MEDIUM            static_cast<uint16_t>(64)
#define AMPLIFIER_RAMP_RATE_SLOW              static_cast<uint16_t>(128)
#define AMPLIFIER_RAMP_RATE_VERY_SLOW         static_cast<uint16_t>(192)

// Time the shutdown ramp takes from full scale to 0 (STOP, and a manual level
// released while stopped); a lower starting level takes proportionally less.
// Keep it below SHUTDOWN_DURATION_MS so the ramp ends before the relay opens.
#define AMPLIFIER_SHUTDOWN_RAMP_MS  static_cast<uint32_t>(2500)

// Output stage swing at full DAC code: 10 Vpp into the amplifier input
// (set on the bench, see hardware/kicad/DESIGN_REVIEW.md).
#define AMPLIFIER_DAC_MAX_OUTPUT_VOLTAGE_V   static_cast<float>(10.0f)

// =============================================================================
// Overstroke detection — algorithm internals
// =============================================================================

// Time constant (ms) of the filter on the back-EMF and impedance readings.
// The ACS37800 reports one line cycle at a time, so single readings wander.
#define BACK_EMF_SMOOTHING_MS         static_cast<uint32_t>(500)

// Time constant (ms) of the slow impedance baseline, and how long valid
// readings must run before the impedance-drop check arms.
#define BACK_EMF_BASELINE_MS          static_cast<uint32_t>(10000)
#define BACK_EMF_BASELINE_SETTLE_MS   static_cast<uint32_t>(20000)

// Minimum time (ms) between two electrical overstroke events, so the drive
// has time to respond to one backoff before the next.
#define BACK_EMF_HOLDOFF_MS           static_cast<uint32_t>(2000)

// =============================================================================
// Sensor re-detection
// =============================================================================

// How often (ms) a module looks again for a sensor that is missing or stopped
// responding (cable unplugged, supply jumper pulled), so readings come back
// without a reinit.
#define AMPLIFIER_ACS_REPROBE_INTERVAL_MS   static_cast<uint32_t>(2000)
#define SYSINFO_INA239_REPROBE_INTERVAL_MS  static_cast<uint32_t>(2000)
#define COLD_HEAD_ADC_REPROBE_INTERVAL_MS   static_cast<uint32_t>(2000)

// Bring-up aid: 1 logs the raw ACS37800 registers and the MISO pull check
// every 10 s. Off for now.
#define AMPLIFIER_ACS_RAW_LOG_ENABLED       0

// IMU: WHO_AM_I is checked this often (ms); this many wrong answers in a row
// mark it missing.
#define IMU_PRESENCE_CHECK_INTERVAL_MS      static_cast<uint32_t>(1000)
#define IMU_PRESENCE_MISSED_CHECKS          static_cast<uint8_t>(3)

// A module disabled for low supply voltage is re-initialised once the supply
// has stayed at or above MIN_SYSTEM_VOLTAGE_VDC for this long (ms).
#define MODULE_VOLTAGE_RECOVERY_HOLD_MS     static_cast<uint32_t>(3000)

// DAC counts subtracted from the target per confirmed backoff event.
// At AMPLIFIER_RESOLUTION = 16383, each step is ~4.9 % of full scale.
#define BACKOFF_DAC_STEP              static_cast<uint16_t>(800)

// Back-off recovery, after the OEM SuperFilter's back-off counter (US6098409
// FIG 5C: ~30 s hold, ~10 s decay; estimates from its printed part values).
// Hits closer together than this count once.
#define BACKOFF_MIN_INTERVAL_MS       static_cast<uint32_t>(200)
// The offset holds this long after the last hit...
#define BACKOFF_HOLD_MS               static_cast<uint32_t>(3e4)
// ...then decays exponentially with this time constant.
#define BACKOFF_DECAY_TAU_MS          static_cast<float>(1e4f)

// =============================================================================
// Indicator LED timing
// =============================================================================

// Brightness for the on-board WS2812 status LED (0–255).
#define WAVE_STATUS_LED_BRIGHTNESS        static_cast<uint8_t>(10)

// Flash period for "fast" flashing (2 Hz → 500 ms full cycle).
#define INDICATOR_FLASH_FAST_PERIOD_MS    static_cast<uint32_t>(500)

// Flash period for "slow" flashing (1 Hz → 1000 ms full cycle).
#define INDICATOR_FLASH_SLOW_PERIOD_MS    static_cast<uint32_t>(1000)

// How long after power-up a RESUME_AFTER_RESET restart waits for a valid
// cold-head temperature and initialised control modules before giving up (ms).
#define RESUME_AFTER_RESET_TIMEOUT_MS     static_cast<uint32_t>(3e4)

// Duration of the AMBER power-on flash during Initialize (state 0).
#define INDICATOR_INIT_AMBER_MS           static_cast<uint32_t>(1500)

// Time each colour of the power-on LED sequence is shown (blue, cyan, magenta,
// white). The state colours are held back until the sequence ends.
#define INDICATOR_STARTUP_STEP_MS         static_cast<uint32_t>(300)

// =============================================================================
// Loop & service timing
// =============================================================================

// Main loop read/update interval (milliseconds).
#define LOOP_INTERVAL_MS  static_cast<uint32_t>(200)

// How often the indicator updates (milliseconds).
#define INDICATOR_UPDATE_INTERVAL_MS  static_cast<uint32_t>(100)

// How often the cooling module updates its tracking monitors (milliseconds).
#define COOLING_CHECK_CYCLE_MS  static_cast<uint32_t>(1000)

// How often the cooling module snapshots the pulse counter and reads the ADC.
// Must be shorter than COOLING_CHECK_CYCLE_MS.
#define COOLING_SENSOR_SAMPLE_MS  static_cast<uint32_t>(100)

// Running-average window depth: 100 samples × 100 ms = 10 s smoothing.
#define COOLING_SENSOR_AVG_SAMPLES  static_cast<uint8_t>(100)

// =============================================================================
// Coolant sensor ADC internals
// =============================================================================

// 12-bit ADC full scale (fixed by hardware).
#define COOLING_TEMP_ADC_RESOLUTION   static_cast<float>(4095.0f)

// ADC reference voltage (V) — matches the ESP32-S3 supply rail.
#define COOLING_TEMP_ADC_VREF         static_cast<float>(3.3f)

// ADC oversampling factor for the NTC temperature read (16 samples averaged).
#define COOLING_TEMP_OVERSAMPLE       static_cast<uint8_t>(16)


// =============================================================================
// Fan and pump tach
// =============================================================================

// How long a channel may have drive applied with no tach pulses before the
// stall flag is raised.
#define COOLING_TACH_STALL_MS  static_cast<uint32_t>(5000)

// true: that channel gets full drive for COOLING_START_KICK_MS each time it
// starts from 0 (boot included), then drops to the commanded duty.  The kick is
// 100 %, so on the pump it goes past COOLING_PUMP_MAX_DUTY_PCT.
#define COOLING_FAN_START_KICK_ENABLED   false
#define COOLING_PUMP_START_KICK_ENABLED  false
#define COOLING_START_KICK_MS            static_cast<uint32_t>(1000)

// =============================================================================
// Pump — duty-cycle normalisation & software LUT configuration
// =============================================================================

// Maximum hardware PWM duty (0–255 raw) sent to the pump channel.
// 51 is about 20 % — adjust down if the pump stalls.
// All user-facing pump speeds are expressed in a normalised 0–100 % range
// that maps linearly to 0–COOLING_PUMP_MAX_DUTY_PCT at the hardware level.
//   user 0 %   → hardware 0      user 50 % → hardware ~26
//   user 100 % → hardware 51
#define COOLING_PUMP_MAX_DUTY_PCT  static_cast<uint8_t>(51)

// Initial safe pump duty (normalised 0–100 %) applied at startup before
// the software LUT evaluates its first temperature update.
// 30 % normalised → ~5 hw duty → ~2360 RPM (steady).
#define COOLING_PUMP_INITIAL_DUTY_PCT  static_cast<uint8_t>(30)

// Software LUT hysteresis for the fan (°C).
// Temperature must drop this many degrees below a threshold before the
// duty cycle steps back down (prevents rapid hunting / sawtooth RPM).
#define COOLING_FAN_LUT_HYSTERESIS_C   static_cast<uint8_t>(2)

// Software LUT hysteresis for the pump (°C).
// Temperature must drop this many degrees below a threshold before the
// duty cycle steps back down (prevents rapid hunting).
#define COOLING_PUMP_LUT_HYSTERESIS_C  static_cast<uint8_t>(3)


// =============================================================================
// Temperature ring-buffer (cooling-rate and stall calculations)
// =============================================================================

// Number of (timestamp, temperature) samples retained in the ring buffer.
// Must be >= 2.
#define TEMP_HISTORY_SIZE  static_cast<uint8_t>(20)

// =============================================================================
// FSM history ring buffer
// =============================================================================

// Number of state-transition records retained.
// Older entries are silently overwritten once the buffer is full.
// Accessible via the 'show fsm history' serial command.
#define FSM_HISTORY_LIMIT  static_cast<uint8_t>(20)

// =============================================================================
// Fault history ring buffer
// =============================================================================

// Number of fault records retained (one record per Fault-state entry).
// Older entries are silently overwritten once the buffer is full.
// Accessible via the 'show fault history' serial command.
#define FAULT_HISTORY_LIMIT  static_cast<uint8_t>(8)

// =============================================================================
// Run recorder (PSRAM)
// =============================================================================

// Hours of history the run recorder keeps; the oldest sample is overwritten once
// full. Each hour is 3,600 samples of 144 B at 1 Hz, about 0.5 MB of the 16 MB
// PSRAM. The dashboard build reads this too, so rebuild both (a full `pio run`).
// Served at GET /api/history.
#define RUN_RECORDER_HOURS      static_cast<uint32_t>(6)

// Interval between run recorder samples (milliseconds).
#define RUN_RECORDER_PERIOD_MS  static_cast<uint32_t>(1000)

// Samples kept by the run recorder.
#define RUN_RECORDER_CAPACITY   (RUN_RECORDER_HOURS * 3600u * 1000u / RUN_RECORDER_PERIOD_MS)

// =============================================================================
// FSM oscillation detection
// =============================================================================

// Number of consecutive same-pair bounces before declaring oscillation.
// The detector checks the last (FSM_OSCILLATION_MIN_CYCLES * 2) entries.
// Must satisfy: FSM_OSCILLATION_MIN_CYCLES * 2 <= FSM_HISTORY_LIMIT
//
// Example (FSM_OSCILLATION_MIN_CYCLES = 3):
//   History (newest→oldest): Fine, Coarse, Fine, Coarse, Fine, Coarse
//   → 3 full round-trips → oscillation fault on the next tick.
#define FSM_OSCILLATION_MIN_CYCLES  static_cast<uint8_t>(3)

// All cycles must have occurred within this duration.
// Protects against false positives from identical-state pairs separated by
// long periods of normal operation.
#define FSM_OSCILLATION_WINDOW_MS  static_cast<uint32_t>(3e5)     // 5 minutes

// =============================================================================
// Tracking Monitor — cold_head temperature
// =============================================================================

// Deadband: temperature must deviate beyond this to start the warning timer.
#define COLD_HEAD_TRACK_HYSTERESIS_C        static_cast<float>(1.0f)

// Deviation at which the tracking score reaches 0%.
#define COLD_HEAD_TRACK_FULL_SCALE_C       static_cast<float>(10.0f)

// Time (ms) continuously outside the band before a WARNING is logged.
#define COLD_HEAD_TRACK_WARNING_MS         static_cast<uint32_t>(6e4)     // 60 s

// Time (ms) continuously outside the band before a FAULT is raised.
#define COLD_HEAD_TRACK_FAULT_MS           static_cast<uint32_t>(3e5)     // 5 min

// =============================================================================
// Tracking Monitor — amplifier output frequency
// =============================================================================

// Acceptable error (Hz) between IMU-measured and AD9833 set-point.
#define AMPLIFIER_FREQ_TRACK_HYSTERESIS_HZ  static_cast<float>(0.5f)

// Frequency error (Hz) at which the score reaches 0%.
#define AMPLIFIER_FREQ_TRACK_FULL_SCALE_HZ  static_cast<float>(5.0f)

// Time (ms) continuously outside the band before a WARNING is logged.
#define AMPLIFIER_FREQ_TRACK_WARNING_MS    static_cast<uint32_t>(1e4)     // 10 s

// Time (ms) continuously outside the band before a FAULT is raised.
#define AMPLIFIER_FREQ_TRACK_FAULT_MS      static_cast<uint32_t>(3e4)     // 30 s

// =============================================================================
// Tracking Monitor — amplifier output voltage
// =============================================================================

// Acceptable RMS voltage error (V) around the target.
#define AMPLIFIER_VOLT_TRACK_HYSTERESIS_V   static_cast<float>(0.05f)

// Voltage error (V) at which the score reaches 0%.
#define AMPLIFIER_VOLT_TRACK_FULL_SCALE_V   static_cast<float>(2.0f)

// Time (ms) continuously outside the band before a WARNING is logged.
#define AMPLIFIER_VOLT_TRACK_WARNING_MS    static_cast<uint32_t>(15000)   // 15 s

// Time (ms) continuously outside the band before a FAULT is raised.
#define AMPLIFIER_VOLT_TRACK_FAULT_MS      static_cast<uint32_t>(6e4)     // 60 s

// =============================================================================
// Tracking Monitor — cooling fan duty cycle (forced/manual mode only)
// =============================================================================

// Acceptable duty-cycle error (%) between requested and actual fan speed.
#define COOLING_FAN_TRACK_HYSTERESIS_PCT    static_cast<float>(5.0f)

// Duty-cycle error (%) at which the score reaches 0%.
#define COOLING_FAN_TRACK_FULL_SCALE_PCT   static_cast<float>(30.0f)

// Time (ms) continuously outside the band before a WARNING is logged.
#define COOLING_FAN_TRACK_WARNING_MS       static_cast<uint32_t>(1e4)     // 10 s

// Time (ms) continuously outside the band before a FAULT is raised.
#define COOLING_FAN_TRACK_FAULT_MS         static_cast<uint32_t>(3e4)     // 30 s

// =============================================================================
// Tracking Monitor — coolant temperature (deviation from nominal)
// =============================================================================

// Acceptable deviation around COOLING_COOLANT_NOMINAL_TEMP_C (°C).
#define COOLING_COOLANT_TRACK_HYSTERESIS_C  static_cast<float>(15.0f)

// Deviation (°C) at which the score reaches 0%.
#define COOLING_COOLANT_TRACK_FULL_SCALE_C  static_cast<float>(30.0f)

// Time (ms) continuously outside the band before a WARNING is logged.
#define COOLING_COOLANT_TRACK_WARNING_MS    static_cast<uint32_t>(3e4)     // 30 s

// Time (ms) continuously outside the band before a FAULT is raised.
#define COOLING_COOLANT_TRACK_FAULT_MS      static_cast<uint32_t>(1.2e5)   // 2 min

// =============================================================================
// Tracking Monitor — coolant flow rate (deviation from nominal)
// =============================================================================

// Acceptable deviation around the dynamic flow setpoint (L/min).
// The setpoint is proportional to pump speed, so this is an absolute
// tolerance around the speed-scaled expected flow.
#define COOLING_FLOW_TRACK_HYSTERESIS_LPM   static_cast<float>(3.0f)

// Flow deviation (L/min) at which the score reaches 0%.
#define COOLING_FLOW_TRACK_FULL_SCALE_LPM   static_cast<float>(10.0f)

// Time (ms) continuously outside the band before a WARNING is logged.
#define COOLING_FLOW_TRACK_WARNING_MS       static_cast<uint32_t>(1e4)     // 10 s

// Time (ms) continuously outside the band before a FAULT is raised.
#define COOLING_FLOW_TRACK_FAULT_MS         static_cast<uint32_t>(3e4)     // 30 s


// ====
// IMU
// =============================================================================
// SPI clock for the off-board Adafruit LSM6DSOX module. Its SCK/MOSI level
// shifters (BSS138, 10 k pull-ups) slow the edges; drop to 5e5 if the
// cable shows errors.
#define LSM6DSOX_SPI_FREQUENCY_HZ static_cast<uint32_t>(1e6)

// =============================================================================
// Misc stuff
// =============================================================================
#define ON true
#define OFF false

#endif // CONFIG_ADVANCED_H
