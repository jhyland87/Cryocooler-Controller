/**
 * @file run_resume.h
 * @brief Optional restart of cooling after a power loss (RESUME_AFTER_RESET).
 *
 * Keeps a "was running" record in NVS flash. At power-up, if the setting is on,
 * the record is set and the reset was a power-on or brown-out, it calls
 * state_machine::start() once the cold-head temperature is valid.
 */

#ifndef RUN_RESUME_H
#define RUN_RESUME_H

#include <stdint.h>
#include "config.h"
#include "state_machine.h"

namespace run_resume {

/** What to do with a pending resume this tick. */
enum class Action : uint8_t {
    Wait,     ///< not ready yet; ask again next tick
    Start,    ///< call state_machine::start()
    Abandon,  ///< give up; stay as the system is
};

/**
 * Decide what a pending resume does.
 * @param currentState FSM state this tick.
 * @param ready        Cold-head temperature valid and control modules initialised.
 * @param elapsedMs    Time since begin().
 * @return Start only from Off when ready; Abandon on a fault, on any state the
 *         operator moved to, or after RESUME_AFTER_RESET_TIMEOUT_MS.
 */
inline Action decide(state_machine::State currentState, bool ready, uint32_t elapsedMs) {
    const bool waitingState = currentState == state_machine::State::Off ||
                              currentState == state_machine::State::Initialize;
    if (!waitingState) {
        return Action::Abandon;
    }
    if (elapsedMs >= RESUME_AFTER_RESET_TIMEOUT_MS) {
        return Action::Abandon;
    }
    if (currentState == state_machine::State::Off && ready) {
        return Action::Start;
    }
    return Action::Wait;
}

/**
 * Whether the "was running" record should be set.
 * A fault clears it, except a low-supply-voltage fault on its own: that is how
 * a power cut looks just before the reset, so the record is kept as it was.
 * @param running     state_machine::isRunning().
 * @param currentState FSM state this tick.
 * @param faultReason Active fault reason (None outside Fault).
 * @param recorded    Current value of the record.
 * @return the value the record should hold.
 */
inline bool shouldRecordRunning(bool running, state_machine::State currentState,
                                state_machine::FaultReason faultReason, bool recorded) {
    if (running) {
        return true;
    }
    const bool lowVoltageFaultOnly =
        currentState == state_machine::State::Fault &&
        faultReason == state_machine::FaultReason::LowSystemVoltage;
    return lowVoltageFaultOnly && recorded;
}

/** Read and clear the record, and arm a resume if allowed. Call once in setup(). */
void begin();

/** Keep the record current and carry out a pending resume. Call every loop(). */
void service();

} // namespace run_resume

#endif // RUN_RESUME_H
