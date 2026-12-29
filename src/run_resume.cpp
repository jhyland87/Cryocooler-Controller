/**
 * @file run_resume.cpp
 * @brief NVS "was running" record and the power-up resume (see run_resume.h).
 */

#include "run_resume.h"

#ifdef ARDUINO
#include <esp_system.h>
#include <nvs.h>

#include "amplifier.h"
#include "cold_head.h"
#include "cooling.h"
#include "logger.h"
#include "tick.h"

namespace run_resume {

static LogStream _Log = Log.createChildLogger("run_resume");

static constexpr char NVS_NAMESPACE[] = "run";
static constexpr char RUNNING_KEY[]   = "running";

static bool     sRecorded      = false;  ///< value of the NVS record
static bool     sResumePending = false;
static uint32_t sBeginMs       = 0;

/** @return the saved record; false when nothing is saved. */
static bool loadRecord() {
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle) != ESP_OK) {
        return false;
    }
    uint8_t wasRunning = 0;
    nvs_get_u8(handle, RUNNING_KEY, &wasRunning);
    nvs_close(handle);
    return wasRunning != 0;
}

/** @return true if the record was written and committed. */
static bool saveRecord(bool wasRunning) {
    nvs_handle_t handle;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) {
        return false;
    }
    const bool saved = nvs_set_u8(handle, RUNNING_KEY, wasRunning ? 1 : 0) == ESP_OK &&
                       nvs_commit(handle) == ESP_OK;
    nvs_close(handle);
    return saved;
}

/** @return true if the control modules a start needs are initialised. */
static bool controlModulesReady() {
    return cooling::Module::getInitStatus()   == module::MODULE_INIT_SUCCESS &&
           amplifier::Module::getInitStatus() == module::MODULE_INIT_SUCCESS &&
           cold_head::Module::getInitStatus() == module::MODULE_INIT_SUCCESS;
}

void begin() {
    sBeginMs = tick::nowMs();
    const bool wasRunning = loadRecord();
    // Clear it now so a crash or a failed resume cannot restart the system again.
    if (wasRunning) {
        saveRecord(false);
    }
    sRecorded = false;
    if (!RESUME_AFTER_RESET || !wasRunning) {
        return;
    }
    const esp_reset_reason_t resetReason = esp_reset_reason();
    if (resetReason != ESP_RST_POWERON && resetReason != ESP_RST_BROWNOUT) {
        _Log.println(F("Was running, but not a power-loss reset - staying off"));
        return;
    }
    sResumePending = true;
    _Log.println(F("Was running before power loss - will restart when ready"));
}

void service() {
    if (!RESUME_AFTER_RESET) {
        return;
    }
    const state_machine::State currentState = state_machine::getState();

    if (sResumePending) {
        const bool ready = cold_head::hasValidTemp() && controlModulesReady();
        const Action action = decide(currentState, ready, tick::nowMs() - sBeginMs);
        if (action == Action::Wait) {
            return;
        }
        sResumePending = false;
        if (action == Action::Abandon) {
            _Log.println(F("Restart abandoned - staying as is"));
            return;
        }
        const float tempC = cold_head::getLastTempC();
        _Log.printf("Restarting after power loss (%.2f C)\n", tempC);
        state_machine::start(tempC);
    }

    const bool wanted = shouldRecordRunning(state_machine::isRunning(), state_machine::getState(),
                                            state_machine::getFaultReason(), sRecorded);
    if (wanted == sRecorded) {
        return;
    }
    if (saveRecord(wanted)) {
        sRecorded = wanted;
    }
}

} // namespace run_resume

#endif // ARDUINO
