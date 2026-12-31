/**
 * @file page_trends.cpp
 * @brief Trends page: cold head temperature and power charts.
 */

#include "display_internal.h"

namespace display {

static constexpr DrawStep TRENDS_STEPS[] = {
    {stepChartTitle, 0}, {stepChart, 0}, {stepChartRange, 0},
    {stepChartTitle, 1}, {stepChart, 1}, {stepChartRange, 1},
};

/** Tab icon: chart axes with a rising line. */
static void drawTrendsIcon(Point centre, uint16_t colour, uint16_t /*background*/) {
    sPanel.fillRect(centre.xPx - 11, centre.yPx - 9, 2, 19, colour);
    sPanel.fillRect(centre.xPx - 11, centre.yPx + 8, 22, 2, colour);
    static constexpr Point LINE[] = {{-7, 4}, {-2, -3}, {2, 1}, {9, -8}};
    for (uint8_t pointIndex = 1; pointIndex < 4; ++pointIndex) {
        for (int16_t thickness = 0; thickness < 2; ++thickness) {
            sPanel.drawLine(centre.xPx + LINE[pointIndex - 1].xPx,
                            centre.yPx + LINE[pointIndex - 1].yPx + thickness,
                            centre.xPx + LINE[pointIndex].xPx,
                            centre.yPx + LINE[pointIndex].yPx + thickness, colour);
        }
    }
}

const PageDef TRENDS_PAGE = {
    drawTrendsIcon, nullptr, nullptr, nullptr, nullptr, nullptr,
    TRENDS_STEPS, countOf(TRENDS_STEPS), nullptr, nullptr, nullptr, nullptr,
};

} // namespace display
