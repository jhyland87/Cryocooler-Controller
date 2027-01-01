/**
 * @file imu.cpp
 * @brief LSM6DSOX IMU implementation (via Adafruit LSM6DS library — FIFO mode).
 *
 * Reads 6-DOF IMU data from the hardware FIFO, applies offset calibration
 * and a first-order low-pass filter, computes roll/pitch/yaw orientation,
 * and exposes motion/overstroke detection via hasOverstroke().
 *
 * FIFO mode:
 *   The accelerometer runs at 3333 Hz so the on-chip tap detector sees the
 *   piston-impact band (up to ~1.67 kHz); the gyroscope runs at 833 Hz.  The
 *   FIFO batches both at 833 Hz in continuous mode, and service() drains it
 *   each tick, processing all available samples.
 *
 * Frequency detection:
 *   Z-axis accelerometer samples are accumulated from the FIFO into an FFT
 *   buffer.  When FFT_N samples have been collected and FFT_INTERVAL_MS has
 *   elapsed, an FFT with Hann windowing and quadratic peak interpolation is
 *   run.  This is entirely non-blocking — no busy-wait collection loop.
 *
 * Calibration:
 *   performCalibration() is called once from init().  It reads
 *   ACCEL_CAL_SAMPLES accelerometer and gyroscope samples from the FIFO,
 *   computes mean offsets (gravity vector for accel, bias for gyro).
 *   Blocking at setup()-time is acceptable.
 */

#include <Adafruit_LSM6DSOX.h>
#include <arduinoFFT.h>
#include <driver/gpio.h>
#include <math.h>
#include <SPI.h>
#include "imu.h"
#include "config.h"
#include "hardware.h"
#include "pin_config.h"
#include "logger.h"
#include "spi_device.h"
#include "windowed_rms.h"

namespace imu {

// ---------------------------------------------------------------------------
// Tuning constants
// ---------------------------------------------------------------------------

static constexpr float    ACCEL_THRESHOLD_MPS2 = 2.0f;   // m/s² deviation from 9.81 to flag motion
static constexpr uint32_t MOTION_TIMEOUT_MS    = 2000u;  // clear motion flag after this ms of stillness
static constexpr uint16_t ACCEL_CAL_SAMPLES    = 1000u;  // number of valid samples for calibration
static constexpr float    FILTER_ALPHA         = 0.1f;   // low-pass filter coefficient (0–1)
static constexpr uint16_t VIB_RMS_WINDOW_SAMPLES = 167u; // about 200 ms at the 833 Hz FIFO rate

// Raw-to-engineering-unit scale factors for the configured ranges.
// 8 g accel: sensitivity = 0.244 mg/LSB → 0.000244 g/LSB
// 500 dps gyro: sensitivity = 17.50 mdps/LSB
static constexpr float ACCEL_SCALE_MPS2 = 0.000244f * 9.80665f;  // raw int16 → m/s²
static constexpr float ACCEL_SCALE_G    = 0.000244f;              // raw int16 → g

// ---------------------------------------------------------------------------
// LSM6DSOX serial-interface configuration (DS12814 Rev 4)
// ---------------------------------------------------------------------------
static constexpr uint8_t REG_CTRL4_C         = 0x13;  // Table 21: reset value 0x00
static constexpr uint8_t CTRL4_C_I2C_DISABLE = 0x04;  // §9.18 Table 58: I2C_disable = bit 2

// ---------------------------------------------------------------------------
// LSM6DSOX tap (overstroke) detection registers & tuning
// ---------------------------------------------------------------------------
// Register addresses not already defined in the Adafruit header.
static constexpr uint8_t REG_TAP_CFG0   = 0x56;  // Tap enable, LIR, INT_CLR_ON_READ
static constexpr uint8_t REG_TAP_CFG1   = 0x57;  // Tap priority, threshold X
// 0x58 = LSM6DS_TAP_CFG (library defines it as TAP_CFG2 in datasheet)
static constexpr uint8_t REG_TAP_THS_6D = 0x59;  // Threshold Z, 6D config
static constexpr uint8_t REG_INT_DUR2   = 0x5A;  // DUR / QUIET / SHOCK timing
static constexpr uint8_t REG_TAP_SRC    = 0x1C;  // Tap source (axis, single/double)
static constexpr uint8_t REG_MD2_CFG    = 0x5F;  // Functions routing on INT2

// Tap threshold — each LSB = FS_XL / 32.  At 8 g: 1 step = 0.25 g.
// Start at 2 g (8 × 0.25 g); tune based on observed overstroke amplitude.
static constexpr uint8_t TAP_THS_STEPS  = 8u;

// SHOCK: max tap duration [1:0], LSB = 8 / ODR_XL; QUIET: dead time after a
// tap [1:0], LSB = 4 / ODR_XL (DS12814 Rev 4, INT_DUR2).  Both fields are 2
// bits, so at 3333 Hz the longest windows are 7.2 ms and 3.6 ms.
static constexpr uint8_t TAP_SHOCK      = 0x03;  // 3 × 2.4 ms = 7.2 ms
static constexpr uint8_t TAP_QUIET      = 0x03;  // 3 × 1.2 ms = 3.6 ms

// How long to hold the overstroke flag after a tap event (ms).
static constexpr uint32_t OVERSTROKE_HOLD_MS = 500u;

// Wake-up threshold — each LSB = FS_XL / 64.  At 8 g: 1 step = 0.125 g.
// Start at 3 g (24 × 0.125 g); intentionally higher than tap to compare rates.
static constexpr uint8_t WAKEUP_THS_STEPS = 24u;

// ---------------------------------------------------------------------------
// Module state
// ---------------------------------------------------------------------------

static Adafruit_LSM6DSOX sensor;
static const SpiDevice sImuDevice(LSM6DSOX_CS,
                                  SPISettings(LSM6DSOX_SPI_FREQUENCY_HZ, MSBFIRST, SPI_MODE0));

/// Set true by init() only when sensor.begin_SPI() confirms the LSM6DSOX is
/// present and responding.  Guards service() and calculateFrequency() so
/// they silently skip when the hardware is absent.
static bool sImuAvailable = false;

// Calibration offsets — accel in m/s² (gravity preserved), gyro in raw int16
static float accelOffsetX_ = 0.0f, accelOffsetY_ = 0.0f, accelOffsetZ_ = 0.0f;
static float gyroBiasX_    = 0.0f, gyroBiasY_    = 0.0f, gyroBiasZ_    = 0.0f;

// Low-pass filter state
static float filtAccelX_ = 0.0f, filtAccelY_ = 0.0f, filtAccelZ_ = 0.0f;

// Per-axis vibration: RMS of each sample's deviation from the low-pass value
static WindowedRms vibRmsX_(VIB_RMS_WINDOW_SAMPLES);
static WindowedRms vibRmsY_(VIB_RMS_WINDOW_SAMPLES);
static WindowedRms vibRmsZ_(VIB_RMS_WINDOW_SAMPLES);

// Latest processed readings — updated each service() call
static float roll_     = 0.0f;
static float pitch_    = 0.0f;
static float yaw_      = 0.0f;
static float accelMag_ = 0.0f;
static float imuTemp_         = NAN;   // no reading until the sensor reports one
static bool  imuTempPlausible_ = false;
static float frequency_ = 0.0f;
// Software motion detection (accel-magnitude based)
static bool     motionDetected_ = false;
static uint32_t lastMotionMs_   = 0u;

// Hardware tap (overstroke) detection — driven by INT1 ISR
static volatile bool overstrokeISR_      = false;   // set in ISR, cleared in service()
static bool          overstrokeDetected_ = false;
static uint32_t      lastOverstrokeMs_   = 0u;
static uint32_t      overstrokeCount_    = 0u;

// Hardware wake-up (overstroke) detection — driven by INT2 ISR
static volatile bool wakeupISR_      = false;
static uint32_t      wakeupCount_    = 0u;

// Temperature is read from output registers (not FIFO) at a lower cadence.
static uint32_t lastTempMs_ = 0u;
static constexpr uint32_t TEMP_READ_INTERVAL_MS = 1000u;

static LogStream _Log = Log.createChildLogger("imu");
// ---------------------------------------------------------------------------
// FFT frequency detection state
// ---------------------------------------------------------------------------

// Number of samples per FFT window.
static constexpr uint16_t FFT_N            = 256u;
// Effective sampling rate — matches the FIFO batch rate.
static constexpr float    FFT_FS_HZ        = 833.0f;
// Search band for the peak bin (Hz).
static constexpr float    FFT_SEARCH_MIN   = 45.0f;
static constexpr float    FFT_SEARCH_MAX   = 75.0f;
// Minimum vibration amplitude (g) required to trust the result.
static constexpr float    FFT_AMP_ON_G     = 0.015f;
// Minimum peak-to-noise-floor ratio required to trust the result.
static constexpr float    FFT_MIN_SNR      = 5.0f;
// IIR smoothing weight applied to accepted measurements (0 < alpha <= 1).
static constexpr float    FFT_FREQ_ALPHA   = 0.15f;
// Minimum interval between FFT runs (ms).
static constexpr uint32_t FFT_INTERVAL_MS  = 1000u;

static float fftVReal_[FFT_N];
static float fftVImag_[FFT_N];
static float fftZBuf_[FFT_N];
// ArduinoFFT v2 — template on sample type.
static ArduinoFFT<float> fft_(fftVReal_, fftVImag_, FFT_N, FFT_FS_HZ);

static float    fftFiltered_ = NAN;   // IIR-smoothed frequency estimate
static uint32_t lastFftMs_   = 0u;    // millis() of last FFT run
static uint16_t fftBufIdx_   = 0u;    // accumulation index into fftZBuf_

// ---------------------------------------------------------------------------
// Raw SPI register access (bypasses Adafruit library for tap config)
// ---------------------------------------------------------------------------

/**
 * Read a single register from the LSM6DSOX over SPI.
 * LSM6DSOX SPI protocol: bit 7 of first byte = 1 for read.
 */
static uint8_t lsmReadReg(uint8_t reg) {
    SpiTransaction transaction(sImuDevice);
    transaction.transfer(reg | 0x80);     // R/W bit = 1 (read)
    return transaction.transfer(0x00);
}

/**
 * Temporary bring-up aid: reads WHO_AM_I with a weak pull on MISO. A result
 * that follows the pull means nothing is driving the line.
 */
static uint8_t readWhoAmIWithPull(gpio_pull_mode_t pull) {
    const gpio_num_t misoPin = static_cast<gpio_num_t>(SPI_MISO);
    gpio_set_pull_mode(misoPin, pull);
    const uint8_t whoAmI = lsmReadReg(LSM6DS_WHOAMI);
    gpio_set_pull_mode(misoPin, GPIO_FLOATING);
    return whoAmI;
}

/**
 * Write a single register on the LSM6DSOX over SPI.
 * LSM6DSOX SPI protocol: bit 7 of first byte = 0 for write.
 */
static void lsmWriteReg(uint8_t reg, uint8_t val) {
    SpiTransaction transaction(sImuDevice);
    transaction.transfer(reg & 0x7F);     // R/W bit = 0 (write)
    transaction.transfer(val);
}

/**
 * Disable the LSM6DSOX I²C block (DS12814 §5.1.1, I2C_disable in CTRL4_C) so
 * it ignores traffic for the other devices on the shared SCK/MOSI lines while
 * its CS is high.  Read-modify-write keeps the other CTRL4_C bits; SPI stays
 * 4-wire (CTRL3_C SIM is not touched).  Call after begin_SPI(), whose software
 * reset clears the bit.
 */
static void disableI2cInterface() {
    const uint8_t ctrl4 = lsmReadReg(REG_CTRL4_C);
    lsmWriteReg(REG_CTRL4_C, ctrl4 | CTRL4_C_I2C_DISABLE);

    const uint8_t readBack = lsmReadReg(REG_CTRL4_C);
    if ((readBack & CTRL4_C_I2C_DISABLE) == 0u) {
        _Log.printf("I2C_disable did not stick - CTRL4_C=0x%02X\n", readBack);
        return;
    }
    _Log.printf("I2C interface disabled - CTRL4_C=0x%02X\n", readBack);
}

// ---------------------------------------------------------------------------
// INT1 ISR — hardware tap (overstroke) detection
// ---------------------------------------------------------------------------

static void IRAM_ATTR overstrokeISR() {
    overstrokeISR_ = true;
}

/**
 * Configure the LSM6DSOX single-tap interrupt on INT1 for overstroke
 * detection.  Tap detection uses the sensor's internal bandpass filter,
 * which naturally rejects the steady 60 Hz motor oscillation and fires
 * only on sharp acceleration spikes (piston striking the cylinder wall).
 *
 * Call after sensor ranges and ODR are configured but before FIFO starts
 * delivering data.
 */
static void configureTapDetection() {
    // TAP_CFG0 (0x56)
    //   bit 6: INT_CLR_ON_READ = 1  (clear latched INT on source-register read)
    //   bit 3: TAP_X_EN        = 1
    //   bit 2: TAP_Y_EN        = 1
    //   bit 1: TAP_Z_EN        = 1
    //   bit 0: LIR             = 1  (latched interrupt — stays high until read)
    lsmWriteReg(REG_TAP_CFG0, 0x4F);

    // TAP_CFG1 (0x57): tap priority = default (ZYX), threshold X
    lsmWriteReg(REG_TAP_CFG1, TAP_THS_STEPS & 0x1F);

    // TAP_CFG2 / LSM6DS_TAP_CFG (0x58)
    //   bit 7: INTERRUPTS_ENABLE = 1  (global interrupt gate — MUST be set)
    //   bits [4:0]: TAP_THS_Y
    lsmWriteReg(LSM6DS_TAP_CFG, 0x80 | (TAP_THS_STEPS & 0x1F));

    // TAP_THS_6D (0x59): threshold Z (bits [4:0]), D4D and 6D bits left at 0
    lsmWriteReg(REG_TAP_THS_6D, TAP_THS_STEPS & 0x1F);

    // INT_DUR2 (0x5A): [DUR(3:0) | QUIET(1:0) | SHOCK(1:0)]
    //   DUR = 0 (single-tap only, no double-tap window)
    lsmWriteReg(REG_INT_DUR2, (TAP_QUIET << 2) | TAP_SHOCK);

    // WAKE_UP_THS (0x5B): bit 7 = SINGLE_DOUBLE_TAP → 0 for single-tap only.
    //   Preserve lower bits (wake-up threshold) in case they were set.
    uint8_t wkths = lsmReadReg(LSM6DS_WAKEUP_THS);
    lsmWriteReg(LSM6DS_WAKEUP_THS, wkths & 0x7F);

    // MD1_CFG (0x5E): route SINGLE_TAP to INT1 (bit 6).
    //   Preserve other routing bits.
    uint8_t md1 = lsmReadReg(LSM6DS_MD1_CFG);
    lsmWriteReg(LSM6DS_MD1_CFG, md1 | 0x40);

    // Attach ESP32 GPIO interrupt on the rising edge of INT1.
    pinMode(LSM6DSOX_INT1_PIN, INPUT_PULLDOWN);
    attachInterrupt(digitalPinToInterrupt(LSM6DSOX_INT1_PIN), overstrokeISR, RISING);

    // Drain any pending tap status so the latch starts clean.
    (void)lsmReadReg(REG_TAP_SRC);

    _Log.println("Tap (overstroke) interrupt configured on INT1 → GPIO" +
                 String(LSM6DSOX_INT1_PIN) + "  threshold=" +
                 String(TAP_THS_STEPS * 0.25f, 2) + " g");
}

// ---------------------------------------------------------------------------
// INT2 ISR — hardware wake-up (overstroke) detection
// ---------------------------------------------------------------------------

static void IRAM_ATTR wakeupISR() {
    wakeupISR_ = true;
}

/**
 * Configure the LSM6DSOX wake-up interrupt on INT2 for overstroke
 * comparison testing.  Wake-up uses the slope (derivative) filter with
 * a configurable threshold — a simpler detector than tap, useful for
 * comparing false-positive rates at a higher threshold.
 */
static void configureWakeupDetection() {
    // WAKE_UP_THS (0x5B):
    //   bit 7: SINGLE_DOUBLE_TAP — already 0 from configureTapDetection()
    //   bit 6: USR_OFF_ON_WU = 0
    //   bits [5:0]: WK_THS
    //   Read-modify-write to preserve bit 7 (tap config).
    uint8_t wkths = lsmReadReg(LSM6DS_WAKEUP_THS);
    lsmWriteReg(LSM6DS_WAKEUP_THS, (wkths & 0xC0) | (WAKEUP_THS_STEPS & 0x3F));

    // WAKE_UP_DUR (0x5C):
    //   bits [6:5]: WAKE_DUR = 0 (single sample above threshold triggers)
    //   bit  4:     WAKE_THS_W = 0 (normal weight)
    //   Leave other bits at 0.
    lsmWriteReg(LSM6DS_WAKEUP_DUR, 0x00);

    // TAP_CFG0 (0x56): SLOPE_FDS (bit 4) = 0 → slope filter active for
    //   wake-up.  Already set by configureTapDetection(); just verify.

    // MD2_CFG (0x5F): route WAKE_UP to INT2 (bit 5).
    uint8_t md2 = lsmReadReg(REG_MD2_CFG);
    lsmWriteReg(REG_MD2_CFG, md2 | 0x20);

    // Attach ESP32 GPIO interrupt on the rising edge of INT2.
    pinMode(LSM6DSOX_INT2_PIN, INPUT_PULLDOWN);
    attachInterrupt(digitalPinToInterrupt(LSM6DSOX_INT2_PIN), wakeupISR, RISING);

    // Drain any pending wake-up status.
    (void)lsmReadReg(LSM6DS_WAKEUP_SRC);

    _Log.println("Wake-up (overstroke) interrupt configured on INT2 → GPIO" +
                 String(LSM6DSOX_INT2_PIN) + "  threshold=" +
                 String(WAKEUP_THS_STEPS * 0.125f, 2) + " g");
}

// ---------------------------------------------------------------------------
// Private helpers
// ---------------------------------------------------------------------------

/**
 * FIFO-based calibration.  Reads ACCEL_CAL_SAMPLES of accelerometer and
 * gyroscope data from the FIFO, computes mean offsets for gravity removal
 * and gyro bias.  The sensor must be stationary during this process.
 */
static void performCalibration() {
    _Log.println(F("Calibrating - keep sensor still..."));

    // Flush any stale FIFO data
    sensor.resetFIFO();
    delay(50);

    float    accelSumX = 0.0f, accelSumY = 0.0f, accelSumZ = 0.0f;
    float    gyroSumX  = 0.0f, gyroSumY  = 0.0f, gyroSumZ  = 0.0f;
    uint16_t accelCollected = 0u, gyroCollected = 0u;

    while (accelCollected < ACCEL_CAL_SAMPLES || gyroCollected < ACCEL_CAL_SAMPLES) {
        uint16_t count = sensor.getFIFOCount();
        if (count == 0) {
            delay(5);
            continue;
        }

        lsm6ds_fifo_tag_t tag;
        int16_t rx, ry, rz;

        while (sensor.readFIFOWord(tag, rx, ry, rz)) {
            if (tag == LSM6DS_FIFO_TAG_ACCEL_NC && accelCollected < ACCEL_CAL_SAMPLES) {
                accelSumX += static_cast<float>(rx) * ACCEL_SCALE_MPS2;
                accelSumY += static_cast<float>(ry) * ACCEL_SCALE_MPS2;
                accelSumZ += static_cast<float>(rz) * ACCEL_SCALE_MPS2;
                ++accelCollected;
            } else if (tag == LSM6DS_FIFO_TAG_GYRO_NC && gyroCollected < ACCEL_CAL_SAMPLES) {
                gyroSumX += static_cast<float>(rx);
                gyroSumY += static_cast<float>(ry);
                gyroSumZ += static_cast<float>(rz);
                ++gyroCollected;
            }
        }

        // Yield every 100 accel samples to feed the FreeRTOS task watchdog.
        if ((accelCollected % 100u) == 0u) { yield(); }
    }

    const float na = static_cast<float>(accelCollected);
    accelOffsetX_ = accelSumX / na;
    accelOffsetY_ = accelSumY / na;
    accelOffsetZ_ = (accelSumZ / na) - 9.81f;  // preserve gravity component

    const float ng = static_cast<float>(gyroCollected);
    gyroBiasX_ = gyroSumX / ng;
    gyroBiasY_ = gyroSumY / ng;
    gyroBiasZ_ = gyroSumZ / ng;

    // Seed filter state with expected stationary values so there is no ramp-up.
    filtAccelX_ = 0.0f;
    filtAccelY_ = 0.0f;
    filtAccelZ_ = 9.81f;

    _Log.println("Calibration done - accel offsets: " +
                 String(accelOffsetX_, 3) + ", " +
                 String(accelOffsetY_, 3) + ", " +
                 String(accelOffsetZ_, 3));
    _Log.println("  gyro bias (raw): " +
                 String(gyroBiasX_, 1) + ", " +
                 String(gyroBiasY_, 1) + ", " +
                 String(gyroBiasZ_, 1));

    // Flush FIFO so service() starts with fresh data.
    sensor.resetFIFO();
}

static void calculateOrientation(float ax, float ay, float az,
                                 float& roll, float& pitch, float& yaw) {
    roll  = atan2f(ay, sqrtf(ax*ax + az*az)) * 180.0f / M_PI;
    pitch = atan2f(-ax, sqrtf(ay*ay + az*az)) * 180.0f / M_PI;

    // Open-loop yaw integration from gyroscope (drifts over time).
    static float    yawInteg_  = 0.0f;
    static uint32_t lastTimeMs = 0u;

    const uint32_t now = millis();
    if (lastTimeMs > 0u) {
        const float dt = static_cast<float>(now - lastTimeMs) / 1000.0f;
        (void)dt;  // gyro yaw integration currently disabled
    }
    lastTimeMs = now;

    // Wrap to [−180, 180]
    while (yawInteg_ >  180.0f) { yawInteg_ -= 360.0f; }
    while (yawInteg_ < -180.0f) { yawInteg_ += 360.0f; }
    yaw = yawInteg_;
}

// ---------------------------------------------------------------------------
// FFT helpers (adapted from imu-fft-hz-test.cpp)
// ---------------------------------------------------------------------------

/** Hann window coefficient for sample index @p sampleIndex. */
static inline float fftHann(uint16_t sampleIndex) {
    return 0.5f * (1.0f - cosf((2.0f * static_cast<float>(M_PI) * sampleIndex)
                               / static_cast<float>(FFT_N - 1u)));
}

/** In-place selection sort; returns median of @p arr[0..len-1]. */
static float fftMedian(float* arr, uint16_t len) {
    for (uint16_t sortedCount = 0u; sortedCount < len; ++sortedCount) {
        uint16_t minIndex = sortedCount;
        for (uint16_t candidateIndex = sortedCount + 1u; candidateIndex < len; ++candidateIndex) {
            if (arr[candidateIndex] < arr[minIndex]) minIndex = candidateIndex;
        }
        const float swapValue = arr[sortedCount]; arr[sortedCount] = arr[minIndex]; arr[minIndex] = swapValue;
    }
    return arr[len / 2u];
}

struct FftResult { float freq; float snr; };

/**
 * DC-remove, Hann-window, FFT, find peak in [FFT_SEARCH_MIN, FFT_SEARCH_MAX],
 * estimate noise via median, apply quadratic interpolation for sub-bin accuracy.
 */
static FftResult fftDetect(const float* data) {
    float mean = 0.0f;
    for (uint16_t sampleIndex = 0u; sampleIndex < FFT_N; ++sampleIndex) mean += data[sampleIndex];
    mean /= static_cast<float>(FFT_N);

    for (uint16_t sampleIndex = 0u; sampleIndex < FFT_N; ++sampleIndex) {
        fftVReal_[sampleIndex] = (data[sampleIndex] - mean) * fftHann(sampleIndex);
        fftVImag_[sampleIndex] = 0.0f;
    }

    fft_.compute(FFTDirection::Forward);
    fft_.complexToMagnitude();

    const float    binHz = FFT_FS_HZ / static_cast<float>(FFT_N);
    const uint16_t kMin  = static_cast<uint16_t>(ceilf(FFT_SEARCH_MIN / binHz));
    uint16_t       kMax  = static_cast<uint16_t>(floorf(FFT_SEARCH_MAX / binHz));
    if (kMax > (FFT_N / 2u - 1u)) kMax = FFT_N / 2u - 1u;

    // Find peak bin
    uint16_t kPeak = kMin;
    float    peak  = fftVReal_[kMin];
    for (uint16_t binIndex = kMin + 1u; binIndex <= kMax; ++binIndex) {
        if (fftVReal_[binIndex] > peak) { peak = fftVReal_[binIndex]; kPeak = binIndex; }
    }

    // Noise floor via median of search-band magnitudes
    float    mags[64];
    uint16_t cnt = 0u;
    for (uint16_t binIndex = kMin; binIndex <= kMax && cnt < 64u; ++binIndex) {
        mags[cnt++] = fftVReal_[binIndex];
    }
    float noise = fftMedian(mags, cnt);
    if (noise < 1e-9f) noise = 1e-9f;

    // Coarse bin centre frequency
    float freq = static_cast<float>(kPeak) * binHz;

    // Quadratic interpolation for sub-bin precision
    if (kPeak > 1u && kPeak < FFT_N / 2u - 1u) {
        const float magnitudeBelow  = fftVReal_[kPeak - 1u];
        const float magnitudeAtPeak = fftVReal_[kPeak];
        const float magnitudeAbove  = fftVReal_[kPeak + 1u];
        const float denom           = magnitudeBelow - 2.0f * magnitudeAtPeak + magnitudeAbove;
        if (fabsf(denom) > 1e-9f) {
            freq = (static_cast<float>(kPeak) + 0.5f * (magnitudeBelow - magnitudeAbove) / denom) * binHz;
        }
    }

    return { freq, peak / noise };
}

static void checkMotion(float accelMag) {
    const float    accelDeviation = fabsf(accelMag - 9.81f);
    const uint32_t now            = millis();
    const bool     wasMoved       = motionDetected_;

    if (accelDeviation > ACCEL_THRESHOLD_MPS2) {
        motionDetected_ = true;
        lastMotionMs_   = now;
    } else if (motionDetected_ && (now - lastMotionMs_) > MOTION_TIMEOUT_MS) {
        motionDetected_ = false;
    }

    if (motionDetected_ != wasMoved) {
        _Log.printf("MOTION %s  accelMag=%.3f m/s²  deviation=%.3f\n",
                    motionDetected_ ? "START" : "END", accelMag, accelDeviation);
    }
}

/**
 * Run FFT on the accumulated fftZBuf_ samples and update the internal
 * frequency estimate with an IIR-smoothed result.
 */
static void runFft() {
    // Compute min/max for amplitude check
    float zMin =  999.0f, zMax = -999.0f;
    for (uint16_t sampleIndex = 0u; sampleIndex < FFT_N; ++sampleIndex) {
        if (fftZBuf_[sampleIndex] < zMin) zMin = fftZBuf_[sampleIndex];
        if (fftZBuf_[sampleIndex] > zMax) zMax = fftZBuf_[sampleIndex];
    }

    const float     zPeak  = (zMax - zMin) * 0.5f;
    const FftResult result = fftDetect(fftZBuf_);
    const bool      valid  = (zPeak > FFT_AMP_ON_G) && (result.snr > FFT_MIN_SNR);

    if (valid) {
        if (!isfinite(fftFiltered_)) {
            fftFiltered_ = result.freq;
        } else {
            fftFiltered_ = (1.0f - FFT_FREQ_ALPHA) * fftFiltered_
                           + FFT_FREQ_ALPHA * result.freq;
        }
        frequency_ = fftFiltered_;
    } else {
        fftFiltered_ = NAN;
        frequency_   = NAN;   // clear stale reading when vibration stops
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

/**
 * Find the LSM6DSOX and set its ranges, data rate and FIFO.
 * @return false when the sensor does not answer.
 */
static bool configureSensor() {
    if (!sensor.begin_SPI(sImuDevice.chipSelectId(), &SPI, 0, LSM6DSOX_SPI_FREQUENCY_HZ)) {
        return false;
    }
    disableI2cInterface();

    sensor.setAccelRange(LSM6DS_ACCEL_RANGE_8_G);
    // Tap runs at ODR_XL; LPF1 cuts off at ODR/2 in high-performance mode
    // (DS12814 Rev 4 §6.4.1), so 3333 Hz passes the impact band up to ~1.67 kHz.
    sensor.setAccelDataRate(LSM6DS_RATE_3_33K_HZ);
    sensor.setGyroRange(LSM6DS_GYRO_RANGE_500_DPS);
    sensor.setGyroDataRate(LSM6DS_RATE_833_HZ);

    // FIFO batches both sensors at 833 Hz (BDR is set apart from the ODR,
    // DS12814 Rev 4 Table 37), so FFT_FS_HZ and the SPI load are unchanged.
    sensor.setFIFOAccelBatchRate(LSM6DS_FIFO_RATE_833_HZ);
    sensor.setFIFOGyroBatchRate(LSM6DS_FIFO_RATE_833_HZ);
    sensor.setFIFOMode(LSM6DS_FIFO_CONTINUOUS);
    return true;
}

module::InitStatus init() {
    // Restore SPI pins after AD9833 library's begin() may have reset them.
    SPI.end();
    SPI.begin(SPI_CLK, SPI_MISO, SPI_MOSI, -1);

    if (!configureSensor()) {
        // 0x00 or 0xFF: nothing answers. Any other value: a different chip.
        _Log.printf("LSM6DSOX not found on SPI - WHO_AM_I read 0x%02X, expected 0x%02X; check the J14 cable (CS decoder Y%d)\n",
                    lsmReadReg(LSM6DS_WHOAMI), LSM6DSOX_CHIP_ID, sImuDevice.chipSelectId() - CS_ID_BASE);
        _Log.printf("MISO check: WHO_AM_I 0x%02X with pull-up, 0x%02X with pull-down\n",
                    readWhoAmIWithPull(GPIO_PULLUP_ONLY), readWhoAmIWithPull(GPIO_PULLDOWN_ONLY));
        sImuAvailable = false;
        return module::InitStatus::MODULE_INIT_SUCCESS;   // non-fatal
    }
    _Log.println(F("LSM6DSOX found on SPI - continuing"));
    sImuAvailable = true;

    performCalibration();
    configureTapDetection();
    configureWakeupDetection();
    return module::InitStatus::MODULE_INIT_SUCCESS;
}

static void clearReadings() {
    filtAccelX_      = NAN;
    filtAccelY_      = NAN;
    filtAccelZ_      = NAN;
    vibRmsX_.reset();
    vibRmsY_.reset();
    vibRmsZ_.reset();
    accelMag_        = NAN;
    imuTemp_         = NAN;
    imuTempPlausible_ = false;
    roll_            = NAN;
    pitch_           = NAN;
    yaw_             = NAN;
    frequency_       = NAN;
    fftFiltered_     = NAN;
    fftBufIdx_          = 0u;
    motionDetected_     = false;
    overstrokeDetected_ = false;
    overstrokeISR_      = false;
    wakeupISR_          = false;
}

/**
 * Looks for a missing sensor again, and checks a present one still answers.
 * A reconnected sensor is set up without the blocking calibration: it keeps
 * the offsets from the last one (zero if it was absent at boot).
 * @return true when the sensor is usable this tick.
 */
static bool checkPresence() {
    static uint32_t lastCheckMs  = 0u;
    static uint8_t  missedChecks = 0u;

    const uint32_t nowMs = millis();
    if ((nowMs - lastCheckMs) < IMU_PRESENCE_CHECK_INTERVAL_MS) {
        return sImuAvailable;
    }
    lastCheckMs = nowMs;

    const bool answering = lsmReadReg(LSM6DS_WHOAMI) == LSM6DSOX_CHIP_ID;
    if (sImuAvailable) {
        missedChecks = answering ? 0u : static_cast<uint8_t>(missedChecks + 1u);
        if (missedChecks >= IMU_PRESENCE_MISSED_CHECKS) {
            sImuAvailable = false;
            missedChecks  = 0u;
            clearReadings();
            _Log.println(F("LSM6DSOX stopped responding - check the J14 cable"));
        }
        return sImuAvailable;
    }

    if (!answering || !configureSensor()) {
        return false;
    }
    configureTapDetection();
    configureWakeupDetection();
    sImuAvailable = true;
    _Log.println(F("LSM6DSOX found on SPI - readings resumed (calibration not re-run)"));
    return true;
}

module::ServiceStatus service() {
    if (!checkPresence()) { return module::MODULE_SERVICE_SKIPPED; }

    // Drain all available FIFO samples.
    uint16_t count = sensor.getFIFOCount();
    if (count == 0) { return module::MODULE_SERVICE_OK; }

    lsm6ds_fifo_tag_t tag;
    int16_t rx, ry, rz;
    bool hadAccel = false;

    while (sensor.readFIFOWord(tag, rx, ry, rz)) {
        if (tag == LSM6DS_FIFO_TAG_ACCEL_NC) {
            // Convert raw → m/s² and apply calibration offsets.
            const float ax = (static_cast<float>(rx) * ACCEL_SCALE_MPS2) - accelOffsetX_;
            const float ay = (static_cast<float>(ry) * ACCEL_SCALE_MPS2) - accelOffsetY_;
            const float az = (static_cast<float>(rz) * ACCEL_SCALE_MPS2) - accelOffsetZ_;

            // First-order low-pass filter
            // First sample after a gap seeds the filter.
            if (!isfinite(filtAccelX_)) {
                filtAccelX_ = ax;
                filtAccelY_ = ay;
                filtAccelZ_ = az;
            }
            // The low-pass value holds gravity; what is left is vibration.
            vibRmsX_.add(ax - filtAccelX_);
            vibRmsY_.add(ay - filtAccelY_);
            vibRmsZ_.add(az - filtAccelZ_);
            filtAccelX_ = FILTER_ALPHA * ax + (1.0f - FILTER_ALPHA) * filtAccelX_;
            filtAccelY_ = FILTER_ALPHA * ay + (1.0f - FILTER_ALPHA) * filtAccelY_;
            filtAccelZ_ = FILTER_ALPHA * az + (1.0f - FILTER_ALPHA) * filtAccelZ_;

            // Magnitude from unfiltered data for spike sensitivity
            accelMag_ = sqrtf(ax*ax + ay*ay + az*az);

            // Accumulate Z-axis for FFT (raw → g; DC-removed inside fftDetect)
            if (fftBufIdx_ < FFT_N) {
                fftZBuf_[fftBufIdx_++] = static_cast<float>(rz) * ACCEL_SCALE_G;
            }

            hadAccel = true;
        }
        // Gyro samples are read (draining FIFO) but not processed further.
        // gyroBias values are available for future gyro integration.
    }

    if (hadAccel) {
        // Orientation from filtered data
        calculateOrientation(filtAccelX_, filtAccelY_, filtAccelZ_,
                             roll_, pitch_, yaw_);

        checkMotion(accelMag_);
    }

    // Read temperature from output registers (independent of FIFO) at a
    // lower cadence — temperature changes slowly and getEvent() is a full
    // SPI read of accel+gyro+temp output registers.
    {
        const uint32_t now = millis();
        if ((now - lastTempMs_) >= TEMP_READ_INTERVAL_MS) {
            lastTempMs_ = now;
            sensors_event_t accelEvt, gyroEvt, tempEvt;
            sensor.getEvent(&accelEvt, &gyroEvt, &tempEvt);
            const float tempReading = tempEvt.temperature;
            if (tempReading >= MIN_PLAUSIBLE_AMBIENT_TEMP_C && tempReading <= MAX_PLAUSIBLE_AMBIENT_TEMP_C) {
                imuTemp_          = tempReading;
                imuTempPlausible_ = true;
            } else {
                imuTempPlausible_ = false;
            }
        }
    }

    // ------------------------------------------------------------------
    // Hardware tap (overstroke) interrupt check
    // ------------------------------------------------------------------
    if (overstrokeISR_) {
        overstrokeISR_ = false;

        // Read TAP_SRC to identify the event and clear the latched interrupt.
        const uint8_t tapSrc = lsmReadReg(REG_TAP_SRC);

        if (tapSrc & 0x20) {  // bit 5 = SINGLE_TAP
            overstrokeDetected_ = true;
            lastOverstrokeMs_   = millis();
            ++overstrokeCount_;

            const char axisX = (tapSrc & 0x04) ? 'X' : '-';
            const char axisY = (tapSrc & 0x02) ? 'Y' : '-';
            const char axisZ = (tapSrc & 0x01) ? 'Z' : '-';
            _Log.printf("OVERSTROKE(TAP)  #%u  TAP_SRC=0x%02X  axes=%c%c%c  [%.2fg threshold]\n",
                        overstrokeCount_, tapSrc, axisX, axisY, axisZ,
                        TAP_THS_STEPS * 0.25f);
        }
    }

    // ------------------------------------------------------------------
    // Hardware wake-up (overstroke) interrupt check — INT2
    // ------------------------------------------------------------------
    if (wakeupISR_) {
        wakeupISR_ = false;

        // Read WAKE_UP_SRC to identify the event and clear the latched interrupt.
        const uint8_t wuSrc = lsmReadReg(LSM6DS_WAKEUP_SRC);

        if (wuSrc & 0x08) {  // bit 3 = WU_IA (wake-up event detected)
            ++wakeupCount_;

            const char axisX = (wuSrc & 0x04) ? 'X' : '-';
            const char axisY = (wuSrc & 0x02) ? 'Y' : '-';
            const char axisZ = (wuSrc & 0x01) ? 'Z' : '-';
            _Log.printf("OVERSTROKE(WAKE) #%u  WU_SRC=0x%02X  axes=%c%c%c  [%.2fg threshold]\n",
                        wakeupCount_, wuSrc, axisX, axisY, axisZ,
                        WAKEUP_THS_STEPS * 0.125f);
        }
    }

    // Auto-clear overstroke flag after the hold period so the state machine
    // sees it as a momentary edge even if clearOverstroke() isn't called.
    if (overstrokeDetected_ && (millis() - lastOverstrokeMs_) > OVERSTROKE_HOLD_MS) {
        overstrokeDetected_ = false;
    }

    // Run FFT when the accumulation buffer is full.
    if (fftBufIdx_ >= FFT_N) {
        if ((millis() - lastFftMs_) >= FFT_INTERVAL_MS) {
            lastFftMs_ = millis();
            runFft();
        }
        fftBufIdx_ = 0u;  // reset to accumulate fresh samples
    }

    return module::MODULE_SERVICE_OK;
}

float getFrequency() {
    return frequency_;
}

/**
 * Run FFT on the current accumulation buffer (if full) and return the
 * frequency estimate.  Non-blocking — samples are accumulated by service()
 * from the FIFO; this function just triggers the FFT computation.
 *
 * If the buffer is not yet full, returns the last valid frequency estimate.
 *
 * @return Detected frequency in Hz, or NAN when signal is absent / SNR is
 *         below threshold.
 */
float calculateFrequency() {
    if (!sImuAvailable) return NAN;

    // If the accumulation buffer is full, run FFT now.
    if (fftBufIdx_ >= FFT_N) {
        runFft();
        fftBufIdx_  = 0u;
        lastFftMs_  = millis();
    }

    return frequency_;
}

bool     isInitialized()      { return Module::isInitialized(); }
bool     isAvailable()        { return sImuAvailable; }
bool     isMotionDetected()   { return motionDetected_;  }
bool     hasOverstroke()      { return overstrokeDetected_;  }
void     clearOverstroke()    { overstrokeDetected_ = false; }
uint32_t getOverstrokeCount() { return overstrokeCount_; }
float getRoll()          { return roll_;            }
float getPitch()         { return pitch_;           }
float getYaw()           { return yaw_;             }
float getAccelX()        { return filtAccelX_;      }
float getAccelY()        { return filtAccelY_;      }
float getAccelZ()        { return filtAccelZ_;      }
float getAccelMag()      { return accelMag_;        }
float getVibrationRmsX() { return vibRmsX_.value(); }
float getVibrationRmsY() { return vibRmsY_.value(); }
float getVibrationRmsZ() { return vibRmsZ_.value(); }
float getTemperature()         { return imuTemp_;          }
bool  isTemperaturePlausible() { return imuTempPlausible_; }

} // namespace imu
