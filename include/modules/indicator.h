/**
 * @file indicator.h
 * @brief FAULT and READY indicator control
 *
 * Drives the on-board WS2812B-2020 RGB LED according to the system state table:
 *
 *   State  | FAULT IND          | READY IND
 *   -------|--------------------|-----------------------
 *   0 Init | AMBER (momentary)  | AMBER (momentary)
 *   1 Idle | ON RED             | OFF
 *   2 Crse | Flash fast RED     | OFF
 *   3 Fine | Flash fast RED     | Flash slow GREEN
 *   4 Over | Flash fast RED     | Flash fast GREEN
 *   5 Sett | Flash fast RED     | Flash fast GREEN
 *   6 Base | OFF                | ON GREEN
 *   7 Oper | OFF                | ON GREEN
 *   8 Flt  | ON RED             | OFF
 *
 * After init() the LED first runs a startup sequence (blue, cyan, magenta,
 * white, INDICATOR_STARTUP_STEP_MS each); the state colours follow it.
 *
 * Flash fast = 2 Hz (INDICATOR_FLASH_FAST_PERIOD_MS)
 * Flash slow = 1 Hz (INDICATOR_FLASH_SLOW_PERIOD_MS)
 *
 * All timing is non-blocking; call update() every loop.
 */

#ifndef INDICATOR_H
#define INDICATOR_H

#include <stdint.h>
#include "module.h"
#include "tick.h"

namespace indicator {

/** Single-indicator display modes. */
enum class Mode : uint8_t {
    Off,
    SolidRed,
    SolidGreen,
    SolidAmber,
    FlashFastRed,
    FlashSlowRed,
    FlashFastGreen,
    FlashSlowGreen,
};

/**
 * Initialize the WS2812 driver and arm the startup colour sequence.
 * Must be called once in setup().
 * @return MODULE_INIT_SUCCESS always.
 */
module::InitStatus init();

/**
 * Set the desired display mode for the FAULT indicator.
 */
void setFaultMode(Mode mode);

/**
 * Set the desired display mode for the READY indicator.
 */
void setReadyMode(Mode mode);

/**
 * Service the indicator state machine.
 * Must be called every loop iteration (non-blocking).
 * Reads tick::nowMs() internally.
 */
void update();

/**
 * Return true if the FAULT (red) LED is currently lit this tick.
 * Accounts for flash modes — returns the instantaneous on/off state.
 * Only valid after update() has been called for the current tick.
 */
bool isFaultOn();

/**
 * Return true if the READY (green) LED is currently lit this tick.
 * Accounts for flash modes — returns the instantaneous on/off state.
 * Only valid after update() has been called for the current tick.
 */
bool isReadyOn();

// ── Module interface ──────────────────────────────────────────────────────────

#ifdef ARDUINO
struct Module : ModuleBase<Module> {
    static module::InitStatus init() { return _initStatus = indicator::init(); }
    /** Calls indicator::update() — must be called every loop tick. */
    static module::ServiceStatus service() { indicator::update(); return _serviceStatus = module::MODULE_SERVICE_OK; }
};

ASSERT_MODULE_INTERFACE(Module);
#endif // ARDUINO

} // namespace indicator

#endif // INDICATOR_H
