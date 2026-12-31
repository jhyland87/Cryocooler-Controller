/**
 * @file header.cpp
 * @brief The header drawn on every page: state pill, WiFi and uptime.
 */

#include "display_internal.h"
#include "dashboard.h"
#include "state_machine.h"
#include "tick.h"

namespace display {

static constexpr uint32_t WIFI_REFRESH_MS = 2000;

static uint32_t sLastWifiMs = 0;
static dashboard::WifiInfo sWifi = {};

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
    if (sWifi.connected) {
        // the joined network, cut to what the cell holds
        char name[CELL_TEXT_LENGTH];
        snprintf(name, sizeof(name), "%.*s", sWifiTextCell.box.widthPx / GLYPH_WIDTH, sWifi.ssid);
        return updateCell(sWifiTextCell, name, COLOUR_TEXT);
    }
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

const DrawStep HEADER_STEPS[HEADER_STEP_COUNT] = {
    {stepState, 0}, {stepWifiBars, 0}, {stepWifiText, 0}, {stepClock, 0},
};

void invalidateHeader() {
    sStateCell.drawn    = false;
    sWifiTextCell.drawn = false;
    sClockCell.drawn    = false;
    sWifiBarsShown      = -1;
}

const dashboard::WifiInfo& wifiInfo() { return sWifi; }

void refreshWifi(uint32_t nowMs) {
    if (static_cast<uint32_t>(nowMs - sLastWifiMs) < WIFI_REFRESH_MS && sLastWifiMs != 0) { return; }
    sLastWifiMs = nowMs;
    dashboard::getWifiInfo(sWifi);
}

} // namespace display
