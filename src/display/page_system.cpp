/**
 * @file page_system.cpp
 * @brief System page: tiles for cooling, supply and amplifier readings.
 */

#include <Fonts/FreeSansBold9pt7b.h>

#include "display_internal.h"
#include "amplifier.h"
#include "config.h"
#include "cooling.h"
#include "sysinfo.h"

namespace display {

static constexpr uint8_t TILE_COUNT       = 12;
static constexpr uint8_t TILE_DASHBOARD   = 10;
static constexpr uint8_t TILE_IP_ADDRESS  = 11;
static constexpr int16_t TILE_ROW_PITCH   = 29;
static constexpr int16_t TILE_TOP_PX      = 30;
static constexpr int16_t TILE_COLUMN_X[2] = {8, 164};
static constexpr const char* TILE_LABELS[TILE_COUNT] = {
    "COOLANT TEMP", "COOLANT FLOW", "FAN", "PUMP", "SUPPLY VOLTAGE",
    "SUPPLY POWER", "DRIVE FREQUENCY", "BACK-EMF", "+/-15 V RAILS", "FREE HEAP",
    "DASHBOARD", "IP ADDRESS",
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
        case 9:
            snprintf(text, sizeof(text), "%lu kB",
                     static_cast<unsigned long>(sysinfo::getFreeHeapBytes() / 1024));
            break;
        case TILE_DASHBOARD:   // the mDNS name, reachable only while on WiFi
            strlcpy(text, wifiInfo().connected ? HOSTNAME ".local" : "--", sizeof(text));
            break;
        default:
            strlcpy(text, wifiInfo().connected ? wifiInfo().ip : "--", sizeof(text));
            break;
    }
    return updateCell(sTileCells[tile], text, colour);
}

static constexpr DrawStep SYSTEM_STEPS[] = {
    {stepTile, 0}, {stepTile, 1}, {stepTile, 2}, {stepTile, 3}, {stepTile, 4},
    {stepTile, 5}, {stepTile, 6}, {stepTile, 7}, {stepTile, 8}, {stepTile, 9},
    {stepTile, TILE_DASHBOARD}, {stepTile, TILE_IP_ADDRESS},
};

static void setupSystem() {
    // 21 rows under the label: room for the font's descenders, clear of the next label
    for (uint8_t tile = 0; tile < TILE_COUNT; ++tile) {
        sTileCells[tile] = {{tileX(tile), static_cast<int16_t>(tileY(tile) + 8), 148, 21},
                            &FreeSansBold9pt7b, 1, Align::Left};
    }
}

static void invalidateSystem() {
    for (TextCell& cell : sTileCells) { cell.drawn = false; }
}

/** Tab icon: a chip with pins on all four sides. */
static void drawSystemIcon(Point centre, uint16_t colour, uint16_t background) {
    for (int16_t pinOffset = -4; pinOffset <= 4; pinOffset += 4) {
        sPanel.fillRect(centre.xPx - 10, centre.yPx + pinOffset - 1, 21, 2, colour);
        sPanel.fillRect(centre.xPx + pinOffset - 1, centre.yPx - 10, 2, 21, colour);
    }
    sPanel.fillRect(centre.xPx - 7, centre.yPx - 7, 15, 15, colour);
    sPanel.fillRect(centre.xPx - 3, centre.yPx - 3, 7, 7, background);
}

const PageDef SYSTEM_PAGE = {
    drawSystemIcon, setupSystem, nullptr, nullptr, invalidateSystem, drawSystemStatic,
    SYSTEM_STEPS, countOf(SYSTEM_STEPS), nullptr, nullptr, nullptr, nullptr,
};

} // namespace display
