/**
 * @file commands.cpp
 * @brief Generic command dispatcher — source: Serial.
 *
 * processLine() is transport-agnostic: it accepts any Print& as the response
 * sink, so the command table can be driven by serial input or unit tests.
 *
 * service() handles the Serial-specific accumulation (non-blocking).
 */

#ifdef ARDUINO
#  include <Arduino.h>
#else
#  include <cstdio>
#  include <cstring>
#  include <cctype>
#  include <strings.h>  // strcasecmp
#  include "Arduino.h"  // native stub — provides millis() and Print
#endif

#include "commands.h"
#include "conversions.h"
#include "state_machine.h"
#include "state_machine_history.h"
#include "telemetry.h"
#include "cold_head.h"
//#include "rms.h"
//#include "dac.h"
#include "indicator.h"
#include "cooling.h"
#include "config.h"
#include "dashboard.h"
#include "wifi_credentials.h"
#include "web_auth.h"
#ifdef ARDUINO
#include <WiFi.h>
#include <esp_ota_ops.h>  // esp_app_desc_t lives here on IDF 5.1.x
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "mock_commands.h"
#include "amplifier.h"
#include "sensor_mock.h"
#include "ota.h"
#include "compressor.h"
#include "hardware.h"
#include "imu.h"
#include "sysinfo.h"
#include "espnow.h"
#endif
#include "logger.h"
#include "spi_device.h"

namespace commands {

// ─── Line buffer (serial accumulator) ────────────────────────────────────────

static constexpr uint8_t  maxLineLen       = 80;
static constexpr uint32_t commandTimeoutMs = 100;  ///< dispatch after this many ms with no new byte

static char     lineBuf[maxLineLen + 1];
static uint8_t  lineLen    = 0;
static uint32_t lastCharMs = 0;  ///< millis() of the most recently buffered printable byte

#ifdef ARDUINO
// ─── OTA confirmation state ───────────────────────────────────────────────────
//
// 'update image' sets this flag and prompts the user to type 'yes'.
// processLine() intercepts the next non-empty input while the flag is set:
//   • "yes" → print the OTA URL and arm the endpoint
//   • anything else → cancel and reset
//
// The flag is per-session (not persisted across reboots).

static bool s_awaitingUpdateConfirm = false;

// The loop task, the only one allowed to run commands: they reach the SPI bus.
static TaskHandle_t s_commandTask = nullptr;
#endif

// ─── Hidden prompt state ──────────────────────────────────────────────────────
//
// 'wifi set <ssid>', 'dashboard password' and 'ota password' set this.
// processLine() takes the next line as the secret before the echo, so it never
// reaches the log.

enum class SecretPrompt : uint8_t { None, WifiPassphrase, DashboardPassword, OtaPassword };

static constexpr uint32_t secretPromptTimeoutMs = 60000;

static SecretPrompt s_secretPrompt        = SecretPrompt::None;
static uint32_t     s_secretPromptStartMs = 0;
static char         s_pendingWifiSsid[wifi_credentials::SSID_MAX_CHARS + 1];

/** Start waiting for a secret on the next line. */
static void openSecretPrompt(SecretPrompt prompt) {
    s_secretPrompt        = prompt;
    s_secretPromptStartMs = millis();
}

/** @return true once a pending hidden prompt has run out of time. */
static bool secretPromptExpired() {
    return s_secretPrompt != SecretPrompt::None &&
           (millis() - s_secretPromptStartMs) >= secretPromptTimeoutMs;
}

// ─── Command handler type and dispatch table ──────────────────────────────────

// args: everything after the command name (leading whitespace stripped).
// Empty string ("") when no argument was provided.
using HandlerFn = void (*)(const char* args, Print& out);

struct Command {
    const char* name;
    HandlerFn   handler;
    const char* help;
};

// Forward declaration so handleHelp can reference commands[] below.
static void handleHelp(const char* args, Print& out);

// ─── Individual command handlers ──────────────────────────────────────────────

static void handleStart(const char* /*args*/, Print& out) {
    if (state_machine::isRunning()) {
        out.println(F("[ERR] Already running"));
        return;
    }
    if (state_machine::getState() != state_machine::State::Idle &&
        state_machine::getState() != state_machine::State::Off) {
        out.println(F("[ERR] Cannot start: not in Idle or Off state"));
        return;
    }

#ifdef ARDUINO
    // Use mock temperature when active so the FSM picks the right entry
    // state (coarse vs fine vs settle) even without real hardware.
    const float tempC = sensor_mock::isActive()
                            ? sensor_mock::get().tempC
                            : cold_head::getLastTempC();
    state_machine::start(tempC);
#else
    state_machine::start();
#endif
    out.println(F("[OK] Process started"));
}

#ifdef ARDUINO

/**
 * Helper: check if a whitespace-delimited token list contains a given name.
 * Returns true if `name` appears as an exact whitespace-separated token in `args`.
 */
static bool argsContain(const char* args, const char* name) {
    const size_t nameLen = strlen(name);
    const char* cursor = args;
    while (*cursor) {
        while (*cursor == ' ' || *cursor == '\t') ++cursor;
        if (*cursor == '\0') break;
        const char* start = cursor;
        while (*cursor && *cursor != ' ' && *cursor != '\t') ++cursor;
        if (static_cast<size_t>(cursor - start) == nameLen &&
            strncmp(start, name, nameLen) == 0) {
            return true;
        }
    }
    return false;
}

static void handleReinit(const char* args, Print& out) {
    // Allow reinit only from safe non-running states.  If the process is
    // actively running the operator should stop it first to allow a clean
    // shutdown ramp before re-initialising hardware.
    // Initialize is also allowed so a failed startup (stuck in Initialize
    // because a hardware module was missing) can be retried without having
    // to issue an 'off' command first.
    const auto currentState = state_machine::getState();
    if (currentState != state_machine::State::Off        &&
        currentState != state_machine::State::Idle       &&
        currentState != state_machine::State::Initialize &&
        currentState != state_machine::State::Fault) {
        char buf[80];
        snprintf(buf, sizeof(buf),
                 "[ERR] Cannot reinit while in %s - stop the system first",
                 state_machine::stateName(currentState));
        out.println(buf);
        return;
    }

    // If no arguments, do a full reinit (all control modules via the FSM).
    if (*args == '\0') {
        state_machine::reinit();
        char buf[72];
        snprintf(buf, sizeof(buf), "[OK] Reinitializing all - state: %s | mock: %s",
                 state_machine::stateName(state_machine::getState()),
                 sensor_mock::isActive() ? "ACTIVE" : "inactive");
        out.println(buf);
        return;
    }

    // ── Selective reinit: re-initialise only the named module(s) ─────────
    // Accepted names match the module namespaces used throughout the system.

    struct SelectiveModule {
        const char* name;
        module::InitStatus (*initFn)();
    };

    const SelectiveModule selectableModules[] = {
        { "amplifier",  [] () -> module::InitStatus { return amplifier::Module::init(); }  },
        { "cooling",    [] () -> module::InitStatus { return cooling::Module::init(); }    },
        { "cold_head",  [] () -> module::InitStatus { return cold_head::Module::init(); }  },
#if ENABLE_COMPRESSOR
        { "compressor", [] () -> module::InitStatus { return compressor::Module::init(); } },
#endif
        { "imu",        [] () -> module::InitStatus { return imu::Module::init(); }        },
        { "dashboard",  [] () -> module::InitStatus { return dashboard::Module::init(); }  },
        { "indicator",  [] () -> module::InitStatus { return indicator::Module::init(); }   },
        { "ota",        [] () -> module::InitStatus { return ota::Module::init(); }         },
        { "sysinfo",    [] () -> module::InitStatus { return sysinfo::Module::init(); }     },
        { "hardware",   [] () -> module::InitStatus { return hardware::Module::init(); }    },
#if ENABLE_ESPNOW
        { "espnow",     [] () -> module::InitStatus { return espnow::Module::init(); }     },
#endif
    };

    uint8_t reinitCount = 0;
    for (const auto& selectableModule : selectableModules) {
        if (!argsContain(args, selectableModule.name)) continue;

        const auto status = selectableModule.initFn();
        char buf[80];
        snprintf(buf, sizeof(buf), "  %-14s  %s",
                 selectableModule.name, module::initStatusName(status));
        out.println(buf);
        ++reinitCount;
    }

    if (reinitCount == 0) {
        out.println(F("[ERR] No valid module names found. Available:"));
        for (const auto& selectableModule : selectableModules) {
            char buf[32];
            snprintf(buf, sizeof(buf), "  %s", selectableModule.name);
            out.println(buf);
        }
    } else {
        char buf[48];
        snprintf(buf, sizeof(buf), "[OK] Reinitialized %u module(s)", reinitCount);
        out.println(buf);
    }
}
#endif

static void handleStop(const char* /*args*/, Print& out) {
    if (state_machine::getState() == state_machine::State::Fault) {
        // Defer the stop — will suppress auto-start on next fault clear.
        state_machine::stop();
        out.println(F("[OK] Stop deferred - will take effect on fault clear"));
        return;
    }
    if (!state_machine::isRunning()) {
        out.println(F("[ERR] Not currently running"));
        return;
    }
    state_machine::stop();
    out.println(F("[OK] Process stopped"));
}

static void handleReboot(const char* /*args*/, Print& out) {
    out.println(F("[OK] Rebooting requested..."));
#ifdef ARDUINO
    ESP.restart();
#endif
    out.println(F("[OK] System rebooted"));
}

static void handleOff(const char* /*args*/, Print& out) {
    if (state_machine::getState() == state_machine::State::Off) {
        out.println(F("[ERR] System is already off"));
        return;
    }
    state_machine::off();
    out.println(F("[OK] System turned off"));
}

static void handleStatus(const char* /*args*/, Print& out) {
    char buf[96];
    snprintf(buf, sizeof(buf), "[OK] %s (%d) | running: %s",
             state_machine::stateName(state_machine::getState()),
             static_cast<int8_t>(state_machine::getState()),
             state_machine::isRunning() ? "yes" : "no");
    out.println(buf);

#ifdef ARDUINO
    // ── Module status table ──────────────────────────────────────────────────
    // Show init and service status for every registered module so the
    // operator can quickly see which subsystems are healthy.
    out.println(F("  Module status:"));

    struct ModuleInfo {
        const char*          name;
        module::InitStatus    init;
        module::ServiceStatus svc;
    };

    const ModuleInfo modules[] = {
        { "hardware",    hardware::Module::getInitStatus(),    hardware::Module::getServiceStatus()    },
        { "indicator",   indicator::Module::getInitStatus(),   indicator::Module::getServiceStatus()   },
        { "ota",         ota::Module::getInitStatus(),         ota::Module::getServiceStatus()         },
        { "dashboard",   dashboard::Module::getInitStatus(),   dashboard::Module::getServiceStatus()   },
        { "telemetry",   telemetry::Module::getInitStatus(),   telemetry::Module::getServiceStatus()   },
        { "sysinfo",     sysinfo::Module::getInitStatus(),     sysinfo::Module::getServiceStatus()     },
        { "imu",         imu::Module::getInitStatus(),         imu::Module::getServiceStatus()         },
        { "amplifier",   amplifier::Module::getInitStatus(),   amplifier::Module::getServiceStatus()   },
        { "cooling",     cooling::Module::getInitStatus(),     cooling::Module::getServiceStatus()     },
        { "cold_head",   cold_head::Module::getInitStatus(),   cold_head::Module::getServiceStatus()   },
#if ENABLE_COMPRESSOR
        { "compressor",  compressor::Module::getInitStatus(),  compressor::Module::getServiceStatus()  },
#endif
#if ENABLE_ESPNOW
        { "espnow",      espnow::Module::getInitStatus(),      espnow::Module::getServiceStatus()      },
#endif
        { "state_machine", state_machine::Module::getInitStatus(), state_machine::Module::getServiceStatus() },
    };

    for (const auto& listedModule : modules) {
        char line[80];
        snprintf(line, sizeof(line), "    %-14s  init: %-16s  svc: %s",
                 listedModule.name,
                 module::initStatusName(listedModule.init),
                 module::serviceStatusName(listedModule.svc));
        out.println(line);
    }
#endif
    out.println("");
}

static void handleTelemetryOff(const char* /*args*/, Print& out) {
    telemetry::disable();
#ifdef ARDUINO
    // Also silence the WebSocket broadcast.  Use `dashboard on` to re-enable
    // it independently if needed.
    dashboard::disable();
#endif
    out.println(F("[OK] Telemetry disabled"));
}

static void handleTelemetryOn(const char* /*args*/, Print& out) {
    telemetry::enable();
#ifdef ARDUINO
    dashboard::enable();
#endif
    out.println(F("[OK] Telemetry enabled"));
}

#ifdef ARDUINO
static void handleWifiStatus(const char* /*args*/, Print& out) {
    dashboard::printWifiStatus(out);

    // Serial only: the network name stays out of the log the dashboard shows.
    char ssid[wifi_credentials::SSID_MAX_CHARS + 1];
    char passphrase[wifi_credentials::PASSPHRASE_MAX_CHARS + 1];
    if (wifi_credentials::load(ssid, sizeof(ssid), passphrase, sizeof(passphrase))) {
        Serial.printf("  Saved network: %s (%s)\n", ssid,
                      passphrase[0] != '\0' ? "passphrase set" : "open");
    }
}
#endif

static void handleWifiScan(const char* /*args*/, Print& out) {
    if (!dashboard::isWifiEnabled()) {
        out.println(F("[ERR] WiFi is off - run 'wifi on' first"));
        return;
    }
    dashboard::requestWifiScan();
    out.println(F("[OK] WiFi scan started; results print to the serial port in a few seconds"));
}

static void handleWifiSet(const char* args, Print& out) {
    size_t ssidLen = strlen(args);
    while (ssidLen > 0 && (args[ssidLen - 1] == ' ' || args[ssidLen - 1] == '\t')) {
        --ssidLen;
    }
    if (ssidLen < 1 || ssidLen > wifi_credentials::SSID_MAX_CHARS) {
        out.println(F("[ERR] Usage: wifi set <ssid>  (1-32 characters; the passphrase is asked for next)"));
        return;
    }
    memcpy(s_pendingWifiSsid, args, ssidLen);
    s_pendingWifiSsid[ssidLen] = '\0';
    openSecretPrompt(SecretPrompt::WifiPassphrase);
    out.println(F("Enter the passphrase (8-64 characters), or 'open' for a network without one."));
    out.println(F("It is not echoed or logged. The prompt cancels after 60 s."));
}

/** Take @p line as the passphrase for the pending `wifi set`, save, and reconnect. */
static void handleWifiPassphrase(const char* line, Print& out) {
    const char* passphrase = (strcmp(line, "open") == 0) ? "" : line;
    if (!wifi_credentials::isValidPassphrase(passphrase)) {
        out.println(F("[ERR] Passphrase must be 8-64 characters; nothing saved"));
        return;
    }
    if (!wifi_credentials::save(s_pendingWifiSsid, passphrase)) {
        out.println(F("[ERR] Could not save WiFi credentials to flash"));
        return;
    }
    dashboard::reloadWifiCredentials();
    out.println(dashboard::isWifiEnabled()
                    ? F("[OK] WiFi credentials saved; connecting")
                    : F("[OK] WiFi credentials saved; WiFi is off - run 'wifi on' to connect"));
}

// ─── Dashboard and OTA passwords ──────────────────────────────────────────────

static void handleDashboardPassword(const char* /*args*/, Print& out) {
    openSecretPrompt(SecretPrompt::DashboardPassword);
    out.println(F("Enter the dashboard password (8-32 characters, no spaces), or 'none' to remove it."));
    out.println(F("It is not echoed or logged. The prompt cancels after 60 s."));
}

static void handleOtaPassword(const char* /*args*/, Print& out) {
    openSecretPrompt(SecretPrompt::OtaPassword);
    out.println(F("Enter the OTA password (8-32 characters, no spaces), or 'default' to restore the default."));
    out.println(F("It is not echoed or logged. The prompt cancels after 60 s."));
}

/**
 * Take @p line as the new dashboard or OTA password and save it.
 * @param prompt     Which password the line is for.
 * @param resetWord  Word that clears the password instead of setting one.
 */
static void handleWebPassword(SecretPrompt prompt, const char* resetWord, const char* line, Print& out) {
    const bool        isDashboard = (prompt == SecretPrompt::DashboardPassword);
    const char* const password    = (strcmp(line, resetWord) == 0) ? "" : line;

    if (password[0] != '\0' && !web_auth::isValidPassword(password)) {
        out.println(F("[ERR] Password must be 8-32 characters with no spaces; nothing changed"));
        return;
    }
    const bool saved = isDashboard ? web_auth::setDashboardPassword(password)
                                   : web_auth::setOtaPassword(password);
    if (!saved) {
        out.println(F("[ERR] Could not save the password to flash"));
        return;
    }
    if (password[0] != '\0') {
        out.println(isDashboard ? F("[OK] Dashboard password set; every dashboard login was ended")
                                : F("[OK] OTA password set"));
        return;
    }
    out.println(isDashboard ? F("[OK] Dashboard password removed; the dashboard is open")
                            : F("[OK] OTA password restored to the default"));
}

static void handleDashboardLogout(const char* /*args*/, Print& out) {
    web_auth::clearSessions();
    out.println(F("[OK] Every dashboard login was ended, remembered ones included"));
}

static void handlePasswordStatus(const char* /*args*/, Print& out) {
    out.println(web_auth::hasDashboardPassword() ? F("[OK] Dashboard password: set")
                                                 : F("[OK] Dashboard password: none (open)"));
    out.println(web_auth::isOtaPasswordDefault() ? F("     OTA password: default - change it with 'ota password'")
                                                 : F("     OTA password: set"));
    out.println(F("     User name for both: " WEB_AUTH_USERNAME));
}

/** Route the line that answers a hidden prompt. */
static void handleSecretLine(const char* line, Print& out) {
    const SecretPrompt prompt = s_secretPrompt;
    s_secretPrompt = SecretPrompt::None;
    switch (prompt) {
        case SecretPrompt::WifiPassphrase:
            handleWifiPassphrase(line, out);
            break;
        case SecretPrompt::DashboardPassword:
            handleWebPassword(prompt, "none", line, out);
            break;
        case SecretPrompt::OtaPassword:
            handleWebPassword(prompt, "default", line, out);
            break;
        case SecretPrompt::None:
            break;
    }
}

static void handleWifiForget(const char* /*args*/, Print& out) {
    if (!wifi_credentials::clear()) {
        out.println(F("[ERR] Could not erase WiFi credentials"));
        return;
    }
    dashboard::reloadWifiCredentials();
    out.println(F("[OK] WiFi credentials erased"));
}

static void handleWifiOn(const char* /*args*/, Print& out) {
    dashboard::setWifiEnabled(true);
    out.println(F("[OK] WiFi on"));
}

static void handleWifiOff(const char* /*args*/, Print& out) {
    dashboard::setWifiEnabled(false);
    out.println(F("[OK] WiFi off until reboot or 'wifi on' ('wifi onboot' sets the boot state)"));
}

static void handleWifiOnBoot(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(wifi_credentials::loadOnBoot() ? F("[OK] WiFi on boot: on")
                                                   : F("[OK] WiFi on boot: off"));
        return;
    }
    const bool wantOn  = strcasecmp(args, "true") == 0 || strcmp(args, "1") == 0 ||
                         strcasecmp(args, "on") == 0;
    const bool wantOff = strcasecmp(args, "false") == 0 || strcmp(args, "0") == 0 ||
                         strcasecmp(args, "off") == 0;
    if (!wantOn && !wantOff) {
        out.println(F("[ERR] Usage: wifi onboot <true|false|1|0|on|off>"));
        return;
    }
    if (!wifi_credentials::saveOnBoot(wantOn)) {
        out.println(F("[ERR] Could not save the setting to flash"));
        return;
    }
    out.println(wantOn ? F("[OK] WiFi will start at boot") : F("[OK] WiFi will stay off at boot"));
}

#ifdef ARDUINO
static void handleWifiRetry(const char* /*args*/, Print& out) {
    if (!dashboard::isWifiEnabled()) {
        out.println(F("[ERR] WiFi is off - run 'wifi on' first"));
        return;
    }
    if (WiFi.status() == WL_CONNECTED) {
        out.println(F("[OK] WiFi already connected"));
        return;
    }
    dashboard::requestWifiRetry();
    out.println(F("[OK] WiFi retry requested"));
}

static void handleWifiTxPower(const char* args, Print& out) {
    char* parseEnd = nullptr;
    const float powerDbm = strtof(args, &parseEnd);
    if (parseEnd == args || *parseEnd != '\0' || !dashboard::setWifiTxPower(powerDbm)) {
        out.println(F("[ERR] Usage: wifi txpower <19.5|19|18.5|17|15|13|11|8.5|7|5|2|-1> (dBm)"));
        return;
    }
    out.println(F("[OK] WiFi TX power change requested"));
}
#endif

static void handleTelemetryDeltaOff(const char* /*args*/, Print& out) {
    telemetry::disableDelta();
    out.println(F("[OK] Telemetry delta mode disabled (full frame each emit)"));
}

static void handleTelemetryDeltaOn(const char* /*args*/, Print& out) {
    telemetry::enableDelta();
    out.println(F("[OK] Telemetry delta mode enabled (only changed values emitted)"));
}

static void handleTelemetrySerialOff(const char* /*args*/, Print& out) {
    telemetry::disableSerial();
    out.println(F("[OK] Telemetry serial dump disabled"));
}

static void handleTelemetrySerialOn(const char* /*args*/, Print& out) {
    telemetry::enableSerial();
    out.println(F("[OK] Telemetry serial dump enabled"));
}

#ifdef ARDUINO
static void handleDashboardOff(const char* /*args*/, Print& out) {
    dashboard::disable();
    out.println(F("[OK] Dashboard disabled"));
}

static void handleDashboardOn(const char* /*args*/, Print& out) {
    dashboard::enable();
    out.println(F("[OK] Dashboard enabled"));
}
#endif


static void handleCoolingOn(const char* /*args*/, Print& out) {
    cooling::enable();
    out.println(F("[OK] Cooling enabled"));
}

static void handleCoolingOff(const char* /*args*/, Print& out) {
    cooling::disable();
    out.println(F("[OK] Cooling disabled"));
}

#ifdef ARDUINO
static void handleVoutGet(const char* /*args*/, Print& out) {
    uint16_t val = amplifier::getLastRmsVoltage();
    char buf[48];
    snprintf(buf, sizeof(buf), "[OK] Voltage set to %uV", static_cast<unsigned>(val));
    out.println(buf);
}

/** `get bemf`: print the back-EMF estimate and the limit in force. */
static void handleBackEmfGet(const char* /*args*/, Print& out) {
    char buf[96];
    snprintf(buf, sizeof(buf), "[OK] back-EMF %.2f V RMS, limit %.2f V (config %.2f V; 0 = off)",
             amplifier::getBackEmfVrms(), amplifier::getBackEmfLimitVrms(),
             static_cast<float>(BACK_EMF_LIMIT_VRMS));
    out.println(buf);
}

/**
 * `set bemf limit <V>`: temporary back-EMF limit for testing the trip at a
 * safe drive level.  Can only tighten the check; 0 removes it.
 */
static void handleBackEmfLimitSet(const char* args, Print& out) {
    char* parseEnd = nullptr;
    const float limitVrms = strtof(args, &parseEnd);
    if (parseEnd == args || *parseEnd != '\0' || limitVrms < 0.0f) {
        out.println(F("[ERR] Usage: set bemf limit <V RMS>  (0 = remove the test limit)"));
        return;
    }
    amplifier::setBackEmfTestLimitVrms(limitVrms);
    char buf[80];
    snprintf(buf, sizeof(buf), "[OK] back-EMF limit now %.2f V RMS until reboot (0 = off)",
             amplifier::getBackEmfLimitVrms());
    out.println(buf);
}

static void handleVoutSet(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(F("[ERR] Usage: set vout <0-120V> | <0-100%> | auto"));
        return;
    }

    // "auto" clears the manual override and resumes FSM-driven output.
    if (strncmp(args, "auto", 4) == 0 &&
        (args[4] == '\0' || args[4] == ' ' || args[4] == '\t')) {
        amplifier::clearVoutOverride();
        out.println(F("[OK] Vout override cleared - resumed FSM control"));
        return;
    }

    // Parse up to 4 digits (anything ≥ 1000 will fail the range check).
    uint16_t val    = 0;
    uint8_t  digits = 0;
    const char* cursor = args;
    while (*cursor >= '0' && *cursor <= '9' && digits < 4u) {
        val = static_cast<uint16_t>(val * 10u + static_cast<uint16_t>(*cursor - '0'));
        ++cursor;
        ++digits;
    }

    // Reject if no digits were found.
    if (digits == 0) {
        char buf[64];
        snprintf(buf, sizeof(buf),
                 "[ERR] vout set: invalid argument '%s' (expected 0-120V or 0-100%%)", args);
        out.println(buf);
        return;
    }

    // Check for an optional trailing '%' to select percent mode.
    const bool isPercent = (*cursor == '%');
    if (isPercent) {
        ++cursor;  // advance past '%'
    }

    // Reject trailing non-whitespace garbage after the value (or after '%').
    if (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') {
        char buf[64];
        snprintf(buf, sizeof(buf),
                 "[ERR] vout set: invalid argument '%s' (expected 0-120V or 0-100%%)", args);
        out.println(buf);
        return;
    }

    if (isPercent) {
        if (val > 100u) {
            char buf[64];
            snprintf(buf, sizeof(buf),
                     "[ERR] vout set: percent out of range '%u%%' (expected 0-100%%)",
                     static_cast<unsigned>(val));
            out.println(buf);
            return;
        }
        const float fraction = static_cast<float>(val) / 100.0f;
        amplifier::setOutput(fraction);
        amplifier::setVoutOverride(fraction);
        char buf[48];
        snprintf(buf, sizeof(buf), "[OK] Voltage set to %u%%", static_cast<unsigned>(val));
        out.println(buf);
    } else {
        if (val > static_cast<uint16_t>(AMPLIFIER_MAX_VOLTAGE_VAC)) {
            char buf[64];
            snprintf(buf, sizeof(buf),
                     "[ERR] vout set: voltage out of range '%uV' (expected 0-%uV)",
                     static_cast<unsigned>(val),
                     static_cast<unsigned>(AMPLIFIER_MAX_VOLTAGE_VAC));
            out.println(buf);
            return;
        }
        const float fraction = static_cast<float>(val) / AMPLIFIER_MAX_VOLTAGE_VAC;
        amplifier::setOutput(fraction);
        amplifier::setVoutOverride(fraction);
        char buf[48];
        snprintf(buf, sizeof(buf), "[OK] Voltage set to %uV", static_cast<unsigned>(val));
        out.println(buf);
    }
}
#endif // ARDUINO — handleVoutGet / handleVoutSet

// Raw SPI DAC write — bypasses all firmware DAC management.
// Identical to the working test sketch: re-inits SPI, toggles CS manually.
// Usage: "dac raw <0-16383>"
static void handleDacRaw(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(F("[ERR] Usage: dac raw <0-16383>"));
        return;
    }
    const uint16_t val = static_cast<uint16_t>(strtoul(args, nullptr, 10));
    if (val > AMPLIFIER_RESOLUTION) {
        out.println(F("[ERR] Value must be 0-16383"));
        return;
    }

    // Exactly replicate the test sketch setup
    const SpiDevice rawDac(AD5453_SYNC, SPISettings(8e6, MSBFIRST, SPI_MODE1));
    SPI.end();
    rawDac.begin();
    SPI.begin(SPI_CLK, SPI_MISO, SPI_MOSI, -1);

    // C1,C0 = 00 (load and update); val is already limited to 14 bits.
    const uint16_t cmd = val;
    {
        SpiTransaction transaction(rawDac);
        transaction.transfer16(cmd);
    }

    char buf[64];
    snprintf(buf, sizeof(buf), "[OK] Raw SPI write: cmd=0x%04X (val=%u, %.1f%%)",
             cmd, val, val * 100.0f / AMPLIFIER_RESOLUTION);
    out.println(buf);
}

// Temporary bring-up aid: holds the IMU chip select (decoder Y7) low so it can be
// metered at U32 pin 7 and J14 pin 5. Blocks the loop, which keeps other devices
// off the bus, so it refuses while the process runs.
static void handleImuCsHold(const char* /*args*/, Print& out) {
    static constexpr uint32_t IMU_CS_HOLD_MS = 1e4;

    if (state_machine::isRunning()) {
        out.println(F("[ERR] Stop the process first: this blocks the loop for 10 s"));
        return;
    }
    out.println(F("[..] IMU CS (decoder Y7) low for 10 s: expect about 0 V at J14 pin 5"));
    digitalWrite(LSM6DSOX_CS, LOW);
    delay(IMU_CS_HOLD_MS);
    digitalWrite(LSM6DSOX_CS, HIGH);
    out.println(F("[OK] IMU CS released: expect 3.3 V"));
}

// Temporary bring-up aid: holds the ACS37800 chip select (GPIO17) low so the U41 /
// U42 gates can be metered. Blocks the loop, which keeps other devices off the
// bus, so it refuses while the process runs.
static void handleAcsCsHold(const char* /*args*/, Print& out) {
    static constexpr uint32_t ACS_CS_HOLD_MS = 1e4;

    if (state_machine::isRunning()) {
        out.println(F("[ERR] Stop the process first: this blocks the loop for 10 s"));
        return;
    }
    out.println(F("[..] ACS CS (GPIO17) low for 10 s: expect about 0 V at U42 pin 1"));
    digitalWrite(ACS37800_CS, LOW);
    delay(ACS_CS_HOLD_MS);
    digitalWrite(ACS37800_CS, HIGH);
    out.println(F("[OK] ACS CS released: expect 3.3 V"));
}

static void handleCoolingFan(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(F("[ERR] Usage: cooling fan <0-255> | <0-100%>"));
        out.println(F("       Plain number  = raw duty cycle (0-255)"));
        out.println(F("       With '%'      = fan speed 0-100%%"));
        out.println(F("       'cooling on'  = restore LUT control"));
        return;
    }

    // Parse up to 4 digits.
    uint16_t val    = 0;
    uint8_t  digits = 0;
    const char* cursor = args;
    while (*cursor >= '0' && *cursor <= '9' && digits < 4u) {
        val = static_cast<uint16_t>(val * 10u + static_cast<uint16_t>(*cursor - '0'));
        ++cursor;
        ++digits;
    }

    if (digits == 0) {
        char buf[64];
        snprintf(buf, sizeof(buf),
                 "[ERR] cooling fan: invalid argument '%s' (expected <duty> or <%%>)", args);
        out.println(buf);
        return;
    }

    // Check for optional trailing '%' to select percent mode.
    const bool isPercent = (*cursor == '%');
    if (isPercent) { ++cursor; }

    // Reject trailing non-whitespace garbage.
    if (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') {
        char buf[64];
        snprintf(buf, sizeof(buf),
                 "[ERR] cooling fan: invalid argument '%s' (expected <duty> or <%%>)", args);
        out.println(buf);
        return;
    }

    if (isPercent) {
        if (val > 100u) {
            out.println(F("[ERR] cooling fan: percentage must be 0-100"));
            return;
        }
        cooling::setFanSpeed(static_cast<uint8_t>(val), true);
        char buf[48];
        snprintf(buf, sizeof(buf), "[OK] Fan speed set to %u%% (LUT disabled)",
                 static_cast<unsigned>(val));
        out.println(buf);
    } else {
        if (val > 255u) {
            out.println(F("[ERR] cooling fan: duty cycle must be 0-255"));
            return;
        }
        cooling::setFanDutyCycle(static_cast<uint8_t>(val));
        char buf[48];
        snprintf(buf, sizeof(buf), "[OK] Fan duty set to %u/255 (LUT disabled)",
                 static_cast<unsigned>(val));
        out.println(buf);
    }
}

static void handleCoolingPump(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(F("[ERR] Usage: cooling pump <0-255> | <0-100%>"));
        out.println(F("       Plain number  = raw duty cycle (0-255)"));
        out.println(F("       With '%'      = pump speed 0-100%% (normalised)"));
        out.println(F("       'cooling on'  = restore LUT control"));
        return;
    }

    // Parse up to 4 digits.
    uint16_t val    = 0;
    uint8_t  digits = 0;
    const char* cursor = args;
    while (*cursor >= '0' && *cursor <= '9' && digits < 4u) {
        val = static_cast<uint16_t>(val * 10u + static_cast<uint16_t>(*cursor - '0'));
        ++cursor;
        ++digits;
    }

    if (digits == 0) {
        char buf[96];
        snprintf(buf, sizeof(buf),
                 "[ERR] cooling pump: invalid argument '%s' (expected <duty> or <%%>)", args);
        out.println(buf);
        return;
    }

    // Check for optional trailing '%' to select percent mode.
    const bool isPercent = (*cursor == '%');
    if (isPercent) { ++cursor; }

    // Reject trailing non-whitespace garbage.
    if (*cursor != '\0' && *cursor != ' ' && *cursor != '\t') {
        char buf[96];
        snprintf(buf, sizeof(buf),
                 "[ERR] cooling pump: invalid argument '%s' (expected <duty> or <%%>)", args);
        out.println(buf);
        return;
    }

    if (isPercent) {
        // ── Normalised pump speed override (0–100 %) ─────────────────────
        if (val > 100u) {
            out.println(F("[ERR] cooling pump: percentage must be 0-100"));
            return;
        }
        cooling::setPumpSpeed(static_cast<uint8_t>(val));
        char buf[64];
        snprintf(buf, sizeof(buf), "[OK] Pump speed set to %u%% (LUT disabled)",
                 static_cast<unsigned>(val));
        out.println(buf);
    } else {
        // ── Raw duty cycle (0–255) ───────────────────────────────────────
        if (val > 255u) {
            out.println(F("[ERR] cooling pump: duty cycle must be 0-255"));
            return;
        }
        cooling::setPumpDutyCycle(static_cast<uint8_t>(val));
        char buf[48];
        snprintf(buf, sizeof(buf),
                 "[OK] Pump duty set to %u/255 (LUT disabled)",
                 static_cast<unsigned>(val));
        out.println(buf);
    }
}

static void handleFaultPush(const char* args, Print& out) {
    while (*args == ' ' || *args == '\t') ++args;
    if (*args == '\0') {
        out.println(F("[ERR] Usage: fault push <reason>  (numeric mask or name, e.g. RmsOvervoltage)"));
        return;
    }
    if (state_machine::getState() == state_machine::State::Fault) {
        out.println(F("[ERR] Already in fault state - 'fault clear' first"));
        return;
    }
    state_machine::FaultReason reason;
    if (isdigit(static_cast<unsigned char>(*args))) {
        reason = static_cast<state_machine::FaultReason>(strtoul(args, nullptr, 10));
    } else {
        reason = state_machine::parseFaultReason(args);
        if (reason == state_machine::FaultReason::None) {
            out.printf("[ERR] Unknown fault reason: %s\n", args);
            return;
        }
    }
    state_machine::triggerFault(reason);
    char reasonTxtBuf[96];
    state_machine::formatFaultReasons(reason, reasonTxtBuf, sizeof(reasonTxtBuf));
    out.printf("[OK] Fault pushed: %s\n", reasonTxtBuf);
}

static void handleFaultClear(const char* /*args*/, Print& out) {
    if (state_machine::getState() != state_machine::State::Fault) {
        out.println(F("[ERR] Not in fault state"));
        return;
    }

    // Capture the active fault mask before it is erased by clearFault().
    char reasonBuf[96];
    state_machine::formatFaultReasons(state_machine::getFaultReason(), reasonBuf, sizeof(reasonBuf));

    // clearFault() → Idle (resets fault reason, backoffs, running = false).
    state_machine::clearFault();

    // If the operator issued 'stop' while in Fault, honour the deferred stop:
    // stay in Idle without auto-starting.  Otherwise resume from the correct
    // temperature-based state (the normal transient-fault path).
    const bool stopped = state_machine::takeDeferredStop();

    if (stopped) {
        char msg[128];
        snprintf(msg, sizeof(msg),
                 "[OK] Fault cleared (%s) - stopped (deferred stop active)",
                 reasonBuf);
        out.println(msg);
    } else {
#ifdef ARDUINO
        const float tempC = sensor_mock::isActive()
                                ? sensor_mock::get().tempC
                                : cold_head::getLastTempC();
        state_machine::start(tempC);
#else
        state_machine::start();
#endif
        char msg[160];
        snprintf(msg, sizeof(msg),
                 "[OK] Fault cleared (%s) - resumed as %s (%.2f C)",
                 reasonBuf,
                 state_machine::stateName(state_machine::getState()),
#ifdef ARDUINO
                 tempC
#else
                 0.0f
#endif
        );
        out.println(msg);
    }
}

static void handleFaultHistory(const char* /*args*/, Print& out) {
    const uint8_t count = state_machine::getFaultHistoryCount();
    if (count == 0) {
        out.println(F("[OK] Fault history: (empty)"));
        out.println("");
        return;
    }
    char header[72];
    snprintf(header, sizeof(header),
             "[OK] Fault history (%u/%u entries, newest first):",
             static_cast<unsigned>(count),
             static_cast<unsigned>(FAULT_HISTORY_LIMIT));
    out.println(header);

    for (uint8_t recordIndex = 0; recordIndex < count; ++recordIndex) {
        const auto rec = state_machine::getFaultRecord(recordIndex);

        char enteredBuf[20];
        if (rec.enteredEpoch > 0) {
            struct tm* tinfo = localtime(&rec.enteredEpoch);
            strftime(enteredBuf, sizeof(enteredBuf), "%m/%d %H:%M:%S", tinfo);
        } else {
            strncpy(enteredBuf, "(pre-sync)", sizeof(enteredBuf));
        }

        // Build pipe-delimited reason string (handles single and multi-bit).
        char reasonBuf[96];
        state_machine::formatFaultReasons(rec.reason, reasonBuf, sizeof(reasonBuf));

        char line[160];
        if (rec.clearedBy == nullptr) {
            snprintf(line, sizeof(line),
                     "  [%2u] %-s  entered: %-14s  ACTIVE",
                     static_cast<unsigned>(recordIndex),
                     reasonBuf,
                     enteredBuf);
        } else {
            char clearedBuf[20];
            if (rec.clearedEpoch > 0) {
                struct tm* tinfo = localtime(&rec.clearedEpoch);
                strftime(clearedBuf, sizeof(clearedBuf), "%m/%d %H:%M:%S", tinfo);
            } else {
                strncpy(clearedBuf, "(pre-sync)", sizeof(clearedBuf));
            }
            // Map raw cause strings to human-readable labels.
            const char* clearLabel;
            if (strncmp(rec.clearedBy, "clearFault", 10) == 0) {
                clearLabel = "manual";
            } else if (strncmp(rec.clearedBy, "reinit", 6) == 0) {
                clearLabel = "reinit";
            } else {
                clearLabel = rec.clearedBy;
            }
            snprintf(line, sizeof(line),
                     "  [%2u] %s  entered: %-14s  cleared: %-14s  by: %s",
                     static_cast<unsigned>(recordIndex),
                     reasonBuf,
                     enteredBuf,
                     clearedBuf,
                     clearLabel);
        }
        out.println(line);
    }
    out.println("");
}

static void handleBoard(const char* /*args*/, Print& out) {
    out.println(F("[OK] Board info:"));
#ifdef ARDUINO_VARIANT
    out.println("  ARDUINO_VARIANT:        " ARDUINO_VARIANT);
#endif
#ifdef CONFIG_IDF_TARGET
    out.println("  CONFIG_IDF_TARGET:      " CONFIG_IDF_TARGET);
#endif
#ifdef ARDUINO_BOARD
    out.println("  ARDUINO_BOARD:          " ARDUINO_BOARD);
#endif
#ifdef CONFIG_ARDUINO_VARIANT
    out.println("  CONFIG_ARDUINO_VARIANT: " CONFIG_ARDUINO_VARIANT);
#endif
#ifdef CONFIG_ARDUINO_BOARD
    out.println("  CONFIG_ARDUINO_BOARD:   " CONFIG_ARDUINO_BOARD);
#endif
#ifdef ARDUINO_ARCH_ESP32
    out.println(F("  ARDUINO_ARCH_ESP32"));
#endif
#ifdef ESP32S3
    out.println(F("  ESP32S3"));
#elif defined(ESP32)
    out.println(F("  ESP32"));
#endif
#if !defined(ARDUINO_VARIANT) && !defined(CONFIG_IDF_TARGET) && \
    !defined(ARDUINO_BOARD)   && !defined(ESP32)
    out.println(F("  (native / host build - no board macros defined)"));
#endif
}


static void handleFsmState(const char* /*args*/, Print& out) {
    const auto     currentState = state_machine::getState();
    const uint32_t inStateMs    = state_machine::getTimeInState();
    char buf[128];
    snprintf(buf, sizeof(buf),
             "[OK] %s (%d) | running: %s | in state: %lums\n      %s",
             state_machine::stateName(currentState),
             static_cast<int8_t>(currentState),
             state_machine::isRunning() ? "yes" : "no",
             static_cast<unsigned long>(inStateMs),
             state_machine::getStatusText());
    out.println(buf);
    out.println("");
}

static void handleFsmHistory(const char* /*args*/, Print& out) {
    const uint8_t count = state_machine::getHistoryCount();
    if (count == 0) {
        out.println(F("[OK] FSM history: (empty)"));
        out.println("");
        return;
    }
    char header[64];
    snprintf(header, sizeof(header),
             "[OK] FSM history (%u/%u entries, newest first):",
             static_cast<unsigned>(count),
             static_cast<unsigned>(FSM_HISTORY_LIMIT));
    out.println(header);
    for (uint8_t entryIndex = 0; entryIndex < count; ++entryIndex) {
        const auto entry = state_machine::getHistoryEntry(entryIndex);

        // Format wall-clock time if SNTP has synced, otherwise flag as pre-sync.
        char timeBuf[20];
        if (entry.enteredEpoch > 0) {
            struct tm* tinfo = localtime(&entry.enteredEpoch);
            strftime(timeBuf, sizeof(timeBuf), "%m/%d %H:%M:%S", tinfo);
        } else {
            strncpy(timeBuf, "(pre-sync)", sizeof(timeBuf));
        }

        char line[112];
        snprintf(line, sizeof(line), "  [%2u] %-16s  %-14s  T+%lu ms  via %s",
                 static_cast<unsigned>(entryIndex),
                 state_machine::stateName(entry.state),
                 timeBuf,
                 static_cast<unsigned long>(entry.enteredMs),
                 entry.cause ? entry.cause : "?");
        out.println(line);
    }
    out.println("");
}

static void handleSummary(const char* /*args*/, Print& out) {
    const uint32_t durationMs = state_machine::getOnStateDuration();
    const uint32_t durSec     = durationMs / 1000u;
    char hmsBuf[12];
    snprintf(hmsBuf, sizeof(hmsBuf), "%02lu:%02lu:%02lu",
             static_cast<unsigned long>(durSec / 3600u),
             static_cast<unsigned long>((durSec % 3600u) / 60u),
             static_cast<unsigned long>(durSec % 60u));

    char buf[96];

    out.println(F("[OK] --- Cryocooler Summary ---"));

    snprintf(buf, sizeof(buf), "  State           : %s (%d) | running: %s",
             state_machine::stateName(state_machine::getState()),
             static_cast<int8_t>(state_machine::getState()),
             state_machine::isRunning() ? "yes" : "no");
    out.println(buf);

    snprintf(buf, sizeof(buf), "  On duration     : %s", hmsBuf);
    out.println(buf);

#ifdef ARDUINO
    out.println(F("  --- Cold Head ---"));
    snprintf(buf, sizeof(buf), "  Cold stage      : %.2f C",
             cold_head::getLastTempC());
    out.println(buf);

    // snprintf(buf, sizeof(buf), "  Ambient         : %.2f C",
    //          cold_head::getLastAmbientTempC());
    // out.println(buf);

    snprintf(buf, sizeof(buf), "  Cooling rate    : %.3f C/min",
             cold_head::getCoolingRateCPerMin());
    out.println(buf);

    snprintf(buf, sizeof(buf), "  Cooldown        : %.1f %%",
             cold_head::getTemperatureToPercent());
    out.println(buf);

    out.println(F("  --- Electrical ---"));
    snprintf(buf, sizeof(buf), "  RMS current     : %.3f A",
             amplifier::getLastRmsCurrent());
    out.println(buf);

    snprintf(buf, sizeof(buf), "  RMS voltage     : %.2f V",
             amplifier::getLastRmsVoltage());
    out.println(buf);

    // snprintf(buf, sizeof(buf), "  DAC output      : %u",
    //          static_cast<unsigned>(dac::getCurrent()));
    // out.println(buf);

    out.println(F("  --- Indicators ---"));
    snprintf(buf, sizeof(buf), "  Fault LED       : %s",
             indicator::isFaultOn() ? "ON" : "off");
    out.println(buf);

    snprintf(buf, sizeof(buf), "  Ready LED       : %s",
             indicator::isReadyOn() ? "ON" : "off");
    out.println(buf);
#endif
}

#ifdef ARDUINO

// ─── OTA command handlers ─────────────────────────────────────────────────────

/**
 * Print OTA module status: running partition, next update target, firmware
 * version, OTA endpoint URL, and the last update outcome.
 */
static void handleOtaStatus(const char* /*args*/, Print& out) {
    out.println(F("[OK] OTA status:"));

    // ── Running partition ──────────────────────────────────────────────────
    const esp_partition_t* running = esp_ota_get_running_partition();
    const esp_partition_t* next    = esp_ota_get_next_update_partition(nullptr);
    const esp_app_desc_t*  desc    = esp_ota_get_app_description();

    char buf[96];
    snprintf(buf, sizeof(buf), "  Running partition  : %s",
             running ? running->label : "(unknown)");
    out.println(buf);

    snprintf(buf, sizeof(buf), "  Next update target : %s",
             next ? next->label : "(none - OTA partition missing!)");
    out.println(buf);

    snprintf(buf, sizeof(buf), "  Firmware version   : %s", desc->version);
    out.println(buf);

    snprintf(buf, sizeof(buf), "  Build              : %s %s", desc->date, desc->time);
    out.println(buf);

    // ── Network ───────────────────────────────────────────────────────────
    if (WiFi.status() == WL_CONNECTED) {
        snprintf(buf, sizeof(buf), "  Upload endpoint    : http://%s/ota",
                 WiFi.localIP().toString().c_str());
        out.println(buf);
    } else {
        out.println(F("  Upload endpoint    : (WiFi not connected)"));
    }

    // ── Last update outcome ────────────────────────────────────────────────
    snprintf(buf, sizeof(buf), "  Last OTA result    : %s", ota::getStatusText());
    out.println(buf);

    if (ota::getStatus() == ota::Status::FAILED && ota::getLastError()[0] != '\0') {
        snprintf(buf, sizeof(buf), "  Last error         : %s", ota::getLastError());
        out.println(buf);
    }

    out.println("");
}

/**
 * Arm the OTA confirmation gate.
 *
 * Checks safety conditions (system not running, WiFi up) and, if all clear,
 * sets the s_awaitingUpdateConfirm flag and prompts the operator to type
 * 'yes' to confirm.  The next processLine() call is intercepted:
 *   • "yes"   → print the OTA URL and confirm the endpoint is ready
 *   • anything else → cancel
 */
static void handleUpdateImage(const char* /*args*/, Print& out) {
    // Reject if the cryocooler is running.
    if (state_machine::isRunning()) {
        char buf[96];
        snprintf(buf, sizeof(buf),
                 "[ERR] Cannot update firmware while system is running (%s). "
                 "Stop or off the system first.",
                 state_machine::stateName(state_machine::getState()));
        out.println(buf);
        return;
    }

    // Warn if WiFi is down (user will not be able to reach /ota).
    const bool wifiUp = (WiFi.status() == WL_CONNECTED);

    out.println(F("[CONFIRM] Firmware update requested."));
    out.println(F("  WARNING: Uploading new firmware will REBOOT the device."));
    out.println(F("           The cryocooler will stop immediately on reboot."));
    if (!wifiUp) {
        out.println(F("  WARNING: WiFi is not connected - the /ota endpoint will"));
        out.println(F("           be unreachable until WiFi reconnects."));
    }
    out.println(F("  Type 'yes' to confirm, or anything else to cancel."));
    out.println("");

    s_awaitingUpdateConfirm = true;
}

#endif  // ARDUINO

// ─── Relay command handlers ───────────────────────────────────────────────────
#ifdef ARDUINO

static void handleRelayStatus(const char* /*args*/, Print& out) {
    char buf[48];
    snprintf(buf, sizeof(buf), "[OK] relay.compressor : %s",
             compressor::getStatus() ? "ON" : "off");
    out.println(buf);
    snprintf(buf, sizeof(buf), "     relay.amplifier  : %s",
             amplifier::getRelayState() ? "ON" : "off");
    out.println(buf);
}

static void handleRelayAmplifier(const char* args, Print& out) {
    if (strncmp(args, "on",  2) == 0 && (args[2] == '\0' || args[2] == ' ' || args[2] == '\t')) {
        amplifier::setRelayState(true);
        out.println(F("[OK] relay.amplifier = ON"));
    } else if (strncmp(args, "off", 3) == 0 && (args[3] == '\0' || args[3] == ' ' || args[3] == '\t')) {
        amplifier::setRelayState(false);
        out.println(F("[OK] relay.amplifier = off"));
    } else {
        out.println(F("[ERR] Usage: relay amplifier <on|off>"));
    }
}

static void handleRelayCompressor(const char* args, Print& out) {
    if (strncmp(args, "on",  2) == 0 && (args[2] == '\0' || args[2] == ' ' || args[2] == '\t')) {
        compressor::setRelayState(true);
        out.println(F("[OK] relay.compressor = ON"));
    } else if (strncmp(args, "off", 3) == 0 && (args[3] == '\0' || args[3] == ' ' || args[3] == '\t')) {
        compressor::setRelayState(false);
        out.println(F("[OK] relay.compressor = off"));
    } else {
        out.println(F("[ERR] Usage: relay compressor <on|off>"));
    }
}

#endif  // ARDUINO (relay handlers)

// ─── Compressor command handlers ──────────────────────────────────────────────
#ifdef ARDUINO

static void handleCompressorStart(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(F("[ERR] Usage: compressor start <duration>  e.g.  1h30m0s  |  30m  |  45s"));
        return;
    }
    char errBuf[48];
    const uint32_t durationMs = conversions::parseDurationMs(args, errBuf, sizeof(errBuf));
    if (durationMs == 0u) {
        char buf[96];
        snprintf(buf, sizeof(buf),
                 "[ERR] compressor start: bad duration \"%s\" (%s)", args, errBuf);
        out.println(buf);
        return;
    }

    compressor::startRun(durationMs);

    // Display the actual (possibly clamped) remaining time.
    char hmsBuf[24];
    conversions::formatDurationMs(compressor::getRemainingMs(), hmsBuf, sizeof(hmsBuf));
    char buf[72];
    snprintf(buf, sizeof(buf), "[OK] Compressor started - run time: %s", hmsBuf);
    out.println(buf);
}

static void handleCompressorStatus(const char* /*args*/, Print& out) {
    if (!compressor::getStatus()) {
        out.println(F("[OK] Compressor: OFF (idle)"));
        return;
    }
    out.println(F("[OK] Compressor: ON"));
    if (compressor::isTimedRunActive()) {
        char buf[48];
        char hmsBuf[24];
        conversions::formatDurationMs(compressor::getElapsedMs(), hmsBuf, sizeof(hmsBuf));
        snprintf(buf, sizeof(buf), "  Elapsed  : %s", hmsBuf);
        out.println(buf);
        conversions::formatDurationMs(compressor::getRemainingMs(), hmsBuf, sizeof(hmsBuf));
        snprintf(buf, sizeof(buf), "  Remaining: %s", hmsBuf);
        out.println(buf);
    } else {
        out.println(F("  (no timed run active)"));
    }
    out.println("");
}

static void handleCompressorStop(const char* /*args*/, Print& out) {
    if (!compressor::getStatus()) {
        out.println(F("[ERR] Compressor is not running"));
        return;
    }
    compressor::stopRun();
    out.println(F("[OK] Compressor stopped"));
}

#endif  // ARDUINO (compressor handlers)

// ─── Log level ────────────────────────────────────────────────────────────────

#ifdef ARDUINO
#include <esp_log.h>

static constexpr uint8_t LOG_LEVEL_COUNT = ESP_LOG_VERBOSE + 1;

static constexpr const char* logLevelNames[LOG_LEVEL_COUNT] = {
    "Off", "Error", "Warn", "Info", "Debug", "Verbose"
};

/**
 * Parse a log-level argument string into an esp_log_level_t.
 * Accepts numeric ("0"–"5") or named (case-insensitive: off, error, warn, info, debug, verbose).
 * Returns -1 on invalid input.
 */
static int parseLogLevel(const char* arg) {
    if (arg[0] >= '0' && arg[0] < ('0' + LOG_LEVEL_COUNT) && arg[1] == '\0') {
        return arg[0] - '0';
    }
    for (uint8_t levelIndex = 0; levelIndex < LOG_LEVEL_COUNT; ++levelIndex) {
        if (strcasecmp(arg, logLevelNames[levelIndex]) == 0) return levelIndex;
    }
    return -1;
}

static void handleLogLevel(const char* args, Print& out) {
    const int level = parseLogLevel(args);

    if (level < 0) {
        out.println(F("[ERR] Usage: log level <0-5|off|error|warn|info|debug|verbose>"));
        return;
    }

    esp_log_level_set("*", static_cast<esp_log_level_t>(level));

    char buf[48];
    snprintf(buf, sizeof(buf), "[OK] Log level set to %s (%d)", logLevelNames[level], level);
    out.println(buf);
}
#endif  // ARDUINO (log level)

static void handleShutdown(const char* /*args*/, Print& out) {
    pinMode(PWR_KILL_PIN, OUTPUT);
    out.println(F("[OK] Shutdown requested... This will require a manual power on to restart"));
    digitalWrite(PWR_KILL_PIN, LOW);
    delay(100);
    digitalWrite(PWR_KILL_PIN, HIGH);
    out.println(F("[OK] System shutdown"));
}

// ─── Command table ────────────────────────────────────────────────────────────
// Multi-word commands ("telemetry off") must appear before any shorter prefix
// command ("telemetry on") so the match loop finds the most specific one first.

static const Command commandMap[] = {
    {"start",         handleStart,        "Begin the cooldown process (from Off or Idle)"},
    {"stop",          handleStop,         "Abort the process and return to Idle"},
    {"off",           handleOff,          "Power off the system entirely"},
    {"reboot",        handleReboot,       "Reboot the system"},
    {"status",        handleStatus,       "Print current state and running flag"},
    {"summary",       handleSummary,      "Print a full snapshot of all system values"},
    // "fsm history" must precede "fsm state" so the longer prefix wins.
    {"fsm history",   handleFsmHistory,   "Print recent FSM state transitions (newest first)"},
    {"fsm state",     handleFsmState,     "Print current FSM state with time-in-state and status"},
    // "fault history" must precede "fault clear" so the longer prefix wins.
    {"fault history", handleFaultHistory, "Print fault log with reason and clear method (newest first)"},
    {"fault push",    handleFaultPush,    "Push a fault record"},
    {"fault clear",   handleFaultClear,   "Clear an active fault and return to Idle"},
    {"board",         handleBoard,        "Print compile-time board/platform info"},
    {"help",          handleHelp,         "Show available commands"},
#ifdef ARDUINO
    {"reinit",        handleReinit,       "Re-initialize modules: 'reinit' (all) or 'reinit <name> [name...]'"},
#endif
    // "telemetry serial/delta ..." must precede "telemetry on/off" so the longer
    // prefix is matched first by the linear scan in processLine().
    {"telemetry serial off", handleTelemetrySerialOff, "Disable Serial frame dump (default)"},
    {"telemetry serial on",  handleTelemetrySerialOn,  "Enable Serial frame dump"},
    {"telemetry delta off", handleTelemetryDeltaOff, "Emit full frame each tick (default)"},
    {"telemetry delta on",  handleTelemetryDeltaOn,  "Emit only changed values each tick"},
    {"telemetry off",       handleTelemetryOff,      "Disable telemetry output"},
    {"telemetry on",        handleTelemetryOn,       "Enable telemetry output"},
    // "cooling fan/pump <N>" must precede "cooling on/off" so the longer prefix wins.
    {"cooling fan",         handleCoolingFan,         "Set fan: <0-255> raw duty or <0-100%> percent. 'cooling on' restores LUT."},
    {"cooling pump",        handleCoolingPump,        "Set pump: <0-255> raw duty or <0-100%> percent. 'cooling on' restores LUT."},
    {"cooling on",          handleCoolingOn,           "Enable cooling system"},
    {"cooling off",         handleCoolingOff,          "Disable cooling system"},
    {"wifi onboot",         handleWifiOnBoot,   "Start WiFi at boot: <true|false|1|0|on|off>; no argument prints the setting"},
    {"wifi on",             handleWifiOn,       "Turn WiFi on until reboot"},
    {"wifi off",            handleWifiOff,      "Turn WiFi off until reboot"},
    {"wifi scan",           handleWifiScan,     "List visible WiFi networks (serial port only)"},
    {"wifi set",            handleWifiSet,      "Save a network: wifi set <ssid>, then enter the passphrase when asked"},
    {"wifi forget",         handleWifiForget,   "Erase the saved WiFi network and disconnect"},
    {"dashboard password",  handleDashboardPassword, "Set or remove the dashboard password (asked for on the next line)"},
    {"dashboard logout",    handleDashboardLogout,   "End every dashboard login, remembered ones included"},
    {"ota password",        handleOtaPassword,       "Set the OTA update password (asked for on the next line)"},
    {"password status",     handlePasswordStatus,    "Show whether the dashboard and OTA passwords are set"},
#ifdef ARDUINO
    {"dashboard off",       handleDashboardOff, "Disable dashboard WebSocket broadcasts"},
    {"dashboard on",        handleDashboardOn,  "Enable dashboard WebSocket broadcasts"},
    {"wifi status",         handleWifiStatus,   "Print WiFi link, signal, TX power and last disconnect reason"},
    {"wifi retry",          handleWifiRetry,    "Start a new WiFi connection attempt now"},
    {"wifi txpower",        handleWifiTxPower,  "Set max WiFi TX power in dBm until reboot; retries if not connected"},
    // "mock" is a catch-all; subcommands are parsed inside mock_commands::handleMock().
    // Must follow any more-specific "mock ..." entries if those are ever added.
    {"mock",                mock_commands::handleMock, "Sensor mock: enable|disable|status|temp|rate|rms|current|voltage|stall"},
    {"dac raw",             handleDacRaw,          "Raw SPI write to AD5453 (0-16383) - bypasses firmware DAC management"},
    {"imu cs hold",         handleImuCsHold,       "Temporary: hold the IMU chip select low for 10 s, to meter it"},
    {"acs cs hold",         handleAcsCsHold,       "Temporary: hold the ACS37800 chip select low for 10 s, to meter U42"},
    {"set vout",            handleVoutSet,         "Set dac output voltage (0-120V, 0-100%, or 'auto' to resume FSM)"},
    {"get vout",            handleVoutGet,         "Get dac output voltage"},
    {"set bemf limit",      handleBackEmfLimitSet, "Temporary back-EMF overstroke limit in V RMS (can only tighten; 0 removes)"},
    {"get bemf",            handleBackEmfGet,      "Show the back-EMF estimate and the limit in force"},
    // "relay amplifier/compressor" must precede bare "relay" so the longer prefix wins.
    {"relay amplifier",     handleRelayAmplifier,   "Energise or de-energise the amplifier relay (on|off)"},
    {"relay compressor",    handleRelayCompressor,  "Energise or de-energise the compressor relay (on|off)"},
    {"relay",               handleRelayStatus,      "Show current state of both relays"},
    // "compressor start" and "compressor status" share the prefix "compressor st";
    // they are distinct because the match requires the full name, so order doesn't
    // matter for correctness, but keep them together for readability.
    {"compressor start",    handleCompressorStart,  "Start compressor run for <duration> (e.g. 1h30m, 45s)"},
    {"compressor status",   handleCompressorStatus, "Show compressor state, elapsed, and remaining run time"},
    {"compressor stop",     handleCompressorStop,   "Stop the compressor immediately"},
    // OTA — "ota status" must precede any future "ota ..." entries.
    {"ota status",          handleOtaStatus,       "Print OTA partition info, firmware version, and endpoint URL"},
    {"update image",        handleUpdateImage,     "Flash new firmware via HTTP upload (prompts for confirmation)"},
    {"log level",           handleLogLevel,        "Set runtime log level: <0-5|off|error|warn|info|debug|verbose>"},
    {"shutdown",            handleShutdown,        "Shutdown the system"},
#endif
};

static const uint8_t commandCount =
    static_cast<uint8_t>(sizeof(commandMap) / sizeof(commandMap[0]));

/** @return true if @p line is a `wifi set` command, whose network name stays out of the log. */
static bool isWifiSetLine(const char* line) {
    static constexpr char name[] = "wifi set";
    const size_t nameLen = sizeof(name) - 1;
    return strncmp(line, name, nameLen) == 0 &&
           (line[nameLen] == '\0' || line[nameLen] == ' ' || line[nameLen] == '\t');
}

static void handleHelp(const char* /*args*/, Print& out) {
    out.println(F("[OK] Available commands:"));
    for (uint8_t commandIndex = 0; commandIndex < commandCount; ++commandIndex) {
        char line[80];
        snprintf(line, sizeof(line), "  %-16s  %s",
                 commandMap[commandIndex].name, commandMap[commandIndex].help);
        out.println(line);
    }
    out.println("");
}

// ─── Public API ───────────────────────────────────────────────────────────────

void processLine(const char* line, Print& out) {
#ifdef ARDUINO
    if (xTaskGetCurrentTaskHandle() != s_commandTask) {
        out.println(F("[ERR] Commands must run on the loop task"));
        return;
    }
#endif

    // Skip leading whitespace.
    while (*line == ' ' || *line == '\t') { ++line; }
    if (*line == '\0') return;

    // Before the echo: a passphrase or password must never be printed or logged.
    if (secretPromptExpired()) {
        s_secretPrompt = SecretPrompt::None;
        out.println(F("[ERR] The prompt timed out; nothing saved"));
    }
    if (s_secretPrompt != SecretPrompt::None) {
        handleSecretLine(line, out);
        return;
    }

    if (isWifiSetLine(line)) {
        out.println(F("[commands] Received > wifi set <hidden>"));
    } else {
        out.printf("[commands] Received > %s\n", line);
    }

#ifdef ARDUINO
    // ── OTA confirmation intercept ────────────────────────────────────────────
    // When the operator has typed 'update image' we enter a confirmation gate.
    // The very next non-empty input is treated as the confirmation response,
    // bypassing normal command dispatch entirely.
    if (s_awaitingUpdateConfirm) {
        s_awaitingUpdateConfirm = false;  // consume the gate unconditionally

        if (strncmp(line, "yes", 3) == 0 && (line[3] == '\0' || line[3] == ' ')) {
            out.println(F("[OK] Firmware update confirmed."));
            if (WiFi.status() == WL_CONNECTED) {
                char buf[128];
                snprintf(buf, sizeof(buf),
                         "     Navigate to http://%s/ota in your browser to upload a .bin file.",
                         WiFi.localIP().toString().c_str());
                out.println(buf);
                out.println(F("     Log in as " WEB_AUTH_USERNAME " with the OTA password."));
                snprintf(buf, sizeof(buf),
                         "     Or use: curl --digest -u " WEB_AUTH_USERNAME " -F 'firmware=@firmware.bin' http://%s/ota",
                         WiFi.localIP().toString().c_str());
                out.println(buf);
            } else {
                out.println(F("     (WiFi not connected - connect first, then run 'ota status' for the URL)"));
            }
            out.println("");
        } else {
            out.println(F("[OK] Update cancelled."));
            out.println("");
        }
        return;
    }
#endif

    // Match command names by prefix: the name must exactly fill the start of
    // the line, followed by end-of-string, space, or tab.  Multi-word names
    // like "telemetry off" win over shorter prefixes because of table order.
    for (uint8_t commandIndex = 0; commandIndex < commandCount; ++commandIndex) {
        const size_t nameLen = strlen(commandMap[commandIndex].name);
        if (strncmp(commandMap[commandIndex].name, line, nameLen) == 0 &&
            (line[nameLen] == '\0' || line[nameLen] == ' ' || line[nameLen] == '\t')) {
            // Strip leading whitespace from whatever follows the command name.
            const char* args = line + nameLen;
            while (*args == ' ' || *args == '\t') { ++args; }
            commandMap[commandIndex].handler(args, out);
            return;
        }
    }

    // Unknown — show just the first token so the message stays tidy.
    const char* end = line;
    while (*end && *end != ' ' && *end != '\t') { ++end; }
    char msg[80];
    snprintf(msg, sizeof(msg),
             "[ERR] Unknown command: '%.*s'  (type 'help')",
             static_cast<int>(end - line), line);
    out.println(msg);
}

void init() {
    s_secretPrompt = SecretPrompt::None;
    lineLen    = 0;
    lineBuf[0] = '\0';
#ifdef ARDUINO
    s_commandTask = xTaskGetCurrentTaskHandle();  // setup() runs on the loop task
#endif
}

void service() {
#ifdef ARDUINO
    if (secretPromptExpired()) {
        s_secretPrompt = SecretPrompt::None;
        Log.println(F("[ERR] The prompt timed out; nothing saved"));
    }

    while (Serial.available()) {
        const char incomingChar = static_cast<char>(Serial.read());
        if (incomingChar == '\r' || incomingChar == '\n') {
            // Accept \r, \n, and \r\n line endings.
            // For \r\n: \r processes the line; the following \n sees an empty
            // buffer (lineLen == 0) and is a no-op — no double dispatch.
            if (lineLen > 0) {
                lineBuf[lineLen] = '\0';
                processLine(lineBuf, Log);
                lineLen = 0;
            }
        } else if (lineLen < maxLineLen) {
            lineBuf[lineLen++] = incomingChar;
            lastCharMs = millis();
        }
        // Characters beyond maxLineLen are silently dropped until next newline.
    }

    // Timeout-based dispatch: if bytes accumulated but no line terminator
    // arrived within commandTimeoutMs, treat the buffer as a complete command.
    // Handles monitors / tools (e.g. PlatformIO IDE with "None" EOL) that send
    // the full string as one USB-CDC packet without appending \r or \n.
    if (lineLen > 0 && (millis() - lastCharMs) >= commandTimeoutMs) {
        lineBuf[lineLen] = '\0';
        processLine(lineBuf, Log);
        lineLen = 0;
    }
#endif
}

} // namespace commands
