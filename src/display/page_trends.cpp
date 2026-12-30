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

const PageDef TRENDS_PAGE = {
    "PLOT", nullptr, nullptr, nullptr, nullptr, nullptr,
    TRENDS_STEPS, countOf(TRENDS_STEPS), nullptr, nullptr, nullptr, nullptr,
};

} // namespace display
