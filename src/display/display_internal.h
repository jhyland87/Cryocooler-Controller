/**
 * @file display_internal.h
 * @brief What the display's source files share: colours, layout, text cells and
 *        the page interface. Private to src/display.
 */

#ifndef DISPLAY_INTERNAL_H
#define DISPLAY_INTERNAL_H

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>

#include "dashboard.h"
#include "display.h"
#include "display_ui.h"
#include "logger.h"

namespace display {

using display_ui::Point;
using display_ui::Rect;

// ─── Screen and colours ───────────────────────────────────────────────────────

constexpr int16_t  SCREEN_WIDTH       = 320;
constexpr int16_t  SCREEN_HEIGHT      = 240;

/** RGB888 to the panel's RGB565. */
constexpr uint16_t rgb565(uint8_t red, uint8_t green, uint8_t blue) {
    return static_cast<uint16_t>(((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3));
}

constexpr uint16_t COLOUR_BACKGROUND = rgb565(8, 12, 20);
constexpr uint16_t COLOUR_PANEL      = rgb565(30, 40, 58);
constexpr uint16_t COLOUR_TEXT       = rgb565(240, 244, 250);
constexpr uint16_t COLOUR_DIM        = rgb565(125, 140, 165);
constexpr uint16_t COLOUR_ACCENT     = rgb565(0, 200, 255);
constexpr uint16_t COLOUR_COLD       = rgb565(60, 130, 255);
constexpr uint16_t COLOUR_COLD_FILL  = rgb565(10, 40, 90);
constexpr uint16_t COLOUR_GREEN      = rgb565(40, 210, 110);
constexpr uint16_t COLOUR_GREEN_FILL = rgb565(6, 56, 30);
constexpr uint16_t COLOUR_AMBER      = rgb565(255, 170, 30);
constexpr uint16_t COLOUR_AMBER_FILL = rgb565(80, 48, 0);
constexpr uint16_t COLOUR_RED        = rgb565(240, 60, 60);
constexpr uint16_t COLOUR_GREY       = rgb565(90, 98, 112);
constexpr uint16_t COLOUR_GRID       = rgb565(45, 56, 76);

// ─── Layout ───────────────────────────────────────────────────────────────────

constexpr int16_t CONTENT_TOP_PX = 26;
constexpr int16_t NAV_TOP_PX     = 206;
constexpr int16_t NAV_TAB_WIDTH  = 53;   // six tabs; an icon fits in 24 x 20 px
constexpr uint8_t GLYPH_WIDTH    = 6;   // built-in font, per text size step
constexpr uint8_t GLYPH_HEIGHT   = 8;

enum Page : uint8_t { PAGE_HOME, PAGE_TRENDS, PAGE_SYSTEM, PAGE_IMU, PAGE_CONTROL, PAGE_CONSOLE,
                      PAGE_COUNT };

template <typename Value>
constexpr Value clampTo(Value value, Value lowest, Value highest) {
    return value < lowest ? lowest : (value > highest ? highest : value);
}

// ─── Panel and text cells (panel.cpp) ─────────────────────────────────────────

extern Adafruit_ST7789 sPanel;

/** Initialises the ST7789V with the panel settings and blanks the screen. Blocking. */
void initPanel();

/** Allocates the 1-bit canvas text is rendered into. @return false if out of memory. */
bool initCanvas();

/** @return true once initCanvas() has created the canvas object. */
bool hasCanvas();

enum class Align : uint8_t { Left, Centre, Right };

constexpr size_t CELL_TEXT_LENGTH = 56;   // a console row is 52 characters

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

/**
 * Draws @p text into the cell if it differs from what is shown.
 * @param cell        Cell to draw.
 * @param text        New text.
 * @param colour      Text colour.
 * @param background  Box colour.
 * @return true if drawn.
 */
bool updateCell(TextCell& cell, const char* text, uint16_t colour,
                uint16_t background = COLOUR_BACKGROUND);

/**
 * Prints a fixed label straight to the panel in the built-in font.
 * @param xPx, yPx  Top left of the text.
 * @param text      Label.
 * @param colour    Text colour.
 * @param textSize  Built-in font scale.
 */
void drawLabel(int16_t xPx, int16_t yPx, const char* text, uint16_t colour, uint8_t textSize = 1);

/**
 * "%.1f"-style formatting that shows a missing (NaN) reading as dashes.
 * @param text    Output buffer.
 * @param length  Size of @p text.
 * @param format  printf format for one float.
 * @param value   Reading.
 */
void formatReading(char* text, size_t length, const char* format, float value);

/**
 * Formats a duration as HH:MM:SS.
 * @param text        Output buffer.
 * @param length      Size of @p text.
 * @param durationMs  Duration.
 */
void formatDuration(char* text, size_t length, uint32_t durationMs);

// ─── Pages ────────────────────────────────────────────────────────────────────

/** One value on a page; draw() returns true when it drew something. */
struct DrawStep {
    bool (*draw)(uint8_t argument);
    uint8_t argument;
};

template <size_t COUNT>
constexpr uint8_t countOf(const DrawStep (&)[COUNT]) { return static_cast<uint8_t>(COUNT); }

/** One screen: the main file draws and feeds whichever is showing. Unused hooks are nullptr. */
struct PageDef {
    void          (*drawIcon)(Point centre, uint16_t colour, uint16_t background);  // navigation tab
    void          (*setup)();                    // once from init()
    void          (*background)(uint32_t nowMs); // every service(), showing or not
    void          (*onPassStart)(uint32_t nowMs); // when a redraw pass starts, showing or not
    void          (*invalidate)();               // mark everything on the page as not drawn
    void          (*drawStatic)();               // fixed labels and frames
    const DrawStep* steps;
    uint8_t         stepCount;
    bool          (*onPress)(Point position);    // true if a control was hit
    void          (*onDrag)(Point position);
    void          (*onRelease)();
    void          (*onLeave)();                  // another page is about to show
};

extern const PageDef HOME_PAGE;
extern const PageDef TRENDS_PAGE;
extern const PageDef SYSTEM_PAGE;
extern const PageDef IMU_PAGE;
extern const PageDef CONTROL_PAGE;
extern const PageDef CONSOLE_PAGE;

// ─── Main file (display.cpp) ──────────────────────────────────────────────────

extern LogStream _Log;

/** @return Drive level the amplifier is commanded to, 0 to 1. */
float driveFraction();

/** @return The page showing. */
const PageDef& currentPageDef();

/** @param page Page to show; does nothing if it already is. */
void setPage(Page page);

/** Starts a pass over the page's values on the next service() call. */
void requestPass();

/**
 * Blanks rows [topPx, bottomPx) a strip per service() call.
 * @param topPx, bottomPx  Rows to blank.
 */
void scheduleClear(int16_t topPx, int16_t bottomPx);

/**
 * Blanks rows [topPx, bottomPx) a strip at a time, then redraws what is there.
 * @param topPx, bottomPx  Rows to blank.
 */
void scheduleRedraw(int16_t topPx, int16_t bottomPx);

// ─── Header (header.cpp) ──────────────────────────────────────────────────────

constexpr uint8_t HEADER_STEP_COUNT = 4;
extern const DrawStep HEADER_STEPS[HEADER_STEP_COUNT];

/** Marks the header as not drawn. */
void invalidateHeader();

/** @param nowMs Time now; re-reads the WiFi state when it is due. */
void refreshWifi(uint32_t nowMs);

/** @return The WiFi link as last read by refreshWifi(). */
const dashboard::WifiInfo& wifiInfo();

// ─── Charts (charts.cpp) ──────────────────────────────────────────────────────

constexpr uint8_t CHART_COUNT     = 3;
constexpr uint8_t CHART_VIBRATION = 2;

/** @param nowMs Time now; adds a sample to every chart whose period has passed. */
void sampleCharts(uint32_t nowMs);

/** Marks the charts as not drawn. */
void invalidateCharts();

/** Draw steps for one chart. @param chartIndex 0 to CHART_COUNT - 1. @return true if drawn. */
bool stepChartTitle(uint8_t chartIndex);
bool stepChartRange(uint8_t chartIndex);
bool stepChart(uint8_t chartIndex);

// ─── Touch (touch.cpp) ────────────────────────────────────────────────────────

/** Deselects the touch controller. */
void beginTouch();

/** Loads the stored calibration and ends any calibration run. */
void restoreTouchCalibration();

/** @return true once a touch calibration is in use. */
bool touchCalibrated();

/** Reads the panel once and passes a debounced touch on. */
void pollTouch();

/** @return true while the three-tap calibration is running. */
bool calibrationActive();

/** @param nowMs Time now. @return MODULE_SERVICE_OK after drawing a cross. */
module::ServiceStatus serviceCalibration(uint32_t nowMs);

} // namespace display

#endif // DISPLAY_INTERNAL_H
