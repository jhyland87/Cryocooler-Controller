/**
 * @file page_home.cpp
 * @brief Home page: cold head temperature, cooldown progress and drive gauge.
 */

#include <Fonts/FreeSansBold24pt7b.h>

#include "display_internal.h"
#include "amplifier.h"
#include "cold_head.h"
#include "state_machine.h"

namespace display {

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

static constexpr DrawStep HOME_STEPS[] = {
    {stepTemp, 0}, {stepKelvin, 0}, {stepProgressLabel, 0}, {stepProgressBar, 0},
    {stepRate, 0}, {stepRunTime, 0}, {stepHomeNote, 0}, {stepGauge, 0},
    {stepDrivePercent, 0}, {stepVolts, 0}, {stepAmps, 0}, {stepWatts, 0},
};

static void invalidateHome() {
    TextCell* const cells[] = {
        &sTempCell, &sKelvinCell, &sProgressCell, &sRateCell, &sRunTimeCell, &sHomeNoteCell,
        &sDriveCell, &sVoltsCell, &sAmpsCell, &sWattsCell,
    };
    for (TextCell* cell : cells) { cell->drawn = false; }
    sProgressShownPx = -1;
    sGaugeDrawn      = 0;
}

/** Tab icon: a house. */
static void drawHomeIcon(Point centre, uint16_t colour, uint16_t background) {
    sPanel.fillTriangle(centre.xPx - 11, centre.yPx - 1, centre.xPx, centre.yPx - 10,
                        centre.xPx + 11, centre.yPx - 1, colour);
    sPanel.fillRect(centre.xPx - 7, centre.yPx - 1, 15, 10, colour);
    sPanel.fillRect(centre.xPx - 2, centre.yPx + 3, 5, 6, background);   // door
}

const PageDef HOME_PAGE = {
    drawHomeIcon, nullptr, nullptr, nullptr, invalidateHome, drawHomeStatic,
    HOME_STEPS, countOf(HOME_STEPS), nullptr, nullptr, nullptr, nullptr,
};

} // namespace display
