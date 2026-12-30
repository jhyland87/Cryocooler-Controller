/**
 * @file display.cpp
 * @brief Touch dashboard on the Phoenix 2.4" ST7789V display (TSC2046 touch).
 *
 * Uses Adafruit_ST7789 on the shared Arduino SPI object, so every access is a
 * normal SPI transaction alongside the other devices on the bus. The panel
 * settings after the library's generic init follow Phoenix datasheet 109921
 * section 7 (porch, gate, VCOM and power registers, no display inversion).
 *
 * service() never draws more than one small item per call: text goes through a
 * 1-bit canvas and is sent as one block, charts and the gauge are drawn a few
 * columns or segments at a time.
 */

#include <Arduino.h>
#include <SPI.h>
#include <nvs.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Fonts/FreeSansBold24pt7b.h>

#include "display.h"
#include "display_ui.h"
#include "amplifier.h"
#include "cold_head.h"
#include "commands.h"
#include "config.h"
#include "cooling.h"
#include "dashboard.h"
#include "gpio_expander.h"
#include "imu.h"
#include "logger.h"
#include "pin_config.h"
#include "spi_device.h"
#include "state_machine.h"
#include "sysinfo.h"
#include "tick.h"

static LogStream _Log = Log.createChildLogger("display");

namespace display {

using display_ui::Point;
using display_ui::Rect;

// ─── Panel ────────────────────────────────────────────────────────────────────

static constexpr uint16_t PANEL_WIDTH        = 240;  // native portrait size
static constexpr uint16_t PANEL_HEIGHT       = 320;
static constexpr uint8_t  ROTATION_LANDSCAPE = 1;
static constexpr int16_t  SCREEN_WIDTH       = 320;
static constexpr int16_t  SCREEN_HEIGHT      = 240;

/** RGB888 to the panel's RGB565. */
static constexpr uint16_t rgb565(uint8_t red, uint8_t green, uint8_t blue) {
    return static_cast<uint16_t>(((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3));
}

static constexpr uint16_t COLOUR_BACKGROUND = rgb565(8, 12, 20);
static constexpr uint16_t COLOUR_PANEL      = rgb565(30, 40, 58);
static constexpr uint16_t COLOUR_TEXT       = rgb565(240, 244, 250);
static constexpr uint16_t COLOUR_DIM        = rgb565(125, 140, 165);
static constexpr uint16_t COLOUR_ACCENT     = rgb565(0, 200, 255);
static constexpr uint16_t COLOUR_COLD       = rgb565(60, 130, 255);
static constexpr uint16_t COLOUR_COLD_FILL  = rgb565(10, 40, 90);
static constexpr uint16_t COLOUR_GREEN      = rgb565(40, 210, 110);
static constexpr uint16_t COLOUR_GREEN_FILL = rgb565(6, 56, 30);
static constexpr uint16_t COLOUR_AMBER      = rgb565(255, 170, 30);
static constexpr uint16_t COLOUR_AMBER_FILL = rgb565(80, 48, 0);
static constexpr uint16_t COLOUR_RED        = rgb565(240, 60, 60);
static constexpr uint16_t COLOUR_GREY       = rgb565(90, 98, 112);
static constexpr uint16_t COLOUR_GRID       = rgb565(45, 56, 76);

// ─── Timing ───────────────────────────────────────────────────────────────────

static constexpr uint32_t REFRESH_MS             = 250;   // one pass over the page's values
static constexpr uint32_t TOUCH_POLL_MS          = 20;
static constexpr uint32_t TREND_SAMPLE_MS        = 2000;  // 304 columns = about 10 minutes
static constexpr uint32_t VIBRATION_SAMPLE_MS    = 200;   // 304 columns = about 1 minute
static constexpr uint32_t CONFIRM_MS             = 3000;  // second tap of a confirmed button
static constexpr uint32_t WIFI_REFRESH_MS        = 2000;
static constexpr uint32_t REPLY_SHOW_MS          = 4000;
static constexpr uint32_t CALIBRATION_TIMEOUT_MS = 30000;
static constexpr int16_t  CLEAR_STRIP_ROWS       = 24;    // rows blanked per service() call

// ─── Layout ───────────────────────────────────────────────────────────────────

static constexpr int16_t CONTENT_TOP_PX = 26;
static constexpr int16_t NAV_TOP_PX     = 206;
static constexpr int16_t NAV_TAB_WIDTH  = 64;
static constexpr uint8_t GLYPH_WIDTH    = 6;   // built-in font, per text size step
static constexpr uint8_t GLYPH_HEIGHT   = 8;

enum Page : uint8_t { PAGE_HOME, PAGE_TRENDS, PAGE_SYSTEM, PAGE_IMU, PAGE_CONTROL, PAGE_COUNT };
static constexpr const char* PAGE_NAMES[PAGE_COUNT] = {"HOME", "TREND", "SYS", "IMU", "CTRL"};

// ─── Devices ──────────────────────────────────────────────────────────────────

static constexpr SpiChipSelect sPanelChipSelect(DISP_CS_PIN);
// TSC2046 (SBAS265G): DIN latched on the rising DCLK edge, DOUT shifted on the
// falling edge (pin table); tCH = tCL = 200 ns and tACQ = 1.5 us (Table 6)
static const SpiDevice sTouch(TOUCH_CS_PIN, SPISettings(1e6, MSBFIRST, SPI_MODE0));

static Adafruit_ST7789 sPanel(&SPI, sPanelChipSelect.chipSelectId(), DISP_DC_PIN, DISP_RST_PIN);

// 1-bit scratch area every text cell is rendered into before it is sent
static constexpr int16_t CANVAS_WIDTH  = SCREEN_WIDTH;
static constexpr int16_t CANVAS_HEIGHT = 48;
static GFXcanvas1* sCanvas = nullptr;

/** One register write with its parameter bytes. */
struct PanelCommand {
    uint8_t command;
    uint8_t length;
    uint8_t data[5];
};

// Phoenix 109921 section 7 settings the generic ST7789 init leaves at their
// defaults (gamma tables are left at the controller's defaults).
static constexpr PanelCommand PANEL_SETTINGS[] = {
    {0xB2, 5, {0x0C, 0x0C, 0x00, 0x33, 0x33}},  // porch control
    {0xB7, 1, {0x35}},                    // gate control
    {0xBB, 1, {0x2B}},                    // VCOM
    {0xC0, 1, {0x2C}},                    // LCM control
    {0xC2, 1, {0x01}},                    // VDV / VRH enable
    {0xC3, 1, {0x11}},                    // VRH
    {0xC4, 1, {0x20}},                    // VDV
    {0xC6, 1, {0x0F}},                    // frame rate 60 Hz
    {0xD0, 2, {0xA4, 0xA1}},              // power control 1
    {0x20, 0, {}},                        // INVOFF: the panel is not inverted
};

/** Applies PANEL_SETTINGS after the library's own init. */
static void applyPanelSettings() {
    for (const PanelCommand& entry : PANEL_SETTINGS) {
        sPanel.sendCommand(entry.command, entry.data, entry.length);
    }
}

bool touchPressed() { return gpio_expander::pinLow(EXPANDER_PIN_TOUCH_IRQ); }

void setBacklight(bool on) {
    gpio_expander::writePin(EXPANDER_PIN_DISP_BL, on);
}

// ─── Text cells ───────────────────────────────────────────────────────────────

enum class Align : uint8_t { Left, Centre, Right };

static constexpr size_t CELL_TEXT_LENGTH = 48;

/** A box of text that is redrawn only when its text or colours change. */
struct TextCell {
    Rect           box;
    const GFXfont* font;      // nullptr = built-in 6 x 8 font
    uint8_t        textSize;
    Align          align;
    bool           drawn;
    uint16_t       shownColour;
    uint16_t       shownBackground;
    char           shown[CELL_TEXT_LENGTH];
};

/** Sends the top-left @p box sized part of the canvas to the panel in two colours. */
static void blitCanvas(const Rect& box, uint16_t colour, uint16_t background) {
    static uint16_t rowPixels[CANVAS_WIDTH];
    const uint8_t* bitmap      = sCanvas->getBuffer();
    const size_t   bytesPerRow = (CANVAS_WIDTH + 7) / 8;

    sPanel.startWrite();
    sPanel.setAddrWindow(box.xPx, box.yPx, box.widthPx, box.heightPx);
    for (int16_t row = 0; row < box.heightPx; ++row) {
        const uint8_t* rowBits = bitmap + row * bytesPerRow;
        for (int16_t column = 0; column < box.widthPx; ++column) {
            const bool lit = (rowBits[column >> 3] & (0x80 >> (column & 7))) != 0;
            rowPixels[column] = lit ? colour : background;
        }
        sPanel.writePixels(rowPixels, box.widthPx);
    }
    sPanel.endWrite();
}

/** Draws @p text into the cell if it differs from what is shown. @return true if drawn. */
static bool updateCell(TextCell& cell, const char* text, uint16_t colour,
                       uint16_t background = COLOUR_BACKGROUND) {
    if (cell.drawn && cell.shownColour == colour && cell.shownBackground == background &&
        strncmp(cell.shown, text, CELL_TEXT_LENGTH - 1) == 0) {
        return false;
    }

    int16_t  boundsX = 0, boundsY = 0;
    uint16_t boundsWidth = 0, boundsHeight = 0;
    sCanvas->fillScreen(0);
    sCanvas->setFont(cell.font);
    sCanvas->setTextSize(cell.textSize);
    // vertical position from a digit, so the baseline does not move with the text
    sCanvas->getTextBounds("0", 0, 0, &boundsX, &boundsY, &boundsWidth, &boundsHeight);
    const int16_t cursorY = (cell.box.heightPx - static_cast<int16_t>(boundsHeight)) / 2 - boundsY;
    sCanvas->getTextBounds(text, 0, 0, &boundsX, &boundsY, &boundsWidth, &boundsHeight);
    const int16_t spare = cell.box.widthPx - static_cast<int16_t>(boundsWidth);
    int16_t cursorX = -boundsX;
    if (cell.align == Align::Centre) { cursorX += spare / 2; }
    if (cell.align == Align::Right)  { cursorX += spare; }
    sCanvas->setCursor(cursorX, cursorY);
    sCanvas->setTextColor(1);
    sCanvas->print(text);
    blitCanvas(cell.box, colour, background);

    strlcpy(cell.shown, text, sizeof(cell.shown));
    cell.shownColour     = colour;
    cell.shownBackground = background;
    cell.drawn           = true;
    return true;
}

/** Prints a fixed label straight to the panel in the built-in font. */
static void drawLabel(int16_t xPx, int16_t yPx, const char* text, uint16_t colour,
                      uint8_t textSize = 1) {
    sPanel.setFont(nullptr);
    sPanel.setTextSize(textSize);
    sPanel.setTextColor(colour);
    sPanel.setCursor(xPx, yPx);
    sPanel.print(text);
}

/** "%.1f"-style formatting that shows a missing (NaN) reading as dashes. */
static void formatReading(char* text, size_t length, const char* format, float value) {
    if (isnan(value)) {
        strlcpy(text, "--", length);
        return;
    }
    snprintf(text, length, format, static_cast<double>(value));
}

/** Formats a duration as HH:MM:SS. */
static void formatDuration(char* text, size_t length, uint32_t durationMs) {
    const uint32_t seconds = durationMs / 1000;
    snprintf(text, length, "%02lu:%02lu:%02lu",
             static_cast<unsigned long>(seconds / 3600),
             static_cast<unsigned long>((seconds / 60) % 60),
             static_cast<unsigned long>(seconds % 60));
}

template <typename Value>
static constexpr Value clampTo(Value value, Value lowest, Value highest) {
    return value < lowest ? lowest : (value > highest ? highest : value);
}

// ─── Screen state ─────────────────────────────────────────────────────────────

static Page     sPage           = PAGE_HOME;
static int16_t  sClearRowPx     = 0;      // next row to blank
static int16_t  sClearEndPx     = 0;      // blanking stops here
static uint8_t  sStaticStep     = 0;      // next fixed part of the page to draw
static bool     sPassActive     = false;
static uint8_t  sPassStep       = 0;
static uint32_t sLastPassMs     = 0;
static uint32_t sLastTouchMs    = 0;
static uint32_t sLastWifiMs     = 0;
static dashboard::WifiInfo sWifi = {};

/** Drive level the amplifier is commanded to, 0 to 1. */
static float driveFraction() {
    return clampTo(amplifier::getCommandedVoltage() / AMPLIFIER_MAX_VOLTAGE_VAC, 0.0f, 1.0f);
}

// ─── Header (every page) ──────────────────────────────────────────────────────

static TextCell sStateCell    = {{2, 2, 174, 22}, nullptr, 2, Align::Centre};
static TextCell sWifiTextCell = {{204, 3, 114, 9}, nullptr, 1, Align::Left};
static TextCell sClockCell    = {{204, 14, 114, 9}, nullptr, 1, Align::Left};
static int8_t   sWifiBarsShown = -1;

static uint16_t stateColour(state_machine::State state) {
    using state_machine::State;
    switch (state) {
        case State::Fault:          return COLOUR_RED;
        case State::Off:            return COLOUR_GREY;
        case State::Operating:      return COLOUR_GREEN;
        case State::CoarseCooldown:
        case State::FineCooldown:   return COLOUR_COLD;
        case State::Shutdown:
        case State::Delay:          return COLOUR_AMBER;
        default:                    return COLOUR_ACCENT;
    }
}

static bool stepState(uint8_t /*unused*/) {
    const state_machine::State state = state_machine::getState();
    return updateCell(sStateCell, state_machine::stateName(state), COLOUR_BACKGROUND,
                      stateColour(state));
}

/** Signal bars: 0 when not connected, else 1 to 4. */
static int8_t wifiBars() {
    if (!sWifi.connected) { return 0; }
    if (sWifi.rssiDbm >= -55) { return 4; }
    if (sWifi.rssiDbm >= -65) { return 3; }
    if (sWifi.rssiDbm >= -75) { return 2; }
    return 1;
}

static bool stepWifiBars(uint8_t /*unused*/) {
    const int8_t bars = wifiBars();
    if (bars == sWifiBarsShown) { return false; }
    static constexpr int16_t BAR_LEFT_PX = 182, BAR_BOTTOM_PX = 22, BAR_PITCH_PX = 5;
    for (int8_t bar = 0; bar < 4; ++bar) {
        const int16_t heightPx = 5 + bar * 4;
        sPanel.fillRect(BAR_LEFT_PX + bar * BAR_PITCH_PX, BAR_BOTTOM_PX - heightPx, 3, heightPx,
                        bar < bars ? COLOUR_GREEN : COLOUR_PANEL);
    }
    sWifiBarsShown = bars;
    return true;
}

static bool stepWifiText(uint8_t /*unused*/) {
    if (sWifi.connected) { return updateCell(sWifiTextCell, sWifi.ip, COLOUR_TEXT); }
    if (!dashboard::isWifiEnabled()) { return updateCell(sWifiTextCell, "WiFi off", COLOUR_DIM); }
    return updateCell(sWifiTextCell, "WiFi not connected", COLOUR_AMBER);
}

static bool stepClock(uint8_t /*unused*/) {
    char uptime[12];
    formatDuration(uptime, sizeof(uptime), tick::nowMs());
    char text[CELL_TEXT_LENGTH];
    if (sWifi.connected) {
        snprintf(text, sizeof(text), "%ddBm UP %s", static_cast<int>(sWifi.rssiDbm), uptime);
    } else {
        snprintf(text, sizeof(text), "UP %s", uptime);
    }
    return updateCell(sClockCell, text, COLOUR_DIM);
}

// ─── Home page ────────────────────────────────────────────────────────────────

static TextCell sTempCell      = {{4, 42, 152, 46}, &FreeSansBold24pt7b, 1, Align::Right};
static TextCell sKelvinCell    = {{4, 92, 152, 16}, nullptr, 2, Align::Right};
static TextCell sProgressCell  = {{8, 116, 186, 10}, nullptr, 1, Align::Left};
static TextCell sRateCell      = {{8, 162, 86, 16}, nullptr, 2, Align::Left};
static TextCell sRunTimeCell   = {{100, 162, 98, 16}, nullptr, 2, Align::Left};
static TextCell sHomeNoteCell  = {{8, 188, 186, 10}, nullptr, 1, Align::Left};
static TextCell sDriveCell     = {{234, 74, 48, 16}, nullptr, 2, Align::Centre};
static TextCell sVoltsCell     = {{206, 134, 108, 16}, nullptr, 2, Align::Right};
static TextCell sAmpsCell      = {{206, 154, 108, 16}, nullptr, 2, Align::Right};
static TextCell sWattsCell     = {{206, 174, 108, 16}, nullptr, 2, Align::Right};

static constexpr Rect    PROGRESS_BAR         = {8, 130, 186, 10};
static constexpr int16_t GAUGE_CENTRE_X_PX    = 258;
static constexpr int16_t GAUGE_CENTRE_Y_PX    = 84;
static constexpr float   GAUGE_OUTER_PX       = 46.0f;
static constexpr float   GAUGE_INNER_PX       = 36.0f;
static constexpr float   GAUGE_START_DEG      = 135.0f;  // lower left, clockwise for 270 degrees
static constexpr float   GAUGE_SEGMENT_DEG    = 5.0f;
static constexpr float   GAUGE_GAP_DEG        = 1.5f;
static constexpr uint8_t GAUGE_SEGMENTS       = 54;
static constexpr uint8_t GAUGE_AMBER_SEGMENT  = 46;       // top 15 % of the scale
static constexpr uint8_t GAUGE_SEGMENTS_PER_STEP = 9;
static constexpr float   KELVIN_OFFSET        = 273.15f;

static int16_t sProgressShownPx = -1;
static uint8_t sGaugeDrawn      = 0;   // segments drawn since the page was cleared
static uint8_t sGaugeShown      = 0;   // lit segments on screen

static void drawHomeStatic() {
    drawLabel(8, 30, "COLD HEAD", COLOUR_DIM);
    drawLabel(162, 54, "C", COLOUR_DIM, 3);
    drawLabel(8, 150, "RATE C/min", COLOUR_DIM);
    drawLabel(100, 150, "RUN TIME", COLOUR_DIM);
    drawLabel(243, 96, "DRIVE", COLOUR_DIM);
    sPanel.drawFastVLine(200, CONTENT_TOP_PX + 4, NAV_TOP_PX - CONTENT_TOP_PX - 8, COLOUR_PANEL);
}

static bool stepTemp(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "%.1f",
                  cold_head::hasValidTemp() ? cold_head::getLastTempC() : NAN);
    return updateCell(sTempCell, text, COLOUR_TEXT);
}

static bool stepKelvin(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "%.1f K",
                  cold_head::hasValidTemp() ? cold_head::getLastTempC() + KELVIN_OFFSET : NAN);
    return updateCell(sKelvinCell, text, COLOUR_ACCENT);
}

/** Cooldown progress from ambient to the setpoint, 0 to 1; NaN with no reading. */
static float cooldownFraction() {
    if (!cold_head::hasValidTemp()) { return NAN; }
    return clampTo(cold_head::getTemperatureToPercent() / 100.0f, 0.0f, 1.0f);
}

static bool stepProgressLabel(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    const float fraction = cooldownFraction();
    if (isnan(fraction)) {
        snprintf(text, sizeof(text), "COOLDOWN --   target %.1f C",
                 static_cast<double>(cold_head::getTargetTempC()));
    } else {
        snprintf(text, sizeof(text), "COOLDOWN %d%%  target %.1f C",
                 static_cast<int>(lroundf(fraction * 100.0f)),
                 static_cast<double>(cold_head::getTargetTempC()));
    }
    return updateCell(sProgressCell, text, COLOUR_DIM);
}

static bool stepProgressBar(uint8_t /*unused*/) {
    const float fraction = cooldownFraction();
    const int16_t filledPx =
        isnan(fraction) ? 0 : static_cast<int16_t>(lroundf(fraction * PROGRESS_BAR.widthPx));
    if (filledPx == sProgressShownPx) { return false; }
    sPanel.fillRect(PROGRESS_BAR.xPx, PROGRESS_BAR.yPx, filledPx, PROGRESS_BAR.heightPx,
                    COLOUR_COLD);
    sPanel.fillRect(PROGRESS_BAR.xPx + filledPx, PROGRESS_BAR.yPx,
                    PROGRESS_BAR.widthPx - filledPx, PROGRESS_BAR.heightPx, COLOUR_PANEL);
    sProgressShownPx = filledPx;
    return true;
}

static bool stepRate(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "%.2f",
                  cold_head::hasValidTemp() ? cold_head::getCoolingRateCPerMin() : NAN);
    return updateCell(sRateCell, text, COLOUR_TEXT);
}

static bool stepRunTime(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    formatDuration(text, sizeof(text), state_machine::getOnStateDuration());
    return updateCell(sRunTimeCell, text, COLOUR_TEXT);
}

static bool stepHomeNote(uint8_t /*unused*/) {
    if (state_machine::getState() == state_machine::State::Fault) {
        char text[CELL_TEXT_LENGTH];
        state_machine::formatFaultReasons(state_machine::getFaultReason(), text, sizeof(text));
        return updateCell(sHomeNoteCell, text, COLOUR_RED);
    }
    if (amplifier::hasVoutOverride()) {
        return updateCell(sHomeNoteCell, "Manual drive level set", COLOUR_AMBER);
    }
    return updateCell(sHomeNoteCell, "", COLOUR_DIM);
}

static void drawGaugeSegment(uint8_t segment, bool lit) {
    const float startRad = (GAUGE_START_DEG + segment * GAUGE_SEGMENT_DEG) * DEG_TO_RAD;
    const float endRad   = startRad + (GAUGE_SEGMENT_DEG - GAUGE_GAP_DEG) * DEG_TO_RAD;
    const auto pointAt = [](float angleRad, float radiusPx) {
        return Point{static_cast<int16_t>(lroundf(GAUGE_CENTRE_X_PX + cosf(angleRad) * radiusPx)),
                     static_cast<int16_t>(lroundf(GAUGE_CENTRE_Y_PX + sinf(angleRad) * radiusPx))};
    };
    const Point outerStart = pointAt(startRad, GAUGE_OUTER_PX);
    const Point outerEnd   = pointAt(endRad, GAUGE_OUTER_PX);
    const Point innerStart = pointAt(startRad, GAUGE_INNER_PX);
    const Point innerEnd   = pointAt(endRad, GAUGE_INNER_PX);
    const uint16_t litColour = segment >= GAUGE_AMBER_SEGMENT ? COLOUR_AMBER : COLOUR_ACCENT;
    const uint16_t colour    = lit ? litColour : COLOUR_PANEL;
    sPanel.fillTriangle(outerStart.xPx, outerStart.yPx, innerStart.xPx, innerStart.yPx,
                        outerEnd.xPx, outerEnd.yPx, colour);
    sPanel.fillTriangle(innerStart.xPx, innerStart.yPx, innerEnd.xPx, innerEnd.yPx,
                        outerEnd.xPx, outerEnd.yPx, colour);
}

/** Draws the gauge a few segments per call, then only the segments that change. */
static bool stepGauge(uint8_t /*unused*/) {
    const uint8_t target = static_cast<uint8_t>(lroundf(driveFraction() * GAUGE_SEGMENTS));
    if (sGaugeDrawn < GAUGE_SEGMENTS) {
        if (sGaugeDrawn == 0) { sGaugeShown = target; }
        const uint8_t stopAt =
            clampTo<uint8_t>(sGaugeDrawn + GAUGE_SEGMENTS_PER_STEP, 0, GAUGE_SEGMENTS);
        for (; sGaugeDrawn < stopAt; ++sGaugeDrawn) {
            drawGaugeSegment(sGaugeDrawn, sGaugeDrawn < sGaugeShown);
        }
        return true;
    }
    if (target == sGaugeShown) { return false; }
    for (uint8_t drawn = 0; drawn < GAUGE_SEGMENTS_PER_STEP && sGaugeShown != target; ++drawn) {
        if (target > sGaugeShown) {
            drawGaugeSegment(sGaugeShown++, true);
        } else {
            drawGaugeSegment(--sGaugeShown, false);
        }
    }
    return true;
}

static bool stepDrivePercent(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%d%%", static_cast<int>(lroundf(driveFraction() * 100.0f)));
    return updateCell(sDriveCell, text, COLOUR_TEXT);
}

static bool stepVolts(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "%.1f V", amplifier::getLastRmsVoltage());
    return updateCell(sVoltsCell, text, COLOUR_TEXT);
}

static bool stepAmps(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "%.2f A", amplifier::getLastRmsCurrent());
    return updateCell(sAmpsCell, text, COLOUR_TEXT);
}

static bool stepWatts(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "%.1f W", amplifier::getActivePowerWatts());
    return updateCell(sWattsCell, text, COLOUR_AMBER);
}

// ─── Trends page ──────────────────────────────────────────────────────────────

static constexpr int16_t PLOT_WIDTH_PX         = 304;
static constexpr int16_t PLOT_HEIGHT_PX        = 72;   // tallest plot
static constexpr int16_t PLOT_GRID_ROWS_PX     = 24;
static constexpr int16_t PLOT_GRID_COLUMNS_PX  = 4;    // dot pitch along a grid line
static constexpr int16_t PLOT_COLUMNS_PER_STEP = 38;
static constexpr uint8_t CHART_COUNT           = 3;

using ChartHistory = display_ui::SampleRing<PLOT_WIDTH_PX>;

/** A scrolling chart: newest sample at the right edge, a NaN sample is a gap. */
struct Chart {
    const char*  title;
    const char*  valueFormat;
    const char*  window;       // length of the history, for the range label
    float      (*read)();      // newest reading; NaN when there is none
    uint32_t     samplePeriodMs;
    Rect         plot;
    float        minSpan;
    uint16_t     lineColour;
    uint16_t     fillColour;
    TextCell     titleCell;
    TextCell     rangeCell;
    ChartHistory history;
    float        lowest;
    float        highest;
    int16_t      nextColumn;   // PLOT_WIDTH_PX = nothing left to draw
    uint32_t     lastSampleMs;
};

static float readColdHeadTempC() {
    return cold_head::hasValidTemp() ? cold_head::getLastTempC() : NAN;
}
static float readVibration() { return imu::isAvailable() ? imu::getAccelMag() : NAN; }

static Chart sCharts[CHART_COUNT] = {
    {"COLD HEAD", "%.1f C", "10 min", readColdHeadTempC, TREND_SAMPLE_MS,
     {8, 40, PLOT_WIDTH_PX, PLOT_HEIGHT_PX}, 2.0f,
     COLOUR_ACCENT, COLOUR_COLD_FILL,
     {{8, 28, 170, 10}, nullptr, 1, Align::Left}, {{180, 28, 132, 10}, nullptr, 1, Align::Right}},
    {"POWER", "%.1f W", "10 min", amplifier::getActivePowerWatts, TREND_SAMPLE_MS,
     {8, 130, PLOT_WIDTH_PX, PLOT_HEIGHT_PX}, 5.0f,
     COLOUR_AMBER, COLOUR_AMBER_FILL,
     {{8, 118, 170, 10}, nullptr, 1, Align::Left}, {{180, 118, 132, 10}, nullptr, 1, Align::Right}},
    {"VIBRATION", "%.2f m/s2", "1 min", readVibration, VIBRATION_SAMPLE_MS,
     {8, 146, PLOT_WIDTH_PX, 56}, 1.0f,
     COLOUR_GREEN, COLOUR_GREEN_FILL,
     {{8, 134, 170, 10}, nullptr, 1, Align::Left}, {{180, 134, 132, 10}, nullptr, 1, Align::Right}},
};
static constexpr uint8_t CHART_VIBRATION = 2;

/** Adds a sample to every chart whose period has passed. */
static void sampleCharts(uint32_t now) {
    for (Chart& chart : sCharts) {
        if (static_cast<uint32_t>(now - chart.lastSampleMs) < chart.samplePeriodMs) { continue; }
        chart.lastSampleMs = now;
        chart.history.push(chart.read());
        chart.nextColumn = 0;
    }
}

static bool stepChartTitle(uint8_t chartIndex) {
    Chart& chart = sCharts[chartIndex];
    const size_t count = chart.history.size();
    char value[16];
    formatReading(value, sizeof(value), chart.valueFormat,
                  count == 0 ? NAN : chart.history.at(count - 1));
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%s  %s", chart.title, value);
    return updateCell(chart.titleCell, text, chart.lineColour);
}

static bool stepChartRange(uint8_t chartIndex) {
    Chart& chart = sCharts[chartIndex];
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%.1f to %.1f, %s", static_cast<double>(chart.lowest),
             static_cast<double>(chart.highest), chart.window);
    return updateCell(chart.rangeCell, text, COLOUR_DIM);
}

/** Row of a sample, counted from the top of the plot; -1 for a gap. */
static int16_t chartRow(const Chart& chart, int32_t sampleIndex) {
    if (sampleIndex < 0) { return -1; }
    const float value = chart.history.at(static_cast<size_t>(sampleIndex));
    if (isnan(value)) { return -1; }
    return chart.plot.heightPx - 1 -
           display_ui::chartRowAbove(value, chart.lowest, chart.highest, chart.plot.heightPx);
}

/** Redraws the next few columns of a chart after a new sample. */
static bool stepChart(uint8_t chartIndex) {
    Chart& chart = sCharts[chartIndex];
    if (chart.nextColumn >= PLOT_WIDTH_PX) { return false; }
    if (chart.nextColumn == 0) {
        if (!chart.history.range(chart.lowest, chart.highest)) {
            chart.lowest  = 0.0f;
            chart.highest = 0.0f;
        }
        display_ui::widenRange(chart.lowest, chart.highest, chart.minSpan);
    }

    const int32_t firstSample = static_cast<int32_t>(chart.history.size()) - PLOT_WIDTH_PX;
    const int16_t stopAt =
        clampTo<int16_t>(chart.nextColumn + PLOT_COLUMNS_PER_STEP, 0, PLOT_WIDTH_PX);
    uint16_t columnPixels[PLOT_HEIGHT_PX];
    sPanel.startWrite();
    for (; chart.nextColumn < stopAt; ++chart.nextColumn) {
        const int16_t lineRow     = chartRow(chart, firstSample + chart.nextColumn);
        const int16_t previousRow = chartRow(chart, firstSample + chart.nextColumn - 1);
        // the line spans from the previous sample's row to this one, 2 px thick
        const int16_t joinRow  = previousRow < 0 ? lineRow : previousRow;
        const int16_t lineTop  = (lineRow < joinRow ? lineRow : joinRow) - 1;
        const int16_t lineLast = lineRow > joinRow ? lineRow : joinRow;
        const bool    gridDot  = chart.nextColumn % PLOT_GRID_COLUMNS_PX == 0;
        for (int16_t row = 0; row < chart.plot.heightPx; ++row) {
            uint16_t colour = COLOUR_BACKGROUND;
            if (gridDot && row % PLOT_GRID_ROWS_PX == PLOT_GRID_ROWS_PX / 2) { colour = COLOUR_GRID; }
            if (lineRow >= 0 && row > lineLast) { colour = chart.fillColour; }
            if (lineRow >= 0 && row >= lineTop && row <= lineLast) { colour = chart.lineColour; }
            columnPixels[row] = colour;
        }
        sPanel.setAddrWindow(chart.plot.xPx + chart.nextColumn, chart.plot.yPx, 1,
                             chart.plot.heightPx);
        sPanel.writePixels(columnPixels, chart.plot.heightPx);
    }
    sPanel.endWrite();
    return true;
}

// ─── System page ──────────────────────────────────────────────────────────────

static constexpr uint8_t TILE_COUNT       = 10;
static constexpr int16_t TILE_ROW_PITCH   = 36;
static constexpr int16_t TILE_TOP_PX      = 30;
static constexpr int16_t TILE_COLUMN_X[2] = {8, 164};
static constexpr const char* TILE_LABELS[TILE_COUNT] = {
    "COOLANT TEMP", "COOLANT FLOW", "FAN", "PUMP", "SUPPLY VOLTAGE",
    "SUPPLY POWER", "DRIVE FREQUENCY", "BACK-EMF", "+/-15 V RAILS", "FREE HEAP",
};
static TextCell sTileCells[TILE_COUNT];

static constexpr int16_t tileX(uint8_t tile) { return TILE_COLUMN_X[tile % 2]; }
static constexpr int16_t tileY(uint8_t tile) { return TILE_TOP_PX + (tile / 2) * TILE_ROW_PITCH; }

static void drawSystemStatic() {
    for (uint8_t tile = 0; tile < TILE_COUNT; ++tile) {
        drawLabel(tileX(tile), tileY(tile), TILE_LABELS[tile], COLOUR_DIM);
    }
}

static bool stepTile(uint8_t tile) {
    char text[CELL_TEXT_LENGTH];
    uint16_t colour = COLOUR_TEXT;
    switch (tile) {
        case 0: formatReading(text, sizeof(text), "%.1f C", cooling::getCoolantTemperature()); break;
        case 1: formatReading(text, sizeof(text), "%.2f L/min", cooling::getCoolantFlowRate()); break;
        case 2: snprintf(text, sizeof(text), "%u rpm", static_cast<unsigned>(cooling::getFanRPM())); break;
        case 3: snprintf(text, sizeof(text), "%u rpm", static_cast<unsigned>(cooling::getPumpRPM())); break;
        case 4: formatReading(text, sizeof(text), "%.2f V", sysinfo::getVoltage()); break;
        case 5: formatReading(text, sizeof(text), "%.1f W", sysinfo::getPower()); break;
        case 6: formatReading(text, sizeof(text), "%.2f Hz", amplifier::getFrequency()); break;
        case 7: formatReading(text, sizeof(text), "%.1f V", amplifier::getBackEmfVrms()); break;
        case 8: {
            RailFlags flags{};
            if (!amplifier::railFlags(flags)) {
                strlcpy(text, "unknown", sizeof(text));
                colour = COLOUR_DIM;
            } else {
                strlcpy(text, flags.allGood() ? "OK" : "FAULT", sizeof(text));
                colour = flags.allGood() ? COLOUR_GREEN : COLOUR_RED;
            }
            break;
        }
        default:
            snprintf(text, sizeof(text), "%lu kB",
                     static_cast<unsigned long>(sysinfo::getFreeHeapBytes() / 1024));
            break;
    }
    return updateCell(sTileCells[tile], text, colour);
}

// ─── IMU page ─────────────────────────────────────────────────────────────────

static constexpr int16_t LEVEL_CENTRE_X_PX  = 52;
static constexpr int16_t LEVEL_CENTRE_Y_PX  = 75;
static constexpr int16_t LEVEL_RADIUS_PX    = 36;
static constexpr int16_t LEVEL_DOT_PX       = 5;      // dot radius
static constexpr float   LEVEL_FULL_DEG     = 30.0f;  // tilt that puts the dot on the ring
static constexpr uint8_t AXIS_COUNT         = 3;
static constexpr int16_t AXIS_ROW_PITCH     = 20;
static constexpr Rect    AXIS_BAR           = {124, 43, 120, 12};  // first row
static constexpr float   AXIS_FULL_SCALE_MS2 = 20.0f;              // bar end, either side
static constexpr const char* AXIS_NAMES[AXIS_COUNT] = {"X", "Y", "Z"};

static TextCell sAxisCells[AXIS_COUNT];
static TextCell sAngleCells[AXIS_COUNT];
static TextCell sImuFrequencyCell = {{4, 112, 98, 9}, nullptr, 1, Align::Left};
static TextCell sImuDetailCell    = {{4, 122, 98, 9}, nullptr, 1, Align::Left};
static int16_t  sAxisShownPx[AXIS_COUNT];     // signed bar length; INT16_MIN = not drawn
static Point    sLevelShown = {INT16_MIN, 0}; // dot position; INT16_MIN = not drawn

/** One IMU reading by index (0-2 acceleration X/Y/Z, 3-5 roll/pitch/yaw); NaN if no IMU. */
static float imuReading(uint8_t index) {
    if (!imu::isAvailable()) { return NAN; }
    switch (index) {
        case 0:  return imu::getAccelX();
        case 1:  return imu::getAccelY();
        case 2:  return imu::getAccelZ();
        case 3:  return imu::getRoll();
        case 4:  return imu::getPitch();
        default: return imu::getYaw();
    }
}

static void drawImuStatic() {
    drawLabel(8, 28, "LEVEL", COLOUR_DIM);
    drawLabel(108, 28, "ACCELERATION m/s2", COLOUR_DIM);
    for (uint8_t axis = 0; axis < AXIS_COUNT; ++axis) {
        drawLabel(108, AXIS_BAR.yPx - 2 + axis * AXIS_ROW_PITCH, AXIS_NAMES[axis], COLOUR_DIM, 2);
    }
    drawLabel(108, 102, "ROLL", COLOUR_DIM);
    drawLabel(178, 102, "PITCH", COLOUR_DIM);
    drawLabel(248, 102, "YAW deg", COLOUR_DIM);
}

/** Bubble level: a dot that moves with roll (sideways) and pitch (up and down). */
static bool stepLevel(uint8_t /*unused*/) {
    const float rollDeg  = imuReading(3);
    const float pitchDeg = imuReading(4);
    Point dot = {LEVEL_CENTRE_X_PX, LEVEL_CENTRE_Y_PX};
    const bool valid = !isnan(rollDeg) && !isnan(pitchDeg);
    if (valid) {
        float offsetX = rollDeg / LEVEL_FULL_DEG;
        float offsetY = pitchDeg / LEVEL_FULL_DEG;
        const float length = sqrtf(offsetX * offsetX + offsetY * offsetY);
        if (length > 1.0f) {
            offsetX /= length;
            offsetY /= length;
        }
        const float travelPx = LEVEL_RADIUS_PX - LEVEL_DOT_PX - 2;
        dot.xPx += static_cast<int16_t>(lroundf(offsetX * travelPx));
        dot.yPx += static_cast<int16_t>(lroundf(offsetY * travelPx));
    } else {
        dot.xPx = INT16_MIN + 1;   // no IMU: ring only
    }
    if (dot.xPx == sLevelShown.xPx && dot.yPx == sLevelShown.yPx) { return false; }

    if (sLevelShown.xPx > INT16_MIN + 1) {
        sPanel.fillCircle(sLevelShown.xPx, sLevelShown.yPx, LEVEL_DOT_PX, COLOUR_BACKGROUND);
    }
    sPanel.drawCircle(LEVEL_CENTRE_X_PX, LEVEL_CENTRE_Y_PX, LEVEL_RADIUS_PX, COLOUR_DIM);
    sPanel.drawCircle(LEVEL_CENTRE_X_PX, LEVEL_CENTRE_Y_PX, LEVEL_RADIUS_PX / 3, COLOUR_PANEL);
    sPanel.drawFastHLine(LEVEL_CENTRE_X_PX - LEVEL_RADIUS_PX + 1, LEVEL_CENTRE_Y_PX,
                         2 * LEVEL_RADIUS_PX - 1, COLOUR_PANEL);
    sPanel.drawFastVLine(LEVEL_CENTRE_X_PX, LEVEL_CENTRE_Y_PX - LEVEL_RADIUS_PX + 1,
                         2 * LEVEL_RADIUS_PX - 1, COLOUR_PANEL);
    if (valid) { sPanel.fillCircle(dot.xPx, dot.yPx, LEVEL_DOT_PX, COLOUR_ACCENT); }
    sLevelShown = dot;
    return true;
}

/** Acceleration bar: grows left (negative) or right (positive) from the middle. */
static bool stepAxisBar(uint8_t axis) {
    const float accelMs2 = imuReading(axis);
    const int16_t halfPx = AXIS_BAR.widthPx / 2;
    const int16_t lengthPx = isnan(accelMs2) ? 0 : static_cast<int16_t>(lroundf(
        clampTo(accelMs2 / AXIS_FULL_SCALE_MS2, -1.0f, 1.0f) * halfPx));
    if (lengthPx == sAxisShownPx[axis]) { return false; }
    const int16_t rowY    = AXIS_BAR.yPx + axis * AXIS_ROW_PITCH;
    const int16_t middleX = AXIS_BAR.xPx + halfPx;
    sPanel.fillRect(AXIS_BAR.xPx, rowY, AXIS_BAR.widthPx, AXIS_BAR.heightPx, COLOUR_PANEL);
    if (lengthPx > 0) { sPanel.fillRect(middleX, rowY, lengthPx, AXIS_BAR.heightPx, COLOUR_GREEN); }
    if (lengthPx < 0) {
        sPanel.fillRect(middleX + lengthPx, rowY, -lengthPx, AXIS_BAR.heightPx, COLOUR_GREEN);
    }
    sPanel.drawFastVLine(middleX, rowY - 2, AXIS_BAR.heightPx + 4, COLOUR_TEXT);
    sAxisShownPx[axis] = lengthPx;
    return true;
}

static bool stepAxisValue(uint8_t axis) {
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "%.2f", imuReading(axis));
    return updateCell(sAxisCells[axis], text, COLOUR_TEXT);
}

static bool stepAngle(uint8_t angle) {
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "%.1f", imuReading(AXIS_COUNT + angle));
    return updateCell(sAngleCells[angle], text, COLOUR_ACCENT);
}

static bool stepImuFrequency(uint8_t /*unused*/) {
    if (!imu::isAvailable()) { return updateCell(sImuFrequencyCell, "IMU not found", COLOUR_AMBER); }
    char text[CELL_TEXT_LENGTH];
    formatReading(text, sizeof(text), "MOTOR %.1f Hz", imu::getFrequency());
    return updateCell(sImuFrequencyCell, text, COLOUR_TEXT);
}

static bool stepImuDetail(uint8_t /*unused*/) {
    if (!imu::isAvailable()) { return updateCell(sImuDetailCell, "", COLOUR_DIM); }
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%.0f C  taps %lu", static_cast<double>(imu::getTemperature()),
             static_cast<unsigned long>(imu::getOverstrokeCount()));
    return updateCell(sImuDetailCell, text, imu::hasOverstroke() ? COLOUR_RED : COLOUR_DIM);
}

// ─── Control page ─────────────────────────────────────────────────────────────

/** A touch button that runs a console command when it is released. */
struct Button {
    Rect        box;
    const char* label;          // "\n" splits it over two lines
    const char* command;
    uint16_t    colour;
    bool        confirm;        // needs a second tap within CONFIRM_MS
    int8_t      shownLook;      // ButtonLook drawn; -1 = not drawn yet
};

enum ButtonLook : int8_t { BUTTON_IDLE, BUTTON_PRESSED, BUTTON_ARMED };

static constexpr uint8_t BUTTON_COUNT = 7;
static Button sButtons[BUTTON_COUNT] = {
    {{8, 30, 96, 36},    "START",        "start",         COLOUR_GREEN,  false, -1},
    {{112, 30, 96, 36},  "STOP",         "stop",          COLOUR_AMBER,  false, -1},
    {{216, 30, 96, 36},  "OFF",          "off",           COLOUR_RED,    false, -1},
    {{8, 70, 96, 40},    "CLEAR\nFAULT", "clear fault",   COLOUR_COLD,   false, -1},
    {{112, 70, 96, 40},  "REBOOT",       "reboot",        COLOUR_DIM,    true,  -1},
    {{216, 70, 96, 40},  "SHUT\nDOWN",   "shutdown",      COLOUR_DIM,    true,  -1},
    {{248, 132, 64, 38}, "AUTO",         "set vout auto", COLOUR_ACCENT, false, -1},
};

static constexpr Rect    SLIDER_ZONE      = {4, 132, 236, 38};   // touch area, redrawn as one
static constexpr Rect    SLIDER_TRACK     = {24, 147, 196, 8};
static constexpr int16_t SLIDER_KNOB_PX   = 10;                  // knob radius
static constexpr uint8_t BUTTON_RADIUS_PX = 6;

static TextCell sSliderValueCell = {{110, 114, 202, 16}, nullptr, 2, Align::Right};
static TextCell sControlNoteCell = {{8, 176, 304, 10}, nullptr, 1, Align::Left};

static int8_t   sPressedButton  = -1;
static int8_t   sArmedButton    = -1;    // confirmed button waiting for its second tap
static uint32_t sArmedUntilMs   = 0;
static bool     sSliderDragging = false;
static uint8_t  sSliderPending  = 0;     // value under the finger, percent
static int16_t  sSliderShown    = -1;    // percent drawn; -1 = not drawn yet
static char     sReply[CELL_TEXT_LENGTH] = "";
static uint32_t sReplyUntilMs   = 0;
static bool     sReplyShown     = false;

static void drawControlStatic() {
    drawLabel(8, 118, "DRIVE OUTPUT", COLOUR_DIM);
    drawLabel(8, 190, "Drag and release to set. AUTO hands back control.", COLOUR_GREY);
}

static bool stepButton(uint8_t buttonIndex) {
    Button& button = sButtons[buttonIndex];
    int8_t look = BUTTON_IDLE;
    if (sArmedButton == buttonIndex) { look = BUTTON_ARMED; }
    if (sPressedButton == buttonIndex) { look = BUTTON_PRESSED; }
    if (button.shownLook == look) { return false; }
    sPanel.fillRoundRect(button.box.xPx, button.box.yPx, button.box.widthPx, button.box.heightPx,
                         BUTTON_RADIUS_PX, look == BUTTON_IDLE ? button.colour : COLOUR_TEXT);

    // up to two lines, each centred
    const char* label     = look == BUTTON_ARMED ? "SURE?" : button.label;
    const char* lineBreak = strchr(label, '\n');
    const int16_t lineHeightPx = GLYPH_HEIGHT * 2 + 2;
    const int16_t lineCount    = lineBreak == nullptr ? 1 : 2;
    int16_t lineY = button.box.yPx + (button.box.heightPx - lineCount * lineHeightPx + 2) / 2;
    while (label != nullptr) {
        char line[12];
        const size_t length = lineBreak == nullptr ? strlen(label)
                                                   : static_cast<size_t>(lineBreak - label);
        snprintf(line, sizeof(line), "%.*s", static_cast<int>(length), label);
        const int16_t lineWidthPx = static_cast<int16_t>(strlen(line)) * GLYPH_WIDTH * 2;
        drawLabel(button.box.xPx + (button.box.widthPx - lineWidthPx) / 2, lineY, line,
                  COLOUR_BACKGROUND, 2);
        label     = lineBreak == nullptr ? nullptr : lineBreak + 1;
        lineBreak = nullptr;
        lineY    += lineHeightPx;
    }
    button.shownLook = look;
    return true;
}

/** Percent the slider shows: the finger while dragging, else the drive level. */
static uint8_t sliderValue() {
    if (sSliderDragging) { return sSliderPending; }
    const float fraction =
        amplifier::hasVoutOverride() ? amplifier::getVoutOverride() : driveFraction();
    return static_cast<uint8_t>(lroundf(clampTo(fraction, 0.0f, 1.0f) * 100.0f));
}

static bool stepSlider(uint8_t /*unused*/) {
    const uint8_t percent = sliderValue();
    if (percent == sSliderShown) { return false; }
    const int16_t filledPx = SLIDER_TRACK.widthPx * percent / 100;
    const int16_t knobX    = SLIDER_TRACK.xPx + filledPx;
    const int16_t knobY    = SLIDER_TRACK.yPx + SLIDER_TRACK.heightPx / 2;
    sPanel.fillRect(SLIDER_ZONE.xPx, SLIDER_ZONE.yPx, SLIDER_ZONE.widthPx, SLIDER_ZONE.heightPx,
                    COLOUR_BACKGROUND);
    sPanel.fillRoundRect(SLIDER_TRACK.xPx, SLIDER_TRACK.yPx, SLIDER_TRACK.widthPx,
                         SLIDER_TRACK.heightPx, SLIDER_TRACK.heightPx / 2, COLOUR_PANEL);
    sPanel.fillRoundRect(SLIDER_TRACK.xPx, SLIDER_TRACK.yPx, filledPx, SLIDER_TRACK.heightPx,
                         SLIDER_TRACK.heightPx / 2, COLOUR_ACCENT);
    sPanel.fillCircle(knobX, knobY, SLIDER_KNOB_PX, COLOUR_TEXT);
    sPanel.fillCircle(knobX, knobY, SLIDER_KNOB_PX - 4, COLOUR_ACCENT);
    sSliderShown = percent;
    return true;
}

static bool stepSliderValue(uint8_t /*unused*/) {
    const uint8_t percent = sliderValue();
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%u%%  %.0f V", static_cast<unsigned>(percent),
             static_cast<double>(AMPLIFIER_MAX_VOLTAGE_VAC * percent / 100.0f));
    return updateCell(sSliderValueCell, text, sSliderDragging ? COLOUR_AMBER : COLOUR_TEXT);
}

static bool stepControlNote(uint8_t /*unused*/) {
    if (sArmedButton >= 0) {
        return updateCell(sControlNoteCell, "Tap the button again to confirm", COLOUR_AMBER);
    }
    if (sReplyShown) { return updateCell(sControlNoteCell, sReply, COLOUR_TEXT); }
    if (amplifier::hasVoutOverride()) {
        return updateCell(sControlNoteCell, "Manual drive level (AUTO to release)", COLOUR_AMBER);
    }
    return updateCell(sControlNoteCell, "Drive level set by the state machine", COLOUR_DIM);
}

/** Keeps the last "[OK] ..." or "[ERR] ..." line a command printed. */
class ReplyCapture : public Print {
public:
    size_t write(uint8_t character) override {
        if (character == '\r') { return 1; }
        if (character != '\n') {
            if (lineLength_ < sizeof(line_) - 1) { line_[lineLength_++] = static_cast<char>(character); }
            return 1;
        }
        line_[lineLength_] = '\0';
        lineLength_ = 0;
        if (strncmp(line_, "[OK]", 4) == 0 || strncmp(line_, "[ERR]", 5) == 0) {
            strlcpy(reply_, line_, sizeof(reply_));
        }
        return 1;
    }

    /** @return The reply line, or "" if the command printed none. */
    const char* reply() const { return reply_; }

private:
    char   line_[96]                = "";
    char   reply_[CELL_TEXT_LENGTH] = "";
    size_t lineLength_              = 0;
};

/** Runs a console command, exactly as if it was typed, and shows its reply. */
static void runCommand(const char* line) {
    ReplyCapture capture;
    commands::processWebLine(line, capture);
    strlcpy(sReply, capture.reply(), sizeof(sReply));
    sReplyUntilMs = tick::nowMs() + REPLY_SHOW_MS;
    sReplyShown   = true;
    _Log.printf("Touch command '%s': %s\n", line, sReply);
}

// ─── Pages ────────────────────────────────────────────────────────────────────

/** One value on a page; draw() returns true when it drew something. */
struct DrawStep {
    bool (*draw)(uint8_t argument);
    uint8_t argument;
};

static constexpr DrawStep HEADER_STEPS[] = {
    {stepState, 0}, {stepWifiBars, 0}, {stepWifiText, 0}, {stepClock, 0},
};
static constexpr DrawStep HOME_STEPS[] = {
    {stepTemp, 0}, {stepKelvin, 0}, {stepProgressLabel, 0}, {stepProgressBar, 0},
    {stepRate, 0}, {stepRunTime, 0}, {stepHomeNote, 0}, {stepGauge, 0},
    {stepDrivePercent, 0}, {stepVolts, 0}, {stepAmps, 0}, {stepWatts, 0},
};
static constexpr DrawStep TRENDS_STEPS[] = {
    {stepChartTitle, 0}, {stepChart, 0}, {stepChartRange, 0},
    {stepChartTitle, 1}, {stepChart, 1}, {stepChartRange, 1},
};
static constexpr DrawStep SYSTEM_STEPS[] = {
    {stepTile, 0}, {stepTile, 1}, {stepTile, 2}, {stepTile, 3}, {stepTile, 4},
    {stepTile, 5}, {stepTile, 6}, {stepTile, 7}, {stepTile, 8}, {stepTile, 9},
};
static constexpr DrawStep IMU_STEPS[] = {
    {stepLevel, 0},
    {stepAxisBar, 0}, {stepAxisValue, 0}, {stepAxisBar, 1}, {stepAxisValue, 1},
    {stepAxisBar, 2}, {stepAxisValue, 2},
    {stepAngle, 0}, {stepAngle, 1}, {stepAngle, 2},
    {stepImuFrequency, 0}, {stepImuDetail, 0},
    {stepChartTitle, CHART_VIBRATION}, {stepChart, CHART_VIBRATION},
    {stepChartRange, CHART_VIBRATION},
};
static constexpr DrawStep CONTROL_STEPS[] = {
    {stepButton, 0}, {stepButton, 1}, {stepButton, 2}, {stepButton, 3},
    {stepButton, 4}, {stepButton, 5}, {stepButton, 6},
    {stepSlider, 0}, {stepSliderValue, 0}, {stepControlNote, 0},
};

struct PageLayout {
    void (*drawStatic)();   // fixed labels; nullptr if the page has none
    const DrawStep* steps;
    uint8_t stepCount;
};

template <size_t COUNT>
static constexpr uint8_t countOf(const DrawStep (&)[COUNT]) { return static_cast<uint8_t>(COUNT); }

static constexpr PageLayout PAGES[PAGE_COUNT] = {
    {drawHomeStatic,    HOME_STEPS,    countOf(HOME_STEPS)},
    {nullptr,           TRENDS_STEPS,  countOf(TRENDS_STEPS)},
    {drawSystemStatic,  SYSTEM_STEPS,  countOf(SYSTEM_STEPS)},
    {drawImuStatic,     IMU_STEPS,     countOf(IMU_STEPS)},
    {drawControlStatic, CONTROL_STEPS, countOf(CONTROL_STEPS)},
};

/** Marks everything as not drawn, so the next passes draw it all again. */
static void invalidateAll() {
    TextCell* const cells[] = {
        &sStateCell, &sWifiTextCell, &sClockCell, &sTempCell, &sKelvinCell, &sProgressCell,
        &sRateCell, &sRunTimeCell, &sHomeNoteCell, &sDriveCell, &sVoltsCell, &sAmpsCell,
        &sWattsCell, &sSliderValueCell, &sControlNoteCell, &sImuFrequencyCell, &sImuDetailCell,
    };
    for (TextCell* cell : cells) { cell->drawn = false; }
    for (TextCell& cell : sTileCells) { cell.drawn = false; }
    for (Chart& chart : sCharts) {
        chart.titleCell.drawn = false;
        chart.rangeCell.drawn = false;
        chart.nextColumn      = 0;
    }
    for (Button& button : sButtons) { button.shownLook = -1; }
    for (uint8_t axis = 0; axis < AXIS_COUNT; ++axis) {
        sAxisCells[axis].drawn  = false;
        sAngleCells[axis].drawn = false;
        sAxisShownPx[axis]      = INT16_MIN;
    }
    sLevelShown.xPx  = INT16_MIN;
    sWifiBarsShown   = -1;
    sProgressShownPx = -1;
    sGaugeDrawn      = 0;
    sSliderShown     = -1;
}

/** Blanks rows [topPx, bottomPx) a strip at a time, then redraws what is there. */
static void scheduleRedraw(int16_t topPx, int16_t bottomPx) {
    sClearRowPx = topPx;
    sClearEndPx = bottomPx;
    sStaticStep = 0;
    sPassActive = false;
    sLastPassMs = tick::nowMs() - REFRESH_MS;
    invalidateAll();
}

/** Starts a pass over the page's values on the next service() call. */
static void requestPass() {
    if (!sPassActive) { sLastPassMs = tick::nowMs() - REFRESH_MS; }
}

static void setPage(Page page) {
    if (page == sPage) { return; }
    sPage           = page;
    sPressedButton  = -1;
    sArmedButton    = -1;
    sSliderDragging = false;
    scheduleRedraw(CONTENT_TOP_PX, SCREEN_HEIGHT);
}

// ─── Touch (TSC2046) ──────────────────────────────────────────────────────────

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

bool startTouchCalibration() {
    sCalibrationRun = {};
    sCalibrationRun.active         = true;
    sCalibrationRun.lastActivityMs = tick::nowMs();
    sClearRowPx = 0;
    sClearEndPx = SCREEN_HEIGHT;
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
        sClearRowPx = 0;
        sClearEndPx = SCREEN_HEIGHT;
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

// ─── Touch events ─────────────────────────────────────────────────────────────

static void onPress(Point position) {
    if (position.yPx >= NAV_TOP_PX) {
        setPage(static_cast<Page>(clampTo<int16_t>(position.xPx / NAV_TAB_WIDTH, 0, PAGE_COUNT - 1)));
        return;
    }
    if (sPage != PAGE_CONTROL) { return; }
    for (uint8_t buttonIndex = 0; buttonIndex < BUTTON_COUNT; ++buttonIndex) {
        if (sButtons[buttonIndex].box.contains(position)) { sPressedButton = buttonIndex; }
    }
    if (SLIDER_ZONE.contains(position)) {
        sSliderDragging = true;
        sSliderPending  = display_ui::sliderPercent(position.xPx, SLIDER_TRACK.xPx,
                                                    SLIDER_TRACK.widthPx);
    }
}

static void onDrag(Point position) {
    if (sSliderDragging) {
        sSliderPending = display_ui::sliderPercent(position.xPx, SLIDER_TRACK.xPx,
                                                   SLIDER_TRACK.widthPx);
    }
    // sliding off a button cancels it
    if (sPressedButton >= 0 && !sButtons[sPressedButton].box.contains(position)) {
        sPressedButton = -1;
    }
}

static void onRelease() {
    if (sPressedButton >= 0) {
        const int8_t released = sPressedButton;
        const bool   armed    = (sArmedButton == released);
        sPressedButton = -1;
        sArmedButton   = -1;
        if (sButtons[released].confirm && !armed) {
            sArmedButton  = released;
            sArmedUntilMs = tick::nowMs() + CONFIRM_MS;
        } else {
            runCommand(sButtons[released].command);
        }
    }
    if (sSliderDragging) {
        char line[24];
        snprintf(line, sizeof(line), "set vout %u%%", static_cast<unsigned>(sSliderPending));
        runCommand(line);
        sSliderDragging = false;
    }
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
        onRelease();
        return;
    }
    Point position = sCalibration.toScreen(sRawX, sRawY);
    position.xPx = clampTo<int16_t>(position.xPx, 0, SCREEN_WIDTH - 1);
    position.yPx = clampTo<int16_t>(position.yPx, 0, SCREEN_HEIGHT - 1);
    if (isFirst) {
        onPress(position);
    } else {
        onDrag(position);
    }
}

static void pollTouch() {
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

// ─── Navigation bar ───────────────────────────────────────────────────────────

static void drawNavigation() {
    sPanel.fillRect(0, NAV_TOP_PX, SCREEN_WIDTH, SCREEN_HEIGHT - NAV_TOP_PX, COLOUR_BACKGROUND);
    if (!sCalibrated) {
        drawLabel(52, NAV_TOP_PX + 13, "TAP THE SCREEN TO CALIBRATE TOUCH", COLOUR_AMBER);
        return;
    }
    for (uint8_t page = 0; page < PAGE_COUNT; ++page) {
        const int16_t tabX   = page * NAV_TAB_WIDTH;
        const bool    active = (page == sPage);
        if (active) {
            sPanel.fillRect(tabX, NAV_TOP_PX, NAV_TAB_WIDTH, SCREEN_HEIGHT - NAV_TOP_PX, COLOUR_PANEL);
            sPanel.fillRect(tabX, NAV_TOP_PX, NAV_TAB_WIDTH, 3, COLOUR_ACCENT);
        }
        const int16_t labelWidthPx = static_cast<int16_t>(strlen(PAGE_NAMES[page])) * GLYPH_WIDTH * 2;
        drawLabel(tabX + (NAV_TAB_WIDTH - labelWidthPx) / 2, NAV_TOP_PX + 11, PAGE_NAMES[page],
                  active ? COLOUR_TEXT : COLOUR_DIM, 2);
    }
}

// ─── Module interface ─────────────────────────────────────────────────────────

module::InitStatus init() {
    // the touch controller shares the bus: keep it deselected (strap pin,
    // pulled low at reset)
    sTouch.begin();

    sPanel.init(PANEL_WIDTH, PANEL_HEIGHT);
    applyPanelSettings();
    sPanel.setRotation(ROTATION_LANDSCAPE);
    sPanel.setTextWrap(false);
    sPanel.fillScreen(COLOUR_BACKGROUND);
    setBacklight(true);

    if (sCanvas == nullptr) { sCanvas = new GFXcanvas1(CANVAS_WIDTH, CANVAS_HEIGHT); }
    if (sCanvas == nullptr || sCanvas->getBuffer() == nullptr) {
        _Log.println(F("Display: no memory for the text canvas"));
        return module::MODULE_INIT_UNKNOWN_ERROR;
    }
    sCanvas->setTextWrap(false);

    for (uint8_t axis = 0; axis < AXIS_COUNT; ++axis) {
        sAxisCells[axis]  = {{250, static_cast<int16_t>(AXIS_BAR.yPx - 2 + axis * AXIS_ROW_PITCH),
                              66, 16}, nullptr, 2, Align::Right};
        sAngleCells[axis] = {{static_cast<int16_t>(108 + axis * 70), 113, 66, 16},
                             nullptr, 2, Align::Left};
    }
    for (uint8_t tile = 0; tile < TILE_COUNT; ++tile) {
        sTileCells[tile] = {{tileX(tile), static_cast<int16_t>(tileY(tile) + 11), 148, 16},
                            nullptr, 2, Align::Left};
    }

    sCalibrated     = loadCalibration();
    sCalibrationRun = {};
    sPage           = PAGE_HOME;
    scheduleRedraw(SCREEN_HEIGHT, SCREEN_HEIGHT);   // already blank
    _Log.printf("Display initialised (ST7789V 320x240, touch %s)\n",
                sCalibrated ? "calibrated" : "not calibrated");
    return module::MODULE_INIT_SUCCESS;
}

module::ServiceStatus service() {
    if (sCanvas == nullptr) { return module::MODULE_SERVICE_ERROR; }
    const uint32_t now = tick::nowMs();

    if (static_cast<uint32_t>(now - sLastTouchMs) >= TOUCH_POLL_MS) {
        sLastTouchMs = now;
        pollTouch();
    }
    sampleCharts(now);

    if (sClearRowPx < sClearEndPx) {
        const int16_t rows = clampTo<int16_t>(sClearEndPx - sClearRowPx, 0, CLEAR_STRIP_ROWS);
        sPanel.fillRect(0, sClearRowPx, SCREEN_WIDTH, rows, COLOUR_BACKGROUND);
        sClearRowPx += rows;
        return module::MODULE_SERVICE_OK;
    }

    if (sCalibrationRun.active) {
        if (!sCalibrationRun.targetDrawn) {
            drawCalibrationTarget();
            return module::MODULE_SERVICE_OK;
        }
        if (static_cast<uint32_t>(now - sCalibrationRun.lastActivityMs) > CALIBRATION_TIMEOUT_MS) {
            finishCalibration("timed out, previous calibration kept");
        }
        return module::MODULE_SERVICE_SKIPPED;
    }

    // fixed parts of the screen, once after a clear: navigation bar, then labels
    if (sStaticStep < 2) {
        const PageLayout& layout = PAGES[sPage];
        if (sStaticStep == 0) { drawNavigation(); }
        if (sStaticStep == 1 && layout.drawStatic != nullptr) { layout.drawStatic(); }
        ++sStaticStep;
        return module::MODULE_SERVICE_OK;
    }

    if (!sPassActive) {
        if (static_cast<uint32_t>(now - sLastPassMs) < REFRESH_MS) {
            return module::MODULE_SERVICE_SKIPPED;
        }
        sLastPassMs = now;
        sPassActive = true;
        sPassStep   = 0;
        if (static_cast<uint32_t>(now - sLastWifiMs) >= WIFI_REFRESH_MS || sLastWifiMs == 0) {
            sLastWifiMs = now;
            dashboard::getWifiInfo(sWifi);
        }
        if (sReplyShown && static_cast<int32_t>(now - sReplyUntilMs) >= 0) { sReplyShown = false; }
        if (sArmedButton >= 0 && static_cast<int32_t>(now - sArmedUntilMs) >= 0) { sArmedButton = -1; }
    }

    // one draw per call; a step that drew is asked again, so long items continue
    const PageLayout& layout = PAGES[sPage];
    const uint8_t headerCount = sizeof(HEADER_STEPS) / sizeof(HEADER_STEPS[0]);
    while (sPassStep < headerCount + layout.stepCount) {
        const DrawStep& step = sPassStep < headerCount ? HEADER_STEPS[sPassStep]
                                                       : layout.steps[sPassStep - headerCount];
        if (step.draw(step.argument)) { return module::MODULE_SERVICE_OK; }
        ++sPassStep;
    }
    sPassActive = false;
    return module::MODULE_SERVICE_SKIPPED;
}

} // namespace display
