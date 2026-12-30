/**
 * @file touch.cpp
 * @brief TSC2046 reading, debounce, calibration and dispatch of touches.
 */

#include <SPI.h>
#include <nvs.h>

#include "display_internal.h"
#include "pin_config.h"
#include "spi_device.h"
#include "tick.h"

namespace display {

// ─── Touch (TSC2046) ──────────────────────────────────────────────────────────

// TSC2046 (SBAS265G): DIN latched on the rising DCLK edge, DOUT shifted on the
// falling edge (pin table); tCH = tCL = 200 ns and tACQ = 1.5 us (Table 6)
static const SpiDevice sTouch(TOUCH_CS_PIN, SPISettings(1e6, MSBFIRST, SPI_MODE0));

void beginTouch() { sTouch.begin(); }

// Control byte, SBAS265G Tables 3 to 5: S = 1, A2-A0 = channel, MODE = 0 (12-bit),
// SER/DFR = 0 (differential), PD1-PD0 = 00 (power down between conversions,
// PENIRQ enabled).  Channels from Table 2.
static constexpr uint8_t TOUCH_CONTROL_Y  = 0x90;   // A2-A0 = 001
static constexpr uint8_t TOUCH_CONTROL_Z1 = 0xB0;   // A2-A0 = 011
static constexpr uint8_t TOUCH_CONTROL_Z2 = 0xC0;   // A2-A0 = 100
static constexpr uint8_t TOUCH_CONTROL_X  = 0xD0;   // A2-A0 = 101
static constexpr int16_t TOUCH_FULL_SCALE = 4095;
// Z1 + (4095 - Z2) rises with pressure.  Not measured on this panel yet: raise
// it if the screen reacts without a touch, lower it if a firm touch is missed.
static constexpr int16_t TOUCH_PRESSURE_MIN       = 400;
static constexpr uint8_t TOUCH_DEBOUNCE_SAMPLES   = 2;
static constexpr uint16_t CALIBRATION_MIN_SAMPLES = 5;
static constexpr uint32_t CALIBRATION_TIMEOUT_MS = 30000;
static constexpr uint8_t  RECALIBRATE_TAPS       = 10;    // taps on empty screen that start calibration
static constexpr uint32_t RECALIBRATE_WINDOW_MS  = 5000;  // first tap to last

static constexpr char NVS_NAMESPACE[]       = "display";
static constexpr char NVS_CALIBRATION_KEY[] = "touch_cal";

struct TouchSample {
    bool    pressed;
    int16_t rawX;
    int16_t rawY;
};

/** One conversion: 8 control bits, a busy bit, then 12 result bits (Figure 11). */
static int16_t touchConvert(SpiTransaction& transaction, uint8_t control) {
    transaction.transfer(control);
    return static_cast<int16_t>((transaction.transfer16(0) >> 3) & 0x0FFF);
}

static int16_t touchPressure(SpiTransaction& transaction) {
    const int16_t z1 = touchConvert(transaction, TOUCH_CONTROL_Z1);
    const int16_t z2 = touchConvert(transaction, TOUCH_CONTROL_Z2);
    return z1 + TOUCH_FULL_SCALE - z2;
}

static TouchSample readTouch() {
    SpiTransaction transaction(sTouch);
    if (touchPressure(transaction) < TOUCH_PRESSURE_MIN) { return {false, 0, 0}; }
    // the first conversion after the drivers switch has not settled: use the second
    touchConvert(transaction, TOUCH_CONTROL_X);
    const int16_t rawX = touchConvert(transaction, TOUCH_CONTROL_X);
    touchConvert(transaction, TOUCH_CONTROL_Y);
    const int16_t rawY = touchConvert(transaction, TOUCH_CONTROL_Y);
    // a finger lifting during the read gives a wrong position: check again
    if (touchPressure(transaction) < TOUCH_PRESSURE_MIN) { return {false, 0, 0}; }
    return {true, rawX, rawY};
}

static display_ui::TouchCalibration sCalibration = {};
static bool    sCalibrated = false;
static bool    sTouchDown  = false;
static uint8_t sHitCount   = 0;
static uint8_t sMissCount  = 0;
static int16_t sRawX       = 0;   // smoothed
static int16_t sRawY       = 0;

static bool loadCalibration() {
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) { return false; }
    size_t size = sizeof(sCalibration);
    const bool found = nvs_get_blob(handle, NVS_CALIBRATION_KEY, &sCalibration, &size) == ESP_OK &&
                       size == sizeof(sCalibration);
    nvs_close(handle);
    return found;
}

static bool saveCalibration() {
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) { return false; }
    const bool saved =
        nvs_set_blob(handle, NVS_CALIBRATION_KEY, &sCalibration, sizeof(sCalibration)) == ESP_OK &&
        nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return saved;
}

// ─── Touch calibration ────────────────────────────────────────────────────────

static constexpr uint8_t CALIBRATION_TARGETS = 3;
static constexpr Point   CALIBRATION_SCREEN[CALIBRATION_TARGETS] = {{30, 30}, {290, 120}, {160, 210}};
static constexpr int16_t CALIBRATION_CROSS_PX = 12;

struct CalibrationRun {
    bool     active;
    bool     targetDrawn;
    uint8_t  target;
    uint16_t sampleCount;
    int32_t  sumX;
    int32_t  sumY;
    uint32_t lastActivityMs;
    Point    raw[CALIBRATION_TARGETS];
};
static CalibrationRun sCalibrationRun = {};

void restoreTouchCalibration() {
    sCalibrated     = loadCalibration();
    sCalibrationRun = {};
}

bool touchCalibrated() { return sCalibrated; }

bool calibrationActive() { return sCalibrationRun.active; }

bool startTouchCalibration() {
    sCalibrationRun = {};
    sCalibrationRun.active         = true;
    sCalibrationRun.lastActivityMs = tick::nowMs();
    scheduleClear(0, SCREEN_HEIGHT);
    _Log.println(F("Touch calibration started: tap the three crosses"));
    return true;
}

static void finishCalibration(const char* result) {
    sCalibrationRun.active = false;
    _Log.printf("Touch calibration: %s\n", result);
    scheduleRedraw(0, SCREEN_HEIGHT);
}

static void drawCalibrationTarget() {
    const Point target = CALIBRATION_SCREEN[sCalibrationRun.target];
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "Tap the cross (%u of %u)",
             static_cast<unsigned>(sCalibrationRun.target + 1),
             static_cast<unsigned>(CALIBRATION_TARGETS));
    drawLabel(28, 150, text, COLOUR_TEXT, 2);
    sPanel.drawFastHLine(target.xPx - CALIBRATION_CROSS_PX, target.yPx,
                         2 * CALIBRATION_CROSS_PX + 1, COLOUR_ACCENT);
    sPanel.drawFastVLine(target.xPx, target.yPx - CALIBRATION_CROSS_PX,
                         2 * CALIBRATION_CROSS_PX + 1, COLOUR_ACCENT);
    sCalibrationRun.targetDrawn = true;
}

/** Collects the readings of one tap; on release moves to the next cross. */
static void calibrationTouch(bool down) {
    CalibrationRun& run = sCalibrationRun;
    run.lastActivityMs = tick::nowMs();
    if (down) {
        run.sumX += sRawX;
        run.sumY += sRawY;
        ++run.sampleCount;
        return;
    }
    const uint16_t sampleCount = run.sampleCount;
    const Point average = {static_cast<int16_t>(run.sumX / (sampleCount == 0 ? 1 : sampleCount)),
                           static_cast<int16_t>(run.sumY / (sampleCount == 0 ? 1 : sampleCount))};
    run.sumX = run.sumY = 0;
    run.sampleCount = 0;
    if (sampleCount < CALIBRATION_MIN_SAMPLES || !run.targetDrawn) { return; }  // too brief: tap again

    run.raw[run.target] = average;
    if (++run.target < CALIBRATION_TARGETS) {
        run.targetDrawn = false;
        scheduleClear(0, SCREEN_HEIGHT);
        return;
    }
    display_ui::TouchCalibration solved{};
    if (!display_ui::solveTouchCalibration(run.raw, CALIBRATION_SCREEN, solved)) {
        finishCalibration("failed (taps on one line), previous calibration kept");
        return;
    }
    sCalibration = solved;
    sCalibrated  = true;
    finishCalibration(saveCalibration() ? "saved" : "in use, but could not be saved to flash");
}

module::ServiceStatus serviceCalibration(uint32_t nowMs) {
    if (!sCalibrationRun.targetDrawn) {
        drawCalibrationTarget();
        return module::MODULE_SERVICE_OK;
    }
    if (static_cast<uint32_t>(nowMs - sCalibrationRun.lastActivityMs) > CALIBRATION_TIMEOUT_MS) {
        finishCalibration("timed out, previous calibration kept");
    }
    return module::MODULE_SERVICE_SKIPPED;
}

// ─── Touch events ─────────────────────────────────────────────────────────────

/** @return true when the press landed on a tab or a control of the page. */
static bool onPress(Point position) {
    if (position.yPx >= NAV_TOP_PX) {
        setPage(static_cast<Page>(clampTo<int16_t>(position.xPx / NAV_TAB_WIDTH, 0, PAGE_COUNT - 1)));
        return true;
    }
    const PageDef& page = currentPageDef();
    return page.onPress != nullptr && page.onPress(position);
}

static display_ui::TapCounter sEmptyTaps;
static bool sPressOnControl = false;

/** Hidden gesture: quick taps on empty screen start the calibration; a control resets it. */
static void countEmptyTap() {
    if (sPressOnControl) {
        sEmptyTaps.reset();
        return;
    }
    if (!sEmptyTaps.tap(tick::nowMs(), RECALIBRATE_TAPS, RECALIBRATE_WINDOW_MS)) { return; }
    _Log.println(F("Ten taps on empty screen: starting touch calibration"));
    startTouchCalibration();
}

/** Passes a debounced touch on to the calibration or to the page. */
static void dispatchTouch(bool down, bool isFirst) {
    if (sCalibrationRun.active) {
        calibrationTouch(down);
        return;
    }
    if (!sCalibrated) {
        // positions mean nothing yet, so no control can be hit by mistake
        if (!down) { startTouchCalibration(); }
        return;
    }
    requestPass();
    if (!down) {
        const PageDef& page = currentPageDef();
        if (page.onRelease != nullptr) { page.onRelease(); }
        countEmptyTap();
        return;
    }
    Point position = sCalibration.toScreen(sRawX, sRawY);
    position.xPx = clampTo<int16_t>(position.xPx, 0, SCREEN_WIDTH - 1);
    position.yPx = clampTo<int16_t>(position.yPx, 0, SCREEN_HEIGHT - 1);
    if (isFirst) {
        sPressOnControl = onPress(position);
    } else if (currentPageDef().onDrag != nullptr) {
        currentPageDef().onDrag(position);
    }
}

void pollTouch() {
    const TouchSample sample = readTouch();
    if (!sample.pressed) {
        sHitCount = 0;
        if (!sTouchDown || ++sMissCount < TOUCH_DEBOUNCE_SAMPLES) { return; }
        sTouchDown = false;
        dispatchTouch(false, false);
        return;
    }
    sMissCount = 0;
    const bool firstSample = (sHitCount == 0);
    sRawX = firstSample ? sample.rawX : static_cast<int16_t>((sRawX + sample.rawX) / 2);
    sRawY = firstSample ? sample.rawY : static_cast<int16_t>((sRawY + sample.rawY) / 2);
    if (sHitCount < TOUCH_DEBOUNCE_SAMPLES) { ++sHitCount; }
    if (sHitCount < TOUCH_DEBOUNCE_SAMPLES) { return; }
    const bool isFirst = !sTouchDown;
    sTouchDown = true;
    dispatchTouch(true, isFirst);
}

} // namespace display
