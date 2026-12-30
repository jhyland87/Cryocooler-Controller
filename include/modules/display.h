/**
 * @file display.h
 * @brief Touch dashboard on the Phoenix 2.4" touch display (ST7789V, 320 x 240).
 *
 * The display sits in the lid of the UCS 125-87-F-GD-D2,4 housing and hangs
 * off the shared SPI bus (CS from the decoder, D/C GPIO48, RESET GPIO46; 4-wire SPI
 * half duplex, so it never drives MISO). Its backlight is switched by the
 * MCP23S08 expander pin GP4, and touch positions come from the TSC2046 on the
 * same bus. Five pages (Home, Trends, System, IMU, Control) are picked from
 * the bar at the bottom; the Control page runs console commands (start, stop,
 * off, clear fault, reboot, shutdown, set vout). See docs/display.md.
 */

#ifndef DISPLAY_H
#define DISPLAY_H

#include "module.h"

namespace display {

/**
 * Reset and initialise the ST7789V with the Phoenix panel settings (datasheet
 * 109921, section 7), turn the backlight on and blank the screen. Loads the touch
 * calibration from NVS.
 * Blocking (reset delays); called from setup() only.
 * @return MODULE_INIT_SUCCESS (the panel cannot be read back), or
 *         MODULE_INIT_UNKNOWN_ERROR if the text canvas could not be allocated.
 */
module::InitStatus init();

/**
 * Read the touch panel and draw at most one changed item of the current page.
 * Returns quickly when nothing is due.
 * @return MODULE_SERVICE_OK after drawing, MODULE_SERVICE_SKIPPED otherwise.
 */
module::ServiceStatus service();

/**
 * Switch the backlight (expander pin GP4) on or off.
 * @param on True to light the panel.
 */
void setBacklight(bool on);

/**
 * True while the panel is touched: TSC2046 PENIRQ low, read through the
 * expander every 250 ms.  PENIRQ is disabled during a conversion, so ignore this
 * around touch reads, and end the last control byte with PD0 = 0 to keep it armed.
 * @return true if the latest expander read saw PENIRQ low.
 * @code
 * if (display::touchPressed()) { ... }
 * @endcode
 */
bool touchPressed();

/**
 * Start the three-tap touch calibration (also started by the first touch when
 * none is stored). The result is saved in NVS; it times out after 30 s.
 * @return true always.
 */
bool startTouchCalibration();

// ── Module interface ──────────────────────────────────────────────────────────

struct Module : ModuleBase<Module> {
    static module::InitStatus    init()    { return _initStatus    = display::init(); }
    static module::ServiceStatus service() { return _serviceStatus = display::service(); }
};

ASSERT_MODULE_INTERFACE(Module);

} // namespace display

#endif // DISPLAY_H
