/**
 * @file page_imu.cpp
 * @brief IMU page: overstroke interrupt and the vibration chart.
 */

#include "display_internal.h"
#include "imu.h"

namespace display {

static constexpr uint32_t INTERRUPT_SHOW_MS = 3000;  // how long a new interrupt stays red

static TextCell sInterruptCell      = {{8, 40, 196, 40}, nullptr, 2, Align::Centre};
static TextCell sInterruptCountCell = {{212, 40, 100, 40}, nullptr, 3, Align::Right};
static uint32_t sInterruptCountSeen = 0;
static uint32_t sInterruptShownAtMs = 0;
static bool     sInterruptLit       = false;

static void drawImuStatic() {
    drawLabel(8, 28, "OVERSTROKE INTERRUPT", COLOUR_DIM);
    drawLabel(282, 28, "COUNT", COLOUR_DIM);
}

/** Notes a new interrupt even off the IMU page; the firmware's own flag clears too fast to see. */
static void trackInterrupt(uint32_t nowMs) {
    const uint32_t count = imu::getOverstrokeCount();
    if (count != sInterruptCountSeen) {
        sInterruptCountSeen = count;
        sInterruptShownAtMs = nowMs;
        sInterruptLit       = true;
    }
    if (sInterruptLit && static_cast<uint32_t>(nowMs - sInterruptShownAtMs) > INTERRUPT_SHOW_MS) {
        sInterruptLit = false;
    }
}

static bool stepInterrupt(uint8_t /*unused*/) {
    if (!imu::isAvailable()) {
        return updateCell(sInterruptCell, "IMU NOT FOUND", COLOUR_AMBER, COLOUR_PANEL);
    }
    if (sInterruptLit || imu::hasOverstroke()) {
        return updateCell(sInterruptCell, "TRIGGERED", COLOUR_TEXT, COLOUR_RED);
    }
    return updateCell(sInterruptCell, "NOT TRIGGERED", COLOUR_GREEN, COLOUR_PANEL);
}

static bool stepInterruptCount(uint8_t /*unused*/) {
    char text[CELL_TEXT_LENGTH];
    if (imu::isAvailable()) {
        snprintf(text, sizeof(text), "%lu", static_cast<unsigned long>(imu::getOverstrokeCount()));
    } else {
        strlcpy(text, "--", sizeof(text));
    }
    return updateCell(sInterruptCountCell, text, COLOUR_TEXT);
}

static constexpr DrawStep IMU_STEPS[] = {
    {stepInterrupt, 0}, {stepInterruptCount, 0},
    {stepChartTitle, CHART_VIBRATION}, {stepChart, CHART_VIBRATION},
    {stepChartRange, CHART_VIBRATION},
};

static void invalidateImu() {
    sInterruptCell.drawn      = false;
    sInterruptCountCell.drawn = false;
}

/** Tab icon: a vibration pulse. */
static void drawImuIcon(Point centre, uint16_t colour, uint16_t /*background*/) {
    static constexpr Point PULSE[] = {{-11, 0}, {-6, 0}, {-3, -9}, {1, 9}, {4, -5}, {6, 0}, {11, 0}};
    for (uint8_t pointIndex = 1; pointIndex < 7; ++pointIndex) {
        for (int16_t thickness = 0; thickness < 2; ++thickness) {
            sPanel.drawLine(centre.xPx + PULSE[pointIndex - 1].xPx + thickness,
                            centre.yPx + PULSE[pointIndex - 1].yPx,
                            centre.xPx + PULSE[pointIndex].xPx + thickness,
                            centre.yPx + PULSE[pointIndex].yPx, colour);
        }
    }
}

const PageDef IMU_PAGE = {
    drawImuIcon, nullptr, trackInterrupt, nullptr, invalidateImu, drawImuStatic,
    IMU_STEPS, countOf(IMU_STEPS), nullptr, nullptr, nullptr, nullptr,
};

} // namespace display
