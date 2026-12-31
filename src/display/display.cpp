/**
 * @file display.cpp
 * @brief Touch dashboard on the Phoenix 2.4" ST7789V display (TSC2046 touch).
 *
 * Uses Adafruit_ST7789 on the shared Arduino SPI object, so every access is a
 * normal SPI transaction alongside the other devices on the bus. The panel
 * settings after the library's generic init follow Phoenix datasheet 109921
 * section 7 (porch, gate, VCOM and power registers, no display inversion).
 *
 * This file owns the page table, the draw scheduler and the navigation bar; each
 * page is in its own page_*.cpp.
 *
 * service() never draws more than one small item per call: text goes through a
 * 1-bit canvas and is sent as one block, charts and the gauge are drawn a few
 * columns or segments at a time.
 */

#include "display_internal.h"
#include "amplifier.h"
#include "config.h"
#include "gpio_expander.h"
#include "pin_config.h"
#include "tick.h"

namespace display {

LogStream _Log = Log.createChildLogger("display");

static constexpr uint32_t REFRESH_MS       = 250;   // one pass over the page's values
static constexpr uint32_t TOUCH_POLL_MS    = 20;
static constexpr int16_t  CLEAR_STRIP_ROWS = 24;    // rows blanked per service() call

static const PageDef* const PAGES[PAGE_COUNT] = {
    &HOME_PAGE, &TRENDS_PAGE, &SYSTEM_PAGE, &IMU_PAGE, &CONTROL_PAGE, &CONSOLE_PAGE,
};

static Page     sPage           = PAGE_HOME;
static int16_t  sClearRowPx     = 0;      // next row to blank
static int16_t  sClearEndPx     = 0;      // blanking stops here
static uint8_t  sStaticStep     = 0;      // next fixed part of the page to draw
static bool     sPassActive     = false;
static uint8_t  sPassStep       = 0;
static uint32_t sLastPassMs     = 0;
static uint32_t sLastTouchMs    = 0;

bool touchPressed() { return gpio_expander::pinLow(EXPANDER_PIN_TOUCH_IRQ); }

void setBacklight(bool on) {
    gpio_expander::writePin(EXPANDER_PIN_DISP_BL, on);
}

float driveFraction() {
    return clampTo(amplifier::getCommandedVoltage() / AMPLIFIER_MAX_VOLTAGE_VAC, 0.0f, 1.0f);
}

// ─── Pages ────────────────────────────────────────────────────────────────────

const PageDef& currentPageDef() { return *PAGES[sPage]; }

/** Marks everything as not drawn, so the next passes draw it all again. */
static void invalidateAll() {
    invalidateHeader();
    invalidateCharts();
    for (const PageDef* page : PAGES) {
        if (page->invalidate != nullptr) { page->invalidate(); }
    }
}

void scheduleClear(int16_t topPx, int16_t bottomPx) {
    sClearRowPx = topPx;
    sClearEndPx = bottomPx;
}

void scheduleRedraw(int16_t topPx, int16_t bottomPx) {
    scheduleClear(topPx, bottomPx);
    sStaticStep = 0;
    sPassActive = false;
    sLastPassMs = tick::nowMs() - REFRESH_MS;
    invalidateAll();
}

void requestPass() {
    if (!sPassActive) { sLastPassMs = tick::nowMs() - REFRESH_MS; }
}

void setPage(Page page) {
    if (page == sPage) { return; }
    if (currentPageDef().onLeave != nullptr) { currentPageDef().onLeave(); }
    sPage = page;
    scheduleRedraw(CONTENT_TOP_PX, SCREEN_HEIGHT);
}

// ─── Navigation bar ───────────────────────────────────────────────────────────

static void drawNavigation() {
    sPanel.fillRect(0, NAV_TOP_PX, SCREEN_WIDTH, SCREEN_HEIGHT - NAV_TOP_PX, COLOUR_BACKGROUND);
    if (!touchCalibrated()) {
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
        const Point centre = {static_cast<int16_t>(tabX + NAV_TAB_WIDTH / 2),
                              static_cast<int16_t>(NAV_TOP_PX + 18)};
        PAGES[page]->drawIcon(centre, active ? COLOUR_TEXT : COLOUR_DIM,
                              active ? COLOUR_PANEL : COLOUR_BACKGROUND);
    }
}

// ─── Module interface ─────────────────────────────────────────────────────────

module::InitStatus init() {
    // the touch controller shares the bus: keep it deselected (strap pin,
    // pulled low at reset)
    beginTouch();

    initPanel();
    setBacklight(true);

    if (!initCanvas()) {
        _Log.println(F("Display: no memory for the text canvas"));
        return module::MODULE_INIT_UNKNOWN_ERROR;
    }

    for (const PageDef* page : PAGES) {
        if (page->setup != nullptr) { page->setup(); }
    }

    restoreTouchCalibration();
    sPage = PAGE_HOME;
    scheduleRedraw(SCREEN_HEIGHT, SCREEN_HEIGHT);   // already blank
    _Log.printf("Display initialised (ST7789V 320x240, touch %s)\n",
                touchCalibrated() ? "calibrated" : "not calibrated");
    return module::MODULE_INIT_SUCCESS;
}

module::ServiceStatus service() {
    if (!hasCanvas()) { return module::MODULE_SERVICE_ERROR; }
    const uint32_t now = tick::nowMs();

    if (static_cast<uint32_t>(now - sLastTouchMs) >= TOUCH_POLL_MS) {
        sLastTouchMs = now;
        pollTouch();
    }
    sampleCharts(now);
    for (const PageDef* page : PAGES) {
        if (page->background != nullptr) { page->background(now); }
    }

    if (sClearRowPx < sClearEndPx) {
        const int16_t rows = clampTo<int16_t>(sClearEndPx - sClearRowPx, 0, CLEAR_STRIP_ROWS);
        sPanel.fillRect(0, sClearRowPx, SCREEN_WIDTH, rows, COLOUR_BACKGROUND);
        sClearRowPx += rows;
        return module::MODULE_SERVICE_OK;
    }

    if (calibrationActive()) { return serviceCalibration(now); }

    // fixed parts of the screen, once after a clear: navigation bar, then labels
    if (sStaticStep < 2) {
        const PageDef& page = currentPageDef();
        if (sStaticStep == 0) { drawNavigation(); }
        if (sStaticStep == 1 && page.drawStatic != nullptr) { page.drawStatic(); }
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
        refreshWifi(now);
        for (const PageDef* page : PAGES) {
            if (page->onPassStart != nullptr) { page->onPassStart(now); }
        }
    }

    // one draw per call; a step that drew is asked again, so long items continue
    const PageDef& page = currentPageDef();
    while (sPassStep < HEADER_STEP_COUNT + page.stepCount) {
        const DrawStep& step = sPassStep < HEADER_STEP_COUNT
                                   ? HEADER_STEPS[sPassStep]
                                   : page.steps[sPassStep - HEADER_STEP_COUNT];
        if (step.draw(step.argument)) { return module::MODULE_SERVICE_OK; }
        ++sPassStep;
    }
    sPassActive = false;
    return module::MODULE_SERVICE_SKIPPED;
}

} // namespace display
