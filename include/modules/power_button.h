/**
 * @file power_button.h
 * @brief Graceful power-off from the LTC2954 push-button controller.
 *
 * INT# (PWR_INT_PIN) is low while the button is held.  A tap is ignored.  Once
 * INT# has been low for POWER_HOLD_MS, this module stops the state machine, waits
 * for the amplitude to ramp to zero, then drives KILL# (PWR_KILL_PIN) low to
 * release the supply.  If the ESP32 is still running POWER_KILL_PULSE_MS later
 * (USB power), KILL# is floated and the module re-arms, so the next press can
 * power the board on.  Holding the button about 3 s cuts power in hardware
 * whatever the firmware is doing.
 */

#ifndef POWER_BUTTON_H
#define POWER_BUTTON_H

#include "module.h"

namespace power_button {

/**
 * Configure the INT# input.
 * @return MODULE_INIT_SUCCESS always.
 */
module::InitStatus init();

/**
 * Time the hold on INT#, then run the power-off sequence.  Does not block.
 * @return MODULE_SERVICE_SKIPPED until the hold is reached, then MODULE_SERVICE_OK.
 */
module::ServiceStatus service();

// ── Module interface ──────────────────────────────────────────────────────────

struct Module : ModuleBase<Module> {
    static module::InitStatus    init()    { return _initStatus    = power_button::init(); }
    static module::ServiceStatus service() { return _serviceStatus = power_button::service(); }
};

ASSERT_MODULE_INTERFACE(Module);

} // namespace power_button

#endif // POWER_BUTTON_H
