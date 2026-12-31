/**
 * @file preview.cpp
 * @brief Draws each display page with the firmware's code and dumps it as raw RGB565.
 *
 * Usage: preview <output folder> <suffix> <page name>...
 */

#include <string>

#include "display_internal.h"

void setPreviewTimeMs(uint32_t nowMs);

namespace {

constexpr const char* PAGE_NAMES[display::PAGE_COUNT] = {"home", "plot", "sys", "imu", "ctrl", "log"};
constexpr uint32_t HISTORY_MS      = 640000;  // fills the 10 minute charts
constexpr uint32_t HISTORY_STEP_MS = 100;
constexpr uint32_t MAX_DRAW_CALLS  = 5000;

uint32_t sNowMs = 0;

/** Advances the clock and lets the display do one step. */
module::ServiceStatus step(uint32_t elapsedMs) {
    sNowMs += elapsedMs;
    setPreviewTimeMs(sNowMs);
    return display::service();
}

void writeLog() {
    static LogStream commandsLog  = Log.createChildLogger("commands");
    static LogStream coldHeadLog  = Log.createChildLogger("cold_head");
    static LogStream coolingLog   = Log.createChildLogger("cooling");
    static LogStream amplifierLog = Log.createChildLogger("amplifier");
    Log.println("State -> Idle");
    commandsLog.println("received > start");
    Log.println("[OK] Process started");
    Log.println("State -> CoarseCooldown");
    coldHeadLog.println("Cold head -41.20 C");
    coolingLog.println("WARN: coolant flow low (0.82 L/min)");
    amplifierLog.println("Back-EMF 61.3 V at 60.25 Hz, commanded 74 percent of maximum, power 96.1 W");
    Log.println("[ERR] Unknown command 'strat'");
    Log.println("State -> FineCooldown");
    coldHeadLog.println("Cold head -148.08 C");
}

/** @return true once @p page is completely drawn. */
bool drawPage(display::Page page) {
    // leave the page first, so it is cleared and drawn from scratch
    display::setPage(page == display::PAGE_HOME ? display::PAGE_CONSOLE : display::PAGE_HOME);
    display::setPage(page);
    for (uint32_t call = 0; call < MAX_DRAW_CALLS; ++call) {
        if (step(1) == module::MODULE_SERVICE_SKIPPED) { return true; }
    }
    return false;
}

bool savePixels(const std::string& path) {
    FILE* file = fopen(path.c_str(), "wb");
    if (file == nullptr) { return false; }
    constexpr size_t PIXEL_COUNT = static_cast<size_t>(display::SCREEN_WIDTH) * display::SCREEN_HEIGHT;
    const size_t written = fwrite(display::sPanel.pixels(), sizeof(uint16_t), PIXEL_COUNT, file);
    return fclose(file) == 0 && written == PIXEL_COUNT;
}

} // namespace

int main(int argumentCount, char** arguments) {
    if (argumentCount < 4) {
        fprintf(stderr, "usage: preview <output folder> <suffix> <page name>...\n");
        return 1;
    }
    setPreviewTimeMs(sNowMs);
    if (display::init() != module::MODULE_INIT_SUCCESS) { return 1; }
    writeLog();
    while (sNowMs < HISTORY_MS) { step(HISTORY_STEP_MS); }

    for (int argument = 3; argument < argumentCount; ++argument) {
        uint8_t page = 0;
        while (page < display::PAGE_COUNT && strcmp(arguments[argument], PAGE_NAMES[page]) != 0) { ++page; }
        if (page == display::PAGE_COUNT || !drawPage(static_cast<display::Page>(page))) {
            fprintf(stderr, "could not draw page '%s'\n", arguments[argument]);
            return 1;
        }
        const std::string path =
            std::string(arguments[1]) + "/" + PAGE_NAMES[page] + arguments[2] + ".rgb565";
        if (!savePixels(path)) {
            fprintf(stderr, "could not write %s\n", path.c_str());
            return 1;
        }
    }
    return 0;
}
