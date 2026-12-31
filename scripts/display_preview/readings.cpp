/**
 * @file readings.cpp
 * @brief Made-up readings for every module the display asks.
 *
 * DISPLAY_PREVIEW_MANUAL=1 reports a manual drive level (40 %) and fan speed (60 %).
 */

#include <Arduino.h>

#include "amplifier.h"
#include "cold_head.h"
#include "commands.h"
#include "cooling.h"
#include "dashboard.h"
#include "gpio_expander.h"
#include "imu.h"
#include "state_machine.h"
#include "sysinfo.h"

SerialStub Serial;
SPIClass SPI;

static uint32_t sNowMs = 0;

extern "C" uint32_t millis(void) { return sNowMs; }

/** @param nowMs Time the readings are taken at. */
void setPreviewTimeMs(uint32_t nowMs) {
    sNowMs = nowMs;
    tick::update();
}

static float seconds() { return static_cast<float>(sNowMs) / 1000.0f; }

static bool manualLevels() {
    const char* setting = getenv("DISPLAY_PREVIEW_MANUAL");
    return setting != nullptr && strcmp(setting, "1") == 0;
}

static constexpr float MANUAL_DRIVE = 0.40f;
static constexpr float AUTO_DRIVE   = 0.72f;

namespace state_machine {
State getState() { return State::FineCooldown; }
uint32_t getOnStateDuration() { return sNowMs; }
FaultReason getFaultReason() { return FaultReason::None; }
void formatFaultReasons(FaultReason /*reason*/, char* buffer, size_t length) {
    strlcpy(buffer, "", length);
}
} // namespace state_machine

namespace amplifier {
bool hasVoutOverride() { return manualLevels(); }
float getVoutOverride() { return MANUAL_DRIVE; }
float getCommandedVoltage() {
    return (manualLevels() ? MANUAL_DRIVE : AUTO_DRIVE) * AMPLIFIER_MAX_VOLTAGE_VAC;
}
float getLastRmsVoltage() { return getCommandedVoltage() - 0.8f; }
float getLastRmsCurrent() { return 1.12f; }
float getActivePowerWatts() { return 20.0f + seconds() * 0.12f + 3.0f * sinf(seconds() / 25.0f); }
float getFrequency() { return 60.25f; }
float getBackEmfVrms() { return 71.4f; }
bool railFlags(RailFlags& flags) {
    flags = {true, true};
    return true;
}
} // namespace amplifier

namespace cold_head {
bool hasValidTemp() { return true; }
float getLastTempC() { return -40.0f - seconds() * 0.17f + 2.0f * sinf(seconds() / 40.0f); }
float getCoolingRateCPerMin() { return -2.84f; }
float getTargetTempC() { return -195.1f; }
float getTemperatureToPercent() {
    static constexpr float AMBIENT_C = 25.0f;
    return (AMBIENT_C - getLastTempC()) * 100.0f / (AMBIENT_C - getTargetTempC());
}
} // namespace cold_head

namespace cooling {
float getCoolantTemperature() { return 24.6f; }
float getCoolantFlowRate() { return 1.84f; }
uint8_t getFanSpeed() { return manualLevels() ? 153 : 115; }
uint8_t getPumpSpeed() { return 65; }
uint16_t getFanRPM() { return manualLevels() ? 2210 : 1680; }
uint16_t getPumpRPM() { return 3120; }
bool isFanAuto() { return !manualLevels(); }
bool isPumpAuto() { return true; }
} // namespace cooling

namespace imu {
bool isAvailable() { return true; }
bool hasOverstroke() { return false; }
uint32_t getOverstrokeCount() { return 3; }
float getAccelMag() { return 9.81f + 1.6f * sinf(seconds() * 2.3f) * sinf(seconds() / 4.0f); }
} // namespace imu

namespace sysinfo {
float getVoltage() { return 23.94f; }
float getPower() { return 41.3f; }
uint32_t getFreeHeapBytes() { return 187 * 1024; }
} // namespace sysinfo

namespace dashboard {
void getWifiInfo(WifiInfo& info) { info = {true, -61, "192.168.1.50", "Example-Network"}; }
bool isWifiEnabled() { return true; }
} // namespace dashboard

namespace gpio_expander {
bool writePin(uint8_t /*pin*/, bool /*level*/) { return true; }
bool pinLow(uint8_t /*pin*/) { return false; }
} // namespace gpio_expander

namespace commands {
void processWebLine(const char* /*line*/, Print& /*out*/) {}
} // namespace commands
