/**
 * @file charts.cpp
 * @brief The scrolling charts shared by the Trends and IMU pages.
 */

#include "display_internal.h"
#include "amplifier.h"
#include "cold_head.h"
#include "imu.h"

namespace display {

static constexpr uint32_t TREND_SAMPLE_MS     = 2000;  // 304 columns = about 10 minutes
static constexpr uint32_t VIBRATION_SAMPLE_MS = 200;   // 304 columns = about 1 minute

static constexpr int16_t PLOT_WIDTH_PX         = 304;
static constexpr int16_t PLOT_HEIGHT_PX        = 72;   // trend plots
static constexpr int16_t PLOT_HEIGHT_MAX_PX    = 100;  // tallest plot (vibration)
static constexpr int16_t PLOT_GRID_ROWS_PX     = 24;
static constexpr int16_t PLOT_GRID_COLUMNS_PX  = 4;    // dot pitch along a grid line
static constexpr int16_t PLOT_COLUMNS_PER_STEP = 38;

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
     {{8, 28, 150, 10}, nullptr, 1, Align::Left}, {{160, 28, 152, 10}, nullptr, 1, Align::Right}},
    {"POWER", "%.1f W", "10 min", amplifier::getActivePowerWatts, TREND_SAMPLE_MS,
     {8, 130, PLOT_WIDTH_PX, PLOT_HEIGHT_PX}, 5.0f,
     COLOUR_AMBER, COLOUR_AMBER_FILL,
     {{8, 118, 150, 10}, nullptr, 1, Align::Left}, {{160, 118, 152, 10}, nullptr, 1, Align::Right}},
    {"VIBRATION", "%.2f m/s2", "1 min", readVibration, VIBRATION_SAMPLE_MS,
     {8, 102, PLOT_WIDTH_PX, PLOT_HEIGHT_MAX_PX}, 1.0f,
     COLOUR_GREEN, COLOUR_GREEN_FILL,
     {{8, 90, 150, 10}, nullptr, 1, Align::Left}, {{160, 90, 152, 10}, nullptr, 1, Align::Right}},
};

/** Adds a sample to every chart whose period has passed. */
void sampleCharts(uint32_t nowMs) {
    for (Chart& chart : sCharts) {
        if (static_cast<uint32_t>(nowMs - chart.lastSampleMs) < chart.samplePeriodMs) { continue; }
        chart.lastSampleMs = nowMs;
        chart.history.push(chart.read());
        chart.nextColumn = 0;
    }
}

void invalidateCharts() {
    for (Chart& chart : sCharts) {
        chart.titleCell.drawn = false;
        chart.rangeCell.drawn = false;
        chart.nextColumn      = 0;
    }
}

bool stepChartTitle(uint8_t chartIndex) {
    Chart& chart = sCharts[chartIndex];
    const size_t count = chart.history.size();
    char value[16];
    formatReading(value, sizeof(value), chart.valueFormat,
                  count == 0 ? NAN : chart.history.at(count - 1));
    char text[CELL_TEXT_LENGTH];
    snprintf(text, sizeof(text), "%s  %s", chart.title, value);
    return updateCell(chart.titleCell, text, chart.lineColour);
}

bool stepChartRange(uint8_t chartIndex) {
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
bool stepChart(uint8_t chartIndex) {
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
    uint16_t columnPixels[PLOT_HEIGHT_MAX_PX];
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

} // namespace display
