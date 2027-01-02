/**
 * @file cold_head.cpp
 * @brief ADS1220 RTD cold_head sensor implementation
 *
 * Maintains a ring buffer of (timestamp, tempC) samples for cooling-rate
 * calculation and cold_head-stall detection.
 *
 * Hardware:
 *   - ADS1220 on the shared SPI bus (mode 1), chip select ADS1220_CS
 *   - PT1000 RTD in 4-wire configuration
 *   - R_ref = 3854 ohm 0.1% reference resistor
 *   - IDAC1 routed to AIN3, sense on AIN1(+)/AIN0(-)
 *   - External REFP0/REFN0 (ratiometric measurement)
 *   - DRDY is not wired to the MCU: conversions are timed instead
 */

#include <Arduino.h>
#include <ADS1220_WE.h>
#include <RunningAverage.h>
#include <optional>

#include "pin_config.h"
#include "config.h"
#include "cold_head.h"
#include "conversions.h"
#include "module.h"
#include "imu.h"
#include "amplifier.h"
#include "esp_log.h"
#include "sensor_mock.h"
#include "hardware.h"
#include "tracking.h"
#include "tick.h"
#include "logger.h"
#include "spi_device.h"
#include "state_change_monitor.h"
#include "reading_stabilizer.h"

static LogStream _Log = Log.createChildLogger("cold_head");
// ---------------------------------------------------------------------------
// Module-private types and state
// ---------------------------------------------------------------------------


struct TempSample {
    uint32_t timestampMs;
    float    tempC;
    float    ambientTempC;
    float    rmsVoltageV;
    float    rmsCurrentA;
};

// Shares the main SPI bus (already started by hardware::init); no DRDY pin.
static constexpr SpiChipSelect sAdcChipSelect(ADS1220_CS);
static ADS1220_WE ads1220(&hardware::spi(), sAdcChipSelect.chipSelectId(), -1, false, true);

// Single-shot conversion at 20 SPS takes 204850 / 4.096 MHz = 50 ms.
static constexpr uint32_t ADS1220_CONVERSION_MS = 60;

// A wrong ice-point value would shift every temperature, including the limits.
static_assert(PT1000_R0 >= 990.0f && PT1000_R0 <= 1010.0f,
              "PT1000_R0 is more than 1 % from 1000 ohms; check the sensor and PT1000_REF_R");

// Ring buffer - fixed size determined by TEMP_HISTORY_SIZE
static TempSample  sHistory[TEMP_HISTORY_SIZE];
static uint8_t     sHead         = 0;   // index of next write position
static uint8_t     sCount        = 0;   // number of valid samples stored
static float       sLastTempK    = 0.0f;
static float       sLastTempC    = 0.0f;
static float       sLastAmbientTempC = 0.0f;
static float        sLastRmsVoltageV = 0.0f;
static float        sLastRmsCurrentA = 0.0f;
// Mock injection state — set by setLastReadings(), cleared by read().
// When active, getCoolingRateCPerMin() and isStalled() return these values
// directly instead of computing from the ring buffer.
static bool  sMockInjected    = false;
static float sMockCoolingRate = 0.0f;
static bool  sMockStalled     = false;

// Module-local RTD mock — bypasses ADS1220 hardware without enabling the
// global sensor_mock layer.  Allows the rest of the system to run on real
// hardware while the temperature probe is absent or not yet wired up.
static bool  sLocalMockEnabled = false;
static float sLocalMockTempC   = 26.85f;

// Set to true when the most recent read() detected an ADS1220 communication
// failure or a temperature reading outside [MIN_PLAUSIBLE_COLDHEAD_TEMP_C,
// MAX_PLAUSIBLE_COLDHEAD_TEMP_C].
// Self-clears on the next clean read.  Exposed via hasSensorFault().
static bool sRtdFaultActive = false;
// Latest real conversion; empty when mocked or the ADS1220 does not answer.
static std::optional<cold_head::Pt1000Reading> sPt1000Reading;
// Debounced PT1000 presence. Starts "absent", so an unplugged sensor stays
// silent; only found/dropped transitions are logged.
static StateChangeMonitor sPt1000Presence(COLD_HEAD_PRESENCE_DEBOUNCE_MS);

// Holds the temperature back from reporting until the first readings settle.
static ReadingStabilizer sTempSettled(COLD_HEAD_STABLE_READINGS, COLD_HEAD_STABLE_BAND_C);

static constexpr char TAG[] = "cold_head";

// ---------------------------------------------------------------------------
// Setpoint tracking
// ---------------------------------------------------------------------------

// Target temperature set by the state machine via setTargetTempC().
// NAN while the system is idle/off/fault — only populated when the FSM
// enters a cooling state.  The dashboard treats NAN as "no target".
static float targetTempC_ = NAN;

// Tracks how closely the measured cold-stage temperature follows targetTempC_.
// Only active while the FSM is in the Operating state; nullopt otherwise.
// Constructed by startTemperatureTracking() (onEnterOperating) and destroyed
// by stopTemperatureTracking() (onExitOperating).
static std::optional<TrackingMonitor<float>> tempTracker_;

// Running average over computed cooling-rate values to smooth out sensor noise.
// Window of 15 samples @ 200 ms/sample ≈ 3 s of additional smoothing on top
// of the ring-buffer window, giving a much steadier readout.
static RunningAverage coolingRateAvg(15);
// ---------------------------------------------------------------------------
// Internal helpers
// ---------------------------------------------------------------------------

static void pushSample(uint32_t nowMs, float tempC, float ambientTempC, float rmsVoltageV, float rmsCurrentA) {
    sHistory[sHead].timestampMs = nowMs;
    sHistory[sHead].tempC       = tempC;
    sHistory[sHead].ambientTempC = ambientTempC;
    sHistory[sHead].rmsVoltageV = rmsVoltageV;
    sHistory[sHead].rmsCurrentA = rmsCurrentA;
    sHead = static_cast<uint8_t>((sHead + 1) % TEMP_HISTORY_SIZE);
    if (sCount < TEMP_HISTORY_SIZE) {
        ++sCount;
    }
}

/**
 * Return a reference to the sample at logical index @p index
 * (0 = oldest, count-1 = newest).
 */
static const TempSample& sampleAt(uint8_t index) {
    // oldest slot in the ring is (head - count + i) mod SIZE
    auto idx = static_cast<uint8_t>(
        (sHead + TEMP_HISTORY_SIZE - sCount + index) % TEMP_HISTORY_SIZE);
    return sHistory[idx];
}

/** Convert a raw ADC count to resistance and temperature (ratiometric). */
static cold_head::Pt1000Reading convertPt1000(int32_t rawCount) {
    cold_head::Pt1000Reading reading{};
    reading.rawCount = rawCount;
    // R_pt1000 = (ADC / 2^23) * R_ref / gain
    reading.measuredOhms   = (static_cast<float>(rawCount) / ADS1220_ADC_FULL_SCALE)
                             * PT1000_REF_R / PT1000_GAIN;
    reading.measuredTempC  = conversions::resistanceToTemperaturePT1000(reading.measuredOhms);
    reading.correctedOhms  = conversions::correctPt1000Resistance(reading.measuredOhms, PT1000_R0);
    reading.correctedTempC = conversions::resistanceToTemperaturePT1000(reading.correctedOhms);
    return reading;
}

/**
 * Feed one conversion result to the presence monitor and log a change.
 * @param readingOk  True when the reading was a plausible temperature.
 * @param tempC      Converted temperature, or NAN for an empty SPI frame.
 * @param nowMs      Current time in milliseconds.
 */
static void updatePt1000Presence(bool readingOk, float tempC, uint32_t nowMs) {
    const auto event = sPt1000Presence.update(readingOk, nowMs);
    if (event == StateChangeMonitor::Event::Restored) {
        _Log.printf("ADS1220: PT1000 detected (%.2f C)\n", tempC);
        return;
    }
    if (event != StateChangeMonitor::Event::Lost) {
        return;
    }
    if (isnan(tempC)) {
        _Log.println(F("ADS1220: PT1000 not detected (empty SPI frame)"));
        return;
    }
    _Log.printf("ADS1220: PT1000 not detected (%.2f C outside [%.1f, %.1f])\n",
                tempC,
                static_cast<float>(MIN_PLAUSIBLE_COLDHEAD_TEMP_C),
                static_cast<float>(MAX_PLAUSIBLE_COLDHEAD_TEMP_C));
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

// Configures the ADS1220 for PT1000 4-wire ratiometric measurement:
//   - MUX AIN1(+) / AIN0(-), gain 1 with the PGA bypassed (PT1000 gives
//     ~10x the PT100 signal, so gain 8 would overrange)
//   - external reference on REFP0/REFN0, IDAC1 (250 uA) routed to AIN3
//   - 20 SPS single-shot with simultaneous 50/60 Hz rejection
//   - non-blocking: conversions are started and read on a timer
static void configureAdc() {
    ads1220.setCompareChannels(ADS1220_MUX_1_0);
    ads1220.setGain(ADS1220_GAIN_1);
    ads1220.bypassPGA(true);
    ads1220.setDataRate(ADS1220_DR_LVL_0);
    ads1220.setConversionMode(ADS1220_SINGLE_SHOT);
    ads1220.setVRefSource(ADS1220_VREF_REFP0_REFN0);
    ads1220.setFIRFilter(ADS1220_50HZ_60HZ);
    ads1220.setIdacCurrent(ADS1220_IDAC_250_MU_A);
    ads1220.setIdac1Routing(ADS1220_IDAC_AIN3_REFN1);
    ads1220.setNonBlockingMode(true);
}

namespace cold_head {

module::InitStatus init() {
    // ACS37800 voltage/current readings are owned by the amplifier module.
    // cold_head::read() pulls from amplifier::getLastRmsVoltage/CurrentA().

    _Log.println(F("Initializing ADS1220..."));
    const module::InitStatus rtdStatus = initRTD();
    if (rtdStatus != module::MODULE_INIT_SUCCESS) {
        ESP_LOGE(TAG, "ADS1220 initialization failed! Status: %s", module::initStatusName(rtdStatus));
        _Log.printf("ADS1220 initialization failed! Status: %s\n", module::initStatusName(rtdStatus));
        return rtdStatus;
    }
    _Log.println(F("ADS1220 initialization successful!"));
    return module::MODULE_INIT_SUCCESS;
}

module::InitStatus initACS() {
    // ACS37800 is owned by the amplifier module.
    // cold_head pulls voltage/current readings from amplifier::getLastRmsVoltage()
    // and amplifier::getLastRmsCurrent() instead of accessing the sensor directly.
    return module::MODULE_INIT_SUCCESS;
}

module::InitStatus initRTD() {
    // Local mock: skip all hardware access entirely.
    if (sLocalMockEnabled) {
        _Log.printf("Local RTD mock active (%.2f C) - skipping ADS1220 hardware init\n",
                 sLocalMockTempC);
        return module::MODULE_INIT_SUCCESS;
    }

    if (!ads1220.init() && !sensor_mock::isActive()) {
        _Log.println(F("Could not initialize ADS1220! Check SPI wiring."));
        return module::MODULE_INIT_HARDWARE_ERROR;
    }
    configureAdc();

    ESP_LOGI(TAG, "ADS1220 configured for PT1000 4-wire measurement");
    return module::MODULE_INIT_SUCCESS;
}

/// Looks again for an ADS1220 that was missing at init, every few seconds.
static void retryAdcInit() {
    static uint32_t lastProbeMs = 0;
    const uint32_t nowMs = tick::nowMs();
    if (static_cast<uint32_t>(nowMs - lastProbeMs) < COLD_HEAD_ADC_REPROBE_INTERVAL_MS) {
        return;
    }
    lastProbeMs = nowMs;
    if (!ads1220.init()) {
        return;
    }
    configureAdc();
    Module::overrideInitStatus(module::MODULE_INIT_SUCCESS);
    _Log.println(F("ADS1220 found - temperature readings resumed"));
}

module::ServiceStatus service() {
    // If hardware init failed, don't touch the SPI bus — a missing ADS1220
    // would only return all-zero or all-one frames every tick.
    // V/I (amplifier) and ambient (IMU) come from other modules, so keep them
    // current even when the RTD is unusable.
    if (Module::getInitStatus() == module::MODULE_INIT_HARDWARE_ERROR
        && !sensor_mock::isActive() && !sLocalMockEnabled) {
        retryAdcInit();
    }
    if (Module::getInitStatus() != module::MODULE_INIT_SUCCESS
        && !sensor_mock::isActive() && !sLocalMockEnabled) {
        sLastRmsVoltageV  = amplifier::getLastRmsVoltage();
        sLastRmsCurrentA  = amplifier::getLastRmsCurrent();
        sLastAmbientTempC = imu::getTemperature();
        sPt1000Reading.reset();
        return module::MODULE_SERVICE_SKIPPED;
    }

    const uint32_t nowMs = tick::nowMs();
    // Global sensor_mock takes precedence over the local RTD mock.
    if (sensor_mock::isActive()) {
        const auto& mo = sensor_mock::get();
        setLastReadings(mo.tempC, mo.coolingRate, mo.stalled, mo.rmsVoltageV, mo.rmsCurrentA);
        // Check plausibility even for mock readings so tests can exercise the fault path.
        sRtdFaultActive = (sLastTempC < static_cast<float>(MIN_PLAUSIBLE_COLDHEAD_TEMP_C) ||
                          sLastTempC > static_cast<float>(MAX_PLAUSIBLE_COLDHEAD_TEMP_C));
        return module::MODULE_SERVICE_OK;
    }

    // Local RTD mock: return the configured temperature, everything else zeroed.
    // coolingRate and stalled stay at their defaults (0 / false) since we are
    // holding a fixed temperature — the state machine will not fault for stall
    // unless it is actively in a cooldown state and expects a drop.
    if (sLocalMockEnabled) {
        setLastReadings(sLocalMockTempC, 0.0f, false, 0.0f, 0.0f);
        sRtdFaultActive = false;
        return module::MODULE_SERVICE_OK;
    }

    {
    sMockInjected = false;   // real read supersedes any prior mock injection
    // Voltage/current are owned by the amplifier module; pull the latest reading.
    sLastRmsVoltageV = amplifier::getLastRmsVoltage();
    sLastRmsCurrentA = amplifier::getLastRmsCurrent();
    // "Ambient" is the IMU die temperature, i.e. the cooler body the IMU is
    // mounted on; pull every tick so it stays current when the RTD read returns early.
    sLastAmbientTempC = imu::getTemperature();

    // ── Non-blocking ADS1220 RTD measurement ────────────────────────────
    // Uses a two-phase state machine:
    //   Phase 0: Kick off a single-shot conversion via ads1220.start()
    //   Phase 1: After ADS1220_CONVERSION_MS (DRDY is not wired), read the
    //            24-bit result
    // Returns early each cycle that the conversion is still running, keeping
    // the main loop non-blocking.

    static uint32_t sRtdStartMs  = 0;
    static bool     sConvStarted = false;

    if (!sConvStarted) {
        // SPI has no ACK, so a dropped configuration (the chip may have been
        // power-cycled) shows up as the PGA bypass bit reading back clear.
        if (sRtdFaultActive || !ads1220.isPGABypassed()) {
            configureAdc();
        }
        ads1220.start();
        sConvStarted = true;
        sRtdStartMs  = nowMs;
        return module::MODULE_SERVICE_OK;  // conversion starting — nothing to read yet
    }

    // Return early while the conversion is still running.
    if ((nowMs - sRtdStartMs) < ADS1220_CONVERSION_MS) {
        return module::MODULE_SERVICE_OK;
    }

    // Measurement complete — read the 24-bit result (already sign-extended).
    sConvStarted = false;  // ready for next cycle

    const int32_t signed_raw = ads1220.getRawData();

    // All-zero or all-one frames mean no device is driving MISO.
    if (signed_raw == 0 || signed_raw == -1) {
        sRtdFaultActive = true;
        sPt1000Reading.reset();
        sTempSettled.reset();
        updatePt1000Presence(false, NAN, nowMs);
        return module::MODULE_SERVICE_ERROR;
    }

    sPt1000Reading    = convertPt1000(signed_raw);
    const float tempC = sPt1000Reading->correctedTempC;

    // --- plausibility check ---
    const bool anyFault = tempC < static_cast<float>(MIN_PLAUSIBLE_COLDHEAD_TEMP_C) ||
                          tempC > static_cast<float>(MAX_PLAUSIBLE_COLDHEAD_TEMP_C);
    updatePt1000Presence(!anyFault, tempC, nowMs);

    sRtdFaultActive = anyFault;
    if (anyFault) {
        sTempSettled.reset();
    } else {
        sTempSettled.update(tempC);
    }

    sLastTempC = tempC;
    pushSample(nowMs, tempC, sLastAmbientTempC, sLastRmsVoltageV, sLastRmsCurrentA);

    // Feed the freshly computed ring-buffer rate into the running average so
    // that getCoolingRateCPerMin() returns a smoothed value.
    if (sCount >= 2) {
        const auto& oldest = sampleAt(0);
        const auto& newest = sampleAt(static_cast<uint8_t>(sCount - 1));
        const uint32_t dtMs = newest.timestampMs - oldest.timestampMs;
        if (dtMs > 0) {
            const float dTempC    = oldest.tempC - newest.tempC;
            const float dtMinutes = static_cast<float>(dtMs) / 6e4f;
            coolingRateAvg.addValue(dTempC / dtMinutes);
        }
    }
    } // real hardware path

    // Update the tracking monitor if it is active (Operating state only).
    if (tempTracker_) {
        tempTracker_->update(targetTempC_, sLastTempC);
    }

    return module::MODULE_SERVICE_OK;
}

void setLastReadings(float tempC,
                     float coolingRateCPerMin, bool stalled, float rmsVoltageV, float rmsCurrentA) {
    sLastTempC         = tempC;
    sMockCoolingRate   = coolingRateCPerMin;
    sMockStalled       = stalled;
    sMockInjected      = true;
    sPt1000Reading.reset();
    sTempSettled.forceStable();  // injected values need no settling
    sLastRmsVoltageV   = rmsVoltageV;
    sLastRmsCurrentA   = rmsCurrentA;
    // Push a timestamped sample so the ring buffer stays current;
    // this lets real stall / rate code pick up correctly if mock is disabled.
    pushSample(tick::nowMs(), tempC, sLastAmbientTempC, rmsVoltageV, rmsCurrentA);
}

// float readAmbientTemperature() {
//     sensors.requestTemperatures(); // Send the command to get temperatures
//     if (sensors.getDeviceCount() > 0) {
//         return sensors.getTempCByIndex(0);
//     }
//     return 0.0f;
// }

void checkFaults() {
    // ADS1220 has no fault register; service() detects faults and logs
    // PT1000 presence changes.  Kept for API compatibility.
}

float getLastTempC() {
    return sLastTempC;
}

std::optional<Pt1000Reading> getPt1000Reading() {
    return sPt1000Reading;
}

bool hasSensorFault() {
    return sRtdFaultActive;
}

bool hasValidTemp() {
    return !sRtdFaultActive && sTempSettled.isStable();
}

// float getLastAmbientTempC() {
//     return lastAmbientTempC;
// }

float getLastTempCBelowAmbient() {
    return sLastAmbientTempC - sLastTempC;
}

float getCoolingRateCPerMin() {
    if (sMockInjected) return sMockCoolingRate;
    // Return the running average of ring-buffer cooling rates for a smooth
    // readout.  Falls back to 0 until the first value has been added.
    if (coolingRateAvg.getCount() == 0) return 0.0f;
    return coolingRateAvg.getAverage();
}

bool isStalled() {
    if (sMockInjected) return sMockStalled;
    return false;
    if (sCount < 2) return false;

    const auto& newest = sampleAt(static_cast<uint8_t>(sCount - 1));
    const uint32_t windowStart = (newest.timestampMs >= STALL_DETECT_WINDOW_MS)
                                 ? newest.timestampMs - STALL_DETECT_WINDOW_MS
                                 : 0;

    // Find the oldest sample within the detection window
    float refTempC = newest.tempC;
    for (uint8_t sampleIndex = 0; sampleIndex < sCount; ++sampleIndex) {
        const auto& sample = sampleAt(sampleIndex);
        if (sample.timestampMs >= windowStart) {
            refTempC = sample.tempC;
            break;
        }
    }

    // Stalled if the drop within the window is below the minimum threshold
    const float drop = refTempC - newest.tempC;
    return (drop < STALL_MIN_DROP_C);
}

float getLastAmbientTempC(){
    return sLastAmbientTempC;
}

float getTemperatureToPercent(){
    const float tempC = getLastTempC();
    const float T_MAX = AMBIENT_START_C;
    const float T_MIN = SETPOINT_C;

    // Clamp temperature
    //if (tempC >= T_MAX) return 0.0;
    //if (tempC <= T_MIN) return 100.0;

    // Linear interpolation
    float percent = (T_MAX - tempC) / (T_MAX - T_MIN) * 100.0;

    return percent;
}

float getLastRmsVoltage() {
    return sLastRmsVoltageV;
}

float getLastRmsCurrent() {
    return sLastRmsCurrentA;
}

// ---------------------------------------------------------------------------
// Setpoint tracking
// ---------------------------------------------------------------------------

void setTargetTempC(float targetC) {
    // Reset the timer when the target changes significantly, so the monitor
    // does not inherit stale elapsed time from the previous setpoint.
    if (tempTracker_ && fabsf(targetC - targetTempC_) > COLD_HEAD_TRACK_HYSTERESIS_C) {
        tempTracker_->reset();
    }
    targetTempC_ = targetC;
}

float getTargetTempC() {
    return targetTempC_;
}

void startTemperatureTracking() {
    tempTracker_.emplace(TrackingMonitor<float>::Config{
        /* hysteresis     */ COLD_HEAD_TRACK_HYSTERESIS_C,
        /* fullScale      */ COLD_HEAD_TRACK_FULL_SCALE_C,
        /* warningDelayMs */ COLD_HEAD_TRACK_WARNING_MS,
        /* faultDelayMs   */ COLD_HEAD_TRACK_FAULT_MS,
        /* tag            */ TAG,
        /* label          */ "temperature",
    });
}

void stopTemperatureTracking() {
    tempTracker_.reset();
}

float getTemperatureScore() {
    return tempTracker_ ? tempTracker_->getScore() : 1.0f;
}

TrackingMonitor<float>::State getTemperatureTrackingState() {
    return tempTracker_ ? tempTracker_->getState() : TrackingMonitor<float>::State::IN_RANGE;
}

// ---------------------------------------------------------------------------
// Module-local RTD mock API
// ---------------------------------------------------------------------------

void enableMock(float tempC) {
    sLocalMockEnabled = true;
    sLocalMockTempC   = tempC;
    _Log.printf("Local RTD mock enabled at %.2f C\n", tempC);
#ifdef ARDUINO
    // If the module hasn't initialised successfully yet (e.g. ADS1220 absent),
    // run init() now — it will short-circuit through initRTD()'s mock branch and
    // set _initStatus = SUCCESS.  This means the caller never needs a separate
    // 'run reinit' just to enable the cold-head mock.
    if (Module::getInitStatus() != module::MODULE_INIT_SUCCESS) {
        Module::init();
    }
#endif
}

void disableMock() {
    sLocalMockEnabled = false;
    _Log.println(F("Local RTD mock disabled - will use real ADS1220 after the next 'run reinit'"));
}

bool isMockEnabled() {
    return sLocalMockEnabled;
}

} // namespace cold_head
