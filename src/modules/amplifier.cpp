/**
 * @file amplifier.cpp
 * @brief Amplifier control implementation
 *
 * Owns the full amplifier signal chain:
 *   AD9833 waveform generator  →  amplifier board  →  ACS37800 power monitor
 *   AD5453 14-bit multiplying SPI DAC                   (amplitude control)
 *
 * The former dac / waveform / rms modules have been consolidated here.
 *
 * AD5453 SPI protocol notes:
 *   16-bit frame: [C1 C0 D13..D0].  C1,C0 = 00 loads and updates the output;
 *   C1,C0 = 11 switches the data clock edge and must never be sent.  SPI mode 1
 *   (data sampled on the falling edge), up to 50 MHz.  Powers up at zero scale.
 */

#include <Arduino.h>
#include <driver/gpio.h>
#include <SPI.h>
#include <ACS37800.h>
#include <MD_AD9833.h>
#include "pin_config.h"
#include "config.h"
#include "amplifier.h"
#include "conversions.h"
#include "module.h"
#include "imu.h"
#include "sensor_mock.h"
#include "esp_log.h"
#include "hardware.h"
#include "tracking.h"
#include "tick.h"
#include "logger.h"
#include "power_good.h"
#include "state_change_monitor.h"
#include "back_emf.h"
#include "gpio_expander.h"
#include "spi_device.h"

/// How often the expander-read rail flags are sampled (ms).
static constexpr uint32_t RAIL_FLAG_POLL_MS = 250;

// ---------------------------------------------------------------------------
// Module-private state
// ---------------------------------------------------------------------------

static constexpr char TAG[] = "amplifier";
static LogStream _Log = Log.createChildLogger("amplifier");


/// Set true by initDac() once the AD5453 SYNC pin is configured and a test
/// write completes.  Guards dacWrite() so that hardStop() / setOutput()
/// never fire SPI transactions before init.
static bool sDacAvailable = false;

/// True while the relay output is energised (cached).
static bool sRelayState = OFF;

/// Debounced +-15 V power-good level (PG_15V_N_PIN is active LOW).
static PowerGoodMonitor sPowerGood(AMPLIFIER_POWER_GOOD_DEBOUNCE_MS);

// Waveform generator (AD9833 over SPI)
static constexpr SpiChipSelect sWaveformChipSelect(AD9833_CS);
static MD_AD9833 ad9833_(sWaveformChipSelect.chipSelectId());

// RMS power monitor (ACS37800, mode 3 on the shared SPI bus). The driver primes
// SCLK high itself; the hook returns it low for the mode-0/1 devices.
static constexpr SpiChipSelect sPowerMonitorChipSelect(ACS37800_CS);
static ACS37800 acs_(&hardware::spi(), sPowerMonitorChipSelect.chipSelectId(),
                     hardware::idleSpiClockLow);
static bool sAcsAvailable = false;

// AD5453 14-bit multiplying SPI DAC — amplitude control
// SPI settings: Mode 1 (CPOL=0 CPHA=1), MSB first, 4 MHz (AD5453 supports up to 50 MHz)
static const SpiDevice sDac(AD5453_SYNC, SPISettings(4e6, MSBFIRST, SPI_MODE1));
// 14 data bits; the top two bits are C1,C0 = 00 (load and update).
static constexpr uint16_t DAC_DATA_MASK = 0x3FFFu;
// rampTo() ignores differences this small to avoid chasing temperature noise.
static constexpr int32_t DAC_DEADBAND_COUNTS = 4;
uint16_t dacCurrent_ = 0u;

// Manual vout override — set by the "set vout" command to prevent the FSM
// tick from re-applying its computed cooldown target each cycle.
// Cleared automatically when the FSM enters Idle, Shutdown, or Fault.
static bool  voutOverrideActive_ = false;
static float voutOverride_       = 0.0f;
static uint16_t dacBeforeOverride_ = 0u;   // DAC value when the override began

// Set-points
float frequency_ = 0.0f;   // waveform frequency set-point (Hz)

// Latest ACS37800 readings (updated each service() call)
float lastRmsVoltage_      = 0.0f;
float lastRmsCurrent_      = 0.0f;
float lastApparentPowerW_  = 0.0f;
float lastActivePowerW_    = 0.0f;
float lastPowerFactor_     = 0.0f;

// Back-EMF estimate and electrical overstroke detector (include/back_emf.h)
static const back_emf::CoilModel sMotorCoil{MOTOR_COIL_RESISTANCE_OHM, MOTOR_COIL_INDUCTANCE_H};
static back_emf::Detector sBackEmfDetector(back_emf::DetectorConfig{
    BACK_EMF_LIMIT_VRMS, BACK_EMF_IMPEDANCE_DROP_FRACTION, BACK_EMF_SMOOTHING_MS,
    BACK_EMF_BASELINE_MS, BACK_EMF_BASELINE_SETTLE_MS, BACK_EMF_HOLDOFF_MS});
static bool sElectricalOverstroke = false;

// Latest measured frequency from IMU FFT
float lastFrequency_ = 0.0f;

// AD9833 mode tracking
MD_AD9833::mode_t waveformMode_ = MD_AD9833::MODE_OFF;

bool enabled_ = false;

// ---------------------------------------------------------------------------
// Setpoint tracking
// ---------------------------------------------------------------------------

// Target RMS voltage set by the state machine via setTargetVoltage().
static float targetVoltageV_ = 0.0f;

// Tracks how closely the IMU-measured frequency matches the AD9833 set-point.
// Only active while the amplifier is enabled; nullopt otherwise.
// Constructed by enable() and destroyed by disable().
static std::optional<TrackingMonitor<float>> freqTracker_;

// Tracks how closely the measured RMS output voltage matches targetVoltageV_.
// Only active while the amplifier is enabled; nullopt otherwise.
// Constructed by enable() and destroyed by disable().
static std::optional<TrackingMonitor<float>> voltTracker_;

// ---------------------------------------------------------------------------
// Internal relay helper
// ---------------------------------------------------------------------------

/**
 * Drive the relay via a GPIO pin (HIGH = closed, LOW = open).
 */
static void setRelay(bool on) {
    if (on == sRelayState) return;
    sRelayState = on;
    digitalWrite(AMPLIFIER_RELAY_PIN, on ? HIGH : LOW);
    ESP_LOGD(TAG, "Relay → %s", on ? "ON" : "OFF");
}

/**
 * Read the raw power-good level: PG_15V_N is pulled LOW by the power-good
 * stage only while both +-15 V rails are in regulation.
 */
static bool readPowerGoodPin() {
    return digitalRead(PG_15V_N_PIN) == LOW;
}

/**
 * Sample the power-good input and log a line for every confirmed change.
 * The lines reach the dashboard console through the logger ring buffer.
 */
static void pollPowerGood() {
    switch (sPowerGood.update(readPowerGoodPin(), tick::nowMs())) {
        case PowerGoodMonitor::Event::Lost:
            _Log.printf("WARNING: +/-15 V power lost (PG_15V_N high), AMP_REM blocked%s\n",
                        enabled_ ? " while the output was enabled" : "");
            break;
        case PowerGoodMonitor::Event::Restored:
            _Log.printf("+/-15 V power restored after %lu ms (PG_15V_N low)\n",
                        static_cast<unsigned long>(sPowerGood.lastOutageMs()));
            break;
        case PowerGoodMonitor::Event::None:
        default:
            break;
    }
}

/// Individual rail flags read through the GPIO expander (polled).
static RailFlags sRailFlags{};
static bool      sRailFlagsValid = false;
static uint32_t  sLastRailPollMs = 0;

/** Log one rail flag that changed. */
static void logRailChange(const char* rail, bool good) {
    _Log.printf("%s%s power good %s\n", good ? "" : "WARNING: ", rail, good ? "restored" : "lost");
}

/**
 * Read the +-15 V power-good flags through the expander every
 * RAIL_FLAG_POLL_MS and log each one that changed, so a fault names the rail.
 */
static void pollRailFlags() {
    const uint32_t now = tick::nowMs();
    if (sRailFlagsValid && static_cast<uint32_t>(now - sLastRailPollMs) < RAIL_FLAG_POLL_MS) {
        return;
    }
    sLastRailPollMs = now;
    const int16_t state = gpio_expander::readPins();
    if (state < 0) return;
    const RailFlags flags = decodeRailFlags(static_cast<uint8_t>(state), EXPANDER_PIN_PGP_15V,
                                            EXPANDER_PIN_PGN_15V);
    if (sRailFlagsValid) {
        if (flags.posLdo != sRailFlags.posLdo) logRailChange("+15 V (LT3097)", flags.posLdo);
        if (flags.negLdo != sRailFlags.negLdo) logRailChange("-15 V (LT3097)", flags.negLdo);
    } else {
        _Log.printf("Rail flags: +15V %s, -15V %s\n",
                    flags.posLdo ? "ok" : "BAD", flags.negLdo ? "ok" : "BAD");
    }
    sRailFlags      = flags;
    sRailFlagsValid = true;
}

// ---------------------------------------------------------------------------
// Internal DAC helpers
// ---------------------------------------------------------------------------

/**
 * Write @p dacVal (0–AMPLIFIER_RESOLUTION) to the AD5453 DAC via SPI.
 * The cached value is checked first so unchanged set-points do not
 * generate unnecessary SPI traffic.
 *
 * AD5453 16-bit command frame:
 *   Bits 15-14: C1,C0 = 00 (load and update)
 *   Bits 13-0 : D13..D0 (14-bit data)
 */
static void dacWrite(uint16_t dacVal) {
    if (!sDacAvailable) return;
    dacVal = constrain(dacVal, 0u, static_cast<uint16_t>(AMPLIFIER_RESOLUTION));
    if (dacCurrent_ == dacVal) return;

    ESP_LOGD(TAG, "Writing DAC value: %u", dacVal);

    const uint16_t cmd = dacVal & DAC_DATA_MASK;
    {
        SpiTransaction transaction(sDac);
        transaction.transfer16(cmd);
    }

    dacCurrent_ = dacVal;
}

/**
 * Rate-limited step toward @p target by at most @p maxStep counts per call.
 */
static void dacRampInternal(uint16_t target, uint16_t maxStep) {
    target = constrain(target, 0u, static_cast<uint16_t>(AMPLIFIER_RESOLUTION));

    uint16_t next = dacCurrent_;
    if (next < target) {
        const uint16_t step = target - next;
        next += (step > maxStep) ? maxStep : step;
    } else if (next > target) {
        const uint16_t step = next - target;
        next -= (step > maxStep) ? maxStep : step;
    }
    dacWrite(next);
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

namespace amplifier {

module::InitStatus init() {
    // -- Amplifier relay (GPIO) -----------------------------------------------
    _Log.println(F("Initializing amplifier relay (GPIO)..."));
    {
        const module::InitStatus status = initRelay();
        if (status != module::MODULE_INIT_SUCCESS) {
            ESP_LOGE(TAG, "Amplifier relay initialization failed: %d", static_cast<int>(status));
            _Log.printf("Amplifier relay initialization failed: %d\n", static_cast<int>(status));
            return status;
        }
    }
    _Log.println(F("Amplifier relay initialized"));

    // -- +-15 V power good ----------------------------------------------------
    initPowerGood();

    // -- AD5453 DAC ------------------------------------------------------------
    // Multiplying DAC: its code scales the sine wave on VREF, which sets the
    // amplitude sent to the amplifier.
    _Log.println(F("Initializing AD5453 (DAC - Amplitude Control)..."));
    {
        const module::InitStatus status = initDac();
        if (status != module::MODULE_INIT_SUCCESS) {
            ESP_LOGE(TAG, "AD5453 initialization failed: %d", static_cast<int>(status));
            _Log.printf("AD5453 initialization failed: %d\n", static_cast<int>(status));
            return status;
        }
    }
    _Log.println(F("AD5453 DAC initialized"));

    // -- ACS37800 -------------------------------------------------------------
    // This is the power monitor that reads the AC voltage and current coming
    // out of the amplifier.  It is on the shared SPI bus (see docs/acs37800.md).
    _Log.println(F("Initializing ACS37800 (VOUT - Power Monitor, SPI)..."));
    {
        const module::InitStatus status = initAcs();
        if (status != module::MODULE_INIT_SUCCESS) {
            ESP_LOGE(TAG, "ACS37800 initialization failed: %d", static_cast<int>(status));
            _Log.printf("ACS37800 initialization failed: %d\n", static_cast<int>(status));
            return status;
        }
    }
    _Log.println(F("ACS37800 initialized"));

    // -- AD9833 waveform generator --------------------------------------------
    // This is the waveform generator that generates the sine wave that is
    // amplified onto the AD5453 reference input.
    _Log.println(F("Initializing AD9833 (DDS - Waveform Generator)..."));
    {
        const module::InitStatus status = initWaveform();
        if (status != module::MODULE_INIT_SUCCESS) {
            ESP_LOGE(TAG, "AD9833 initialization failed: %d", static_cast<int>(status));
            _Log.printf("AD9833 initialization failed: %d\n", static_cast<int>(status));
            return status;
        }
    }
    _Log.println(F("AD9833 initialized"));
    _Log.println(F("Initialization successful"));

    return module::MODULE_INIT_SUCCESS;
}

module::InitStatus initDac() {
    // AD5453 is write-only SPI — no probing is possible.  Just configure
    // the SYNC line and write zero to ensure the output starts at 0 V.
    // The SPI bus is already initialised by hardware::initSPI().
    sDac.begin();

    sDacAvailable = true;
    dacCurrent_ = UINT16_MAX;         // invalidate cache to force initial write

    // Drive output to 0 V — also serves as a basic connectivity check
    // (SPI has no ACK mechanism, so we trust the write).
    setOutput(0.0f);

    ESP_LOGI(TAG, "AD5453 SPI DAC initialised (CS decoder Y%d, 14-bit, %u full-scale)",
             sDac.chipSelectId() - CS_ID_BASE, AMPLIFIER_RESOLUTION);
    return module::MODULE_INIT_SUCCESS;
}

module::InitStatus initWaveform() {
    ad9833_.begin();
    // AD9833 library's begin() calls SPI.begin() with no args, which reassigns
    // the SPI peripheral to default pins (GPIO 12/11/13).  Restore our pins.
    hardware::initSPI();
    ad9833_.setClk(AMPLIFIER_DDS_MCLK_HZ);  // before any frequency is set
    ad9833_.setMode(MD_AD9833::MODE_SINE);
    waveformMode_ = MD_AD9833::MODE_SINE;
    setFrequency(static_cast<float>(AMPLIFIER_FREQ_HZ));
    ESP_LOGI(TAG, "AD9833 generating %u Hz sine wave",
                  static_cast<unsigned>(AMPLIFIER_FREQ_HZ));
    return module::MODULE_INIT_SUCCESS;
}

module::InitStatus initAcs() {
    // The ACS37800 has no EN pin. Its isolated 5 V supply comes from the
    // ISOW7741 (U17); if that is off, MISO idles high and every read is
    // 0xFFFFFFFF, which would look like full-scale V/I.

    // Probe: write a test N (bits 23:14) into volatile shadow 0x1F, read it
    // back, then restore 0x1F from EEPROM 0x0F (its power-up value). A stuck,
    // floating or unpowered MISO can't echo the value. Shadow 0x1F stores only
    // bits 24:0; setSampleCount() below rewrites N anyway.
    static constexpr uint32_t SHADOW_BITS        = 0x01FFFFFFu;
    static constexpr uint32_t SAMPLE_COUNT_BITS  = 0x00FFC000u;
    static constexpr uint32_t PROBE_SAMPLE_COUNT = 0x00554000u;  // N = 0x155
    const uint32_t eepromConfig  = acs_.readReg(0x0F) & SHADOW_BITS;
    const uint32_t probeWritten  = (eepromConfig & ~SAMPLE_COUNT_BITS) | PROBE_SAMPLE_COUNT;
    acs_.enableWriteAccess();
    acs_.writeReg(0x1F, probeWritten);
    const uint32_t probeReadBack = acs_.readReg(0x1F);
    acs_.writeReg(0x1F, eepromConfig);
    const bool connected = (probeReadBack & SHADOW_BITS) == probeWritten;

    // The re-probe repeats every AMPLIFIER_ACS_REPROBE_INTERVAL_MS, so log the
    // result only the first time and when the state or the failing words change.
    static StateChangeMonitor sProbeState;
    static bool     sProbeLogged        = false;
    static uint32_t sLoggedEepromConfig = 0;
    static uint32_t sLoggedReadBack     = 0;
    const bool stateChanged = sProbeState.update(connected, tick::nowMs()) != StateChangeMonitor::Event::None;
    const bool wordsChanged = eepromConfig != sLoggedEepromConfig || probeReadBack != sLoggedReadBack;
    const bool logProbe     = !sProbeLogged || stateChanged || (!connected && wordsChanged);
    if (logProbe) {
        sProbeLogged        = true;
        sLoggedEepromConfig = eepromConfig;
        sLoggedReadBack     = probeReadBack;
        _Log.printf("ACS37800 probe: 0x0F = 0x%08X, 0x1F wrote 0x%08X, read 0x%08X (%s)\n",
                    static_cast<unsigned>(eepromConfig), static_cast<unsigned>(probeWritten),
                    static_cast<unsigned>(probeReadBack), connected ? "connected" : "hardware error");
    }

    if (!connected) {
        if (logProbe) {
            const char* hint = probeReadBack == 0xFFFFFFFFu
                                   ? "isolated side unpowered? check U17 EN and ISO_5V"
                                   : "no write-back, check U18 / U17";
            ESP_LOGE(TAG, "ACS37800 hardware error (%s): power monitor disabled", hint);
        }
        sAcsAvailable = false;
        return module::MODULE_INIT_SUCCESS;  // non-fatal: DAC and DDS still run
    }

    acs_.setBoardParameters(ACS37800_CURRENT_RANGE_A, ACS37800_RISO_OHMS, ACS37800_RSENSE_OHMS);
    acs_.setSampleCount(0);

    sAcsAvailable = true;
    ESP_LOGI(TAG, "ACS37800 SPI power monitor initialised (CS=GPIO%d)", ACS37800_CS);
    return module::MODULE_INIT_SUCCESS;
}

module::InitStatus initRelay() {
    ESP_LOGI(TAG, "Initialising amplifier relay (GPIO %d)", AMPLIFIER_RELAY_PIN);

    pinMode(AMPLIFIER_RELAY_PIN, OUTPUT);
    digitalWrite(AMPLIFIER_RELAY_PIN, LOW);
    sRelayState = OFF;

    ESP_LOGI(TAG, "Amplifier relay initialised - relay OFF");
    return module::MODULE_INIT_SUCCESS;
}

module::InitStatus initPowerGood() {
    // GPIO43 is U0TXD: INPUT hands the pad over from the UART to the GPIO
    // matrix (the console is native USB CDC, so UART0 is otherwise unused).
    pinMode(PG_15V_N_PIN, INPUT);
    const bool good = readPowerGoodPin();
    sPowerGood.begin(good, tick::nowMs());
    _Log.printf("+/-15 V power good: %s (PG_15V_N %s)\n",
                good ? "yes" : "NO, AMP_REM blocked", good ? "low" : "high");
    return module::MODULE_INIT_SUCCESS;
}

bool isPowerGood() {
    return sPowerGood.isGood();
}

bool railFlags(RailFlags& flags) {
    flags = sRailFlags;
    return sRailFlagsValid;
}

bool checkDependencies() {
    return true;
}

// ---------------------------------------------------------------------------
// Relay control
// ---------------------------------------------------------------------------

void setRelayState(bool on) {
    setRelay(on);
}

bool getRelayState() {
    return sRelayState;
}

bool isEnabled() {
    return enabled_ && (waveformMode_ != MD_AD9833::MODE_OFF);
}

void setFrequency(float frequencyHz) {
    ESP_LOGD(TAG, "Setting AD9833 frequency to %u Hz",
                  static_cast<unsigned>(frequencyHz));
    frequency_ = frequencyHz;
    ad9833_.setFrequency(MD_AD9833::CHAN_0, frequencyHz);
    hardware::idleSpiClockLow();  // AD9833 is mode 2; see hardware.h
    // Reset the tracker so the new frequency has time to stabilise before
    // the warning timer starts.
    if (freqTracker_) freqTracker_->reset();
}

float getFrequency() {
    return frequency_;
}

void enable() {
    ESP_LOGD(TAG, "Enabling AD9833");
    ad9833_.setMode(MD_AD9833::MODE_SINE);
    hardware::idleSpiClockLow();
    waveformMode_ = MD_AD9833::MODE_SINE;
    enabled_ = true;
    freqTracker_.emplace(TrackingMonitor<float>::Config{
        /* hysteresis     */ AMPLIFIER_FREQ_TRACK_HYSTERESIS_HZ,
        /* fullScale      */ AMPLIFIER_FREQ_TRACK_FULL_SCALE_HZ,
        /* warningDelayMs */ AMPLIFIER_FREQ_TRACK_WARNING_MS,
        /* faultDelayMs   */ AMPLIFIER_FREQ_TRACK_FAULT_MS,
        /* tag            */ "amplifier",
        /* label          */ "frequency",
    });
    voltTracker_.emplace(TrackingMonitor<float>::Config{
        /* hysteresis     */ AMPLIFIER_VOLT_TRACK_HYSTERESIS_V,
        /* fullScale      */ AMPLIFIER_VOLT_TRACK_FULL_SCALE_V,
        /* warningDelayMs */ AMPLIFIER_VOLT_TRACK_WARNING_MS,
        /* faultDelayMs   */ AMPLIFIER_VOLT_TRACK_FAULT_MS,
        /* tag            */ "amplifier",
        /* label          */ "voltage",
    });
}

void disable() {
    ESP_LOGD(TAG, "Disabling AD9833");
    ad9833_.setMode(MD_AD9833::MODE_OFF);
    hardware::idleSpiClockLow();
    waveformMode_ = MD_AD9833::MODE_OFF;
    enabled_ = false;
    freqTracker_.reset();
    voltTracker_.reset();
}

void initCoarseCooldown() {
    ESP_LOGD(TAG, "Initializing coarse cooldown");
    _Log.println(F("Initializing coarse cooldown"));
    rampTo(5.0f / static_cast<float>(AMPLIFIER_RESOLUTION), AMPLIFIER_RAMP_RATE_MEDIUM);
}

void initFineCooldown() {
    ESP_LOGD(TAG, "Initializing fine cooldown");
    _Log.println(F("Initializing fine cooldown"));
    rampTo(10.0f / static_cast<float>(AMPLIFIER_RESOLUTION), AMPLIFIER_RAMP_RATE_SLOW);
}

// ---------------------------------------------------------------------------
// Amplitude control
// ---------------------------------------------------------------------------

/**
 * Clamp a fraction to [0.0, 1.0] and convert to a 16-bit DAC value.
 */
static uint16_t fractionToDac(float fraction) {
    if (fraction < 0.0f) fraction = 0.0f;
    if (fraction > 1.0f) fraction = 1.0f;
    return static_cast<uint16_t>(fraction * static_cast<float>(AMPLIFIER_RESOLUTION));
}

void rampTo(float fraction, uint16_t rampRate) {
    const uint16_t dacTarget = fractionToDac(fraction);
    const int32_t diff = static_cast<int32_t>(dacTarget) - static_cast<int32_t>(dacCurrent_);
    if (diff >= -DAC_DEADBAND_COUNTS && diff <= DAC_DEADBAND_COUNTS) return;
    dacRampInternal(dacTarget, rampRate);
}

void hardStop() {
    dacCurrent_ = UINT16_MAX;   // invalidate cache so dacWrite() cannot short-circuit
    setOutput(0.0f);
}

void rampTowardShutdown() {
    if (dacCurrent_ == 0u) return;
    // DAC counts per LOOP_INTERVAL_MS tick, rounded up, at least 1
    static constexpr uint32_t STEP_COUNTS =
        (static_cast<uint32_t>(AMPLIFIER_RESOLUTION) * LOOP_INTERVAL_MS +
         AMPLIFIER_SHUTDOWN_RAMP_MS - 1u) / AMPLIFIER_SHUTDOWN_RAMP_MS;
    dacRampInternal(0u, static_cast<uint16_t>(
        STEP_COUNTS > AMPLIFIER_RESOLUTION ? AMPLIFIER_RESOLUTION : (STEP_COUNTS == 0u ? 1u : STEP_COUNTS)));
}

void setOutput(float fraction) {
    const uint16_t dacTarget = fractionToDac(fraction);
    const float rmsV = fraction * AMPLIFIER_MAX_VOLTAGE_VAC;
    ESP_LOGD(TAG, "setOutput(%.3f) → %.1fV RMS (DAC %u)", fraction, rmsV, dacTarget);
    _Log.printf("Setting output to %.1f%% (%.1fV RMS, DAC %u)\n",
                fraction * 100.0f, rmsV, dacTarget);
    dacWrite(dacTarget);
}

uint16_t getDacCurrent() {
    return dacCurrent_;
}

float getCommandedVoltage() {
    return static_cast<float>(dacCurrent_) / static_cast<float>(AMPLIFIER_RESOLUTION)
           * AMPLIFIER_MAX_VOLTAGE_VAC;
}

void setVoutOverride(float fraction) {
    if (!voutOverrideActive_) {
        dacBeforeOverride_ = dacCurrent_;
    }
    voutOverrideActive_ = true;
    voutOverride_       = fraction;
}

void clearVoutOverride() {
    voutOverrideActive_ = false;
}

void releaseVoutOverride() {
    if (!voutOverrideActive_) return;
    voutOverrideActive_ = false;
    setOutput(static_cast<float>(dacBeforeOverride_) / static_cast<float>(AMPLIFIER_RESOLUTION));
}

bool hasVoutOverride() {
    return voutOverrideActive_;
}

float getVoutOverride() {
    return voutOverride_;
}

/// Feeds the latest readings to the back-EMF detector and latches a trip.
static void updateBackEmf() {
    const back_emf::Reading reading{lastRmsVoltage_, lastRmsCurrent_, lastActivePowerW_,
                                    acs_.currentLagging};
    const float frequencyHz = frequency_ > 0.0f ? frequency_
                                                : static_cast<float>(AMPLIFIER_FREQ_HZ);
    const float backEmfV = back_emf::estimateVrms(reading, sMotorCoil, frequencyHz,
                                                  BACK_EMF_MIN_CURRENT_A);
    const float impedanceOhm = isfinite(backEmfV) ? lastRmsVoltage_ / lastRmsCurrent_ : NAN;

    const back_emf::Trip trip = sBackEmfDetector.update(backEmfV, impedanceOhm, tick::nowMs());
    if (trip == back_emf::Trip::None) {
        return;
    }
    sElectricalOverstroke = true;
    _Log.printf("OVERSTROKE(ELEC) %s: back-EMF %.1f V (limit %.1f V), impedance %.2f ohm (baseline %.2f)\n",
                back_emf::tripName(trip), sBackEmfDetector.smoothedVrms(),
                sBackEmfDetector.effectiveLimitVrms(), sBackEmfDetector.smoothedImpedanceOhm(),
                sBackEmfDetector.baselineImpedanceOhm());
}

// ---------------------------------------------------------------------------
// Service -- reads ACS37800; must be called every main-loop tick
// ---------------------------------------------------------------------------

module::ServiceStatus service() {
    if (Module::getInitStatus() != module::MODULE_INIT_SUCCESS) {
        return module::MODULE_SERVICE_SKIPPED;
    }

    pollPowerGood();
    pollRailFlags();

    // -- DEBUG: dump raw ACS37800 register contents periodically -------------
    // Runs regardless of sAcsAvailable so we can see what SPI reads return
    // even when the init probe failed.  Remove once SPI is confirmed working.
#if AMPLIFIER_ACS_RAW_LOG_ENABLED
    {
        static constexpr uint32_t ACS_RAW_LOG_INTERVAL_MS = 1e4;
        static uint32_t lastAcsRawLogMs = 0;
        const uint32_t now = tick::nowMs();
        if (static_cast<uint32_t>(now - lastAcsRawLogMs) >= ACS_RAW_LOG_INTERVAL_MS) {
            lastAcsRawLogMs = now;
            const uint32_t reg0F = acs_.readReg(0x0F);  // EEPROM config
            const uint32_t reg1F = acs_.readReg(0x1F);  // shadow config (probed at init)
            const uint32_t reg20 = acs_.readReg(0x20);  // RMS V/I codes
            const uint32_t reg2A = acs_.readReg(0x2A);  // instantaneous V/I codes
            _Log.printf("ACS raw: 0x0F=0x%08X 0x1F=0x%08X 0x20=0x%08X (vrms=%u irms=%u) 0x2A=0x%08X (v=%d i=%d) [avail=%d]\n",
                        static_cast<unsigned>(reg0F), static_cast<unsigned>(reg1F),
                        static_cast<unsigned>(reg20),
                        static_cast<unsigned>(static_cast<uint16_t>(reg20)),
                        static_cast<unsigned>(static_cast<uint16_t>(reg20 >> 16)),
                        static_cast<unsigned>(reg2A),
                        static_cast<int>(static_cast<int16_t>(reg2A)),
                        static_cast<int>(static_cast<int16_t>(reg2A >> 16)),
                        sAcsAvailable ? 1 : 0);
            // Same read with a weak pull on MISO: a result that follows the pull
            // means nothing drives SPI_MISO during an ACS frame (U42 closed).
            const gpio_num_t misoPin = static_cast<gpio_num_t>(SPI_MISO);
            gpio_set_pull_mode(misoPin, GPIO_PULLUP_ONLY);
            const uint32_t pulledUp = acs_.readReg(0x0F);
            gpio_set_pull_mode(misoPin, GPIO_PULLDOWN_ONLY);
            const uint32_t pulledDown = acs_.readReg(0x0F);
            gpio_set_pull_mode(misoPin, GPIO_FLOATING);
            _Log.printf("ACS MISO check: 0x0F=0x%08X with pull-up, 0x%08X with pull-down\n",
                        static_cast<unsigned>(pulledUp), static_cast<unsigned>(pulledDown));
        }
    }
#endif

    // Chip absent or offline: look for it again every so often, so restoring
    // its isolated supply brings the readings back without a reinit.
    if (!sAcsAvailable) {
        static uint32_t lastAcsProbeMs = 0;
        const uint32_t probeNowMs = tick::nowMs();
        if (static_cast<uint32_t>(probeNowMs - lastAcsProbeMs) >= AMPLIFIER_ACS_REPROBE_INTERVAL_MS) {
            lastAcsProbeMs = probeNowMs;
            // Only run the full (logging) probe once the bus stops idling high.
            if (!acs37800::isBusIdleWord(acs_.readReg(0x20))) {
                initAcs();
            }
        }
    }
    if (!sAcsAvailable) {
        lastRmsVoltage_     = NAN;
        lastRmsCurrent_     = NAN;
        lastApparentPowerW_ = NAN;
        lastActivePowerW_   = NAN;
        lastPowerFactor_    = NAN;
        sBackEmfDetector.reset();
        lastFrequency_      = imu::getFrequency();
        return module::MODULE_SERVICE_OK;
    }

    acs_.readRMSVoltageAndCurrent();

    // An all-ones word means the chip lost its isolated supply (U17) or MISO
    // is floating.  Stop using it until the re-probe above finds it again.
    if (acs37800::isBusIdleWord(acs_.rmsRegisterRaw)) {
        ESP_LOGW(TAG, "ACS37800 read 0xFFFFFFFF (unpowered? check U17 EN and ISO_5V): power monitor disabled");
        _Log.println(F("ACS37800 not responding: power monitor disabled"));
        sAcsAvailable = false;
        lastRmsVoltage_     = NAN;
        lastRmsCurrent_     = NAN;
        lastApparentPowerW_ = NAN;
        lastActivePowerW_   = NAN;
        lastPowerFactor_    = NAN;
        sBackEmfDetector.reset();
        lastFrequency_      = NAN;
        return module::MODULE_SERVICE_ERROR;
    }

    lastRmsVoltage_     = static_cast<float>(acs_.rmsVoltageMillivolts) / 1000.0f;
    lastRmsCurrent_     = static_cast<float>(acs_.rmsCurrentMilliamps)  / 1000.0f;
    lastApparentPowerW_ = static_cast<float>(acs_.readApparentPowerMilliwatts()) / 1000.0f;
    // At idle the chip's power factor is a ratio of noise: report none.
    lastPowerFactor_    = lastRmsCurrent_ >= POWER_FACTOR_MIN_CURRENT_A ? acs_.powerFactor : NAN;
    lastActivePowerW_   = static_cast<float>(acs_.readActivePowerMilliwatts()) / 1000.0f;
    updateBackEmf();
    lastFrequency_  = imu::getFrequency();

    // Frequency tracker: only advance when active and the IMU has a valid FFT
    // result. Skip (don't reset) on NAN — the timer simply doesn't accumulate
    // during data gaps, so no false warnings build up.
    if (freqTracker_ && isfinite(lastFrequency_)) {
        freqTracker_->update(frequency_, lastFrequency_);
    }

    // Voltage tracker: unconditional when active — the tracker only exists
    // while the amplifier is enabled (created in enable(), destroyed in disable()).
    if (voltTracker_) {
        voltTracker_->update(targetVoltageV_, lastRmsVoltage_);
    }

    return module::MODULE_SERVICE_OK;
}

// ---------------------------------------------------------------------------
// ACS37800 getters
// ---------------------------------------------------------------------------

float getLastRmsVoltage()       { return lastRmsVoltage_; }
float getLastRmsCurrent()       { return lastRmsCurrent_; }
float getApparentPowerWatts()   { return lastApparentPowerW_; }
float getActivePowerWatts()     { return lastActivePowerW_; }
float getPowerFactor()          { return lastPowerFactor_; }
float getBackEmfVrms()          { return sBackEmfDetector.smoothedVrms(); }
bool  hasElectricalOverstroke() { return sElectricalOverstroke; }
void  clearElectricalOverstroke() { sElectricalOverstroke = false; }
void  setBackEmfTestLimitVrms(float limitVrms) { sBackEmfDetector.setTestLimitVrms(limitVrms); }
float getBackEmfLimitVrms()     { return sBackEmfDetector.effectiveLimitVrms(); }
float getOutputRmsVoltage()     { return lastRmsVoltage_; }
float getOutputRmsCurrent()     { return lastRmsCurrent_; }

// ---------------------------------------------------------------------------
// Output validation
// ---------------------------------------------------------------------------

bool verifyFrequency(float toleranceHz) {
    const float measured = imu::getFrequency();
    if (!isfinite(measured)) return false;
    return fabsf(measured - frequency_) <= toleranceHz;
}

bool checkOutput(float tolerance) {
    // @todo Verify lastRmsVoltage_ is within tolerance of programmed set-point.
    (void)tolerance;
    return verifyFrequency();
}

// ---------------------------------------------------------------------------
// Setpoint tracking
// ---------------------------------------------------------------------------

void setTargetVoltage(float volts) {
    if (voltTracker_ && fabsf(volts - targetVoltageV_) > AMPLIFIER_VOLT_TRACK_HYSTERESIS_V) {
        voltTracker_->reset();
    }
    targetVoltageV_ = volts;
}

float getFrequencyScore() {
    return freqTracker_ ? freqTracker_->getScore() : 1.0f;
}

TrackingMonitor<float>::State getFrequencyTrackingState() {
    return freqTracker_ ? freqTracker_->getState() : TrackingMonitor<float>::State::IN_RANGE;
}

float getVoltageScore() {
    return voltTracker_ ? voltTracker_->getScore() : 1.0f;
}

TrackingMonitor<float>::State getVoltageTrackingState() {
    return voltTracker_ ? voltTracker_->getState() : TrackingMonitor<float>::State::IN_RANGE;
}

} // namespace amplifier
