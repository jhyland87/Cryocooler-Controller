/**
 * @file commands.cpp
 * @brief Generic command dispatcher — source: Serial.
 *
 * processLine() is transport-agnostic: it accepts any Print& as the response
 * sink, so the command table can be driven by serial input or unit tests.
 * processWebLine() is its front door for the dashboard console.
 *
 * service() reads Serial without blocking and feeds each byte to consoleInput(),
 * where the embedded-cli line editor runs the command on Enter.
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
#include "amplifier.h"
#include "cold_head.h"
//#include "rms.h"
//#include "dac.h"
#include "indicator.h"
#include "cooling.h"
#include "config.h"
#include "dashboard.h"
#include "display.h"
#include "wifi_credentials.h"
#include "web_auth.h"
#ifdef ARDUINO
#include <WiFi.h>
#include <esp_ota_ops.h>  // esp_app_desc_t lives here on IDF 5.1.x
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "mock_commands.h"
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

#include <embedded_cli.h>

namespace commands {

// ─── Prompt answer buffer ────────────────────────────────────────────────────

static constexpr uint8_t maxLineLen = LINE_MAX_CHARS;

// Holds a prompt's answer (secret or confirmation), which skips the line editor.
static char    lineBuf[maxLineLen + 1];
static uint8_t lineLen = 0;

// ─── Line editor (embedded-cli) ──────────────────────────────────────────────

static constexpr uint16_t CLI_RX_BUFFER_BYTES  = 16;   ///< drained after every byte
static constexpr uint16_t CLI_CMD_BUFFER_BYTES = maxLineLen + 2;
static constexpr uint16_t CLI_HISTORY_BYTES    = 256;
static constexpr uint16_t CLI_MAX_BINDINGS     = 12;
static constexpr uint16_t CLI_STORAGE_BYTES    = 1024;

static CLI_UINT     s_cliStorage[BYTES_TO_CLI_UINTS(CLI_STORAGE_BYTES)];
static EmbeddedCli* s_cli        = nullptr;
static Print*       s_terminal   = nullptr;  ///< typed-character echo and the prompt
static Print*       s_commandOut = nullptr;  ///< command responses

#ifdef ARDUINO
// ─── OTA confirmation state ───────────────────────────────────────────────────
//
// 'run ota update' sets this flag and prompts the user to type 'yes'.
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
// 'set wifi network <ssid>', 'set dashboard password' and 'set ota password' set
// this.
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
                 "[ERR] Cannot run reinit while in %s - stop the system first",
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

/** Hands the drive level back to the state machine after a manual "set vout". */
static void releaseManualVout() {
    const state_machine::State state = state_machine::getState();
    // These states ramp the output themselves on the next update.
    if (state == state_machine::State::CoarseCooldown ||
        state == state_machine::State::FineCooldown ||
        state == state_machine::State::Shutdown) {
        amplifier::clearVoutOverride();
        return;
    }
    // The other running states hold the level they were entered with.
    if (state_machine::isRunning()) {
        amplifier::releaseVoutOverride();
        return;
    }
    // Stopped: update() ramps the output down once the override is gone.
    amplifier::clearVoutOverride();
}

static void handleStop(const char* /*args*/, Print& out) {
    if (state_machine::getState() == state_machine::State::Fault) {
        // Defer the stop — will suppress auto-start on next fault clear.
        state_machine::stop();
        out.println(F("[OK] Stop deferred - will take effect on fault clear"));
        return;
    }
    if (!state_machine::isRunning()) {
        if (!amplifier::hasVoutOverride()) {
            out.println(F("[ERR] Not currently running"));
            return;
        }
        releaseManualVout();
        out.println(F("[OK] Manual drive level released - ramping to 0"));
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
        if (!amplifier::hasVoutOverride()) {
            out.println(F("[ERR] System is already off"));
            return;
        }
        releaseManualVout();
        out.println(F("[OK] Manual drive level released - ramping to 0"));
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
    // Also silence the WebSocket broadcast.  Use `enable dashboard` to re-enable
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

/** Print the latest PT1000 measurement, for an ice-point calibration. */
static void handlePt1000(const char* /*args*/, Print& out) {
    const auto reading = cold_head::getPt1000Reading();
    if (!reading) {
        out.println(F("[ERR] No PT1000 reading (ADS1220 not answering, or temperature mocked)"));
        return;
    }
    char buf[80];
    out.println(cold_head::hasSensorFault() ? F("[OK] PT1000 (out of range, check the sensor):")
                                            : F("[OK] PT1000:"));
    snprintf(buf, sizeof(buf), "  Raw count : %ld", static_cast<long>(reading->rawCount));
    out.println(buf);
    snprintf(buf, sizeof(buf), "  Measured  : %.2f ohm = %.3f C",
             reading->measuredOhms, reading->measuredTempC);
    out.println(buf);
    snprintf(buf, sizeof(buf), "  Corrected : %.2f ohm = %.3f C (PT1000_R0 = %.2f)",
             reading->correctedOhms, reading->correctedTempC, PT1000_R0);
    out.println(buf);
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
        out.println(F("[ERR] WiFi is off - run 'enable wifi' first"));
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
        out.println(F("[ERR] Usage: set wifi network <ssid>  (1-32 characters; the passphrase is asked for next)"));
        return;
    }
    memcpy(s_pendingWifiSsid, args, ssidLen);
    s_pendingWifiSsid[ssidLen] = '\0';
    openSecretPrompt(SecretPrompt::WifiPassphrase);
    out.println(F("Enter the passphrase (8-64 characters), or 'open' for a network without one."));
    out.println(F("It is not echoed or logged. The prompt cancels after 60 s."));
}

/** Take @p line as the passphrase for the pending `set wifi network`, save, and reconnect. */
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
                    : F("[OK] WiFi credentials saved; WiFi is off - run 'enable wifi' to connect"));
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
    if (!OTA_REQUIRE_PASSWORD) {
        out.println(F("     OTA password: NOT REQUIRED (OTA_REQUIRE_PASSWORD is false) - anyone on the network can flash"));
    } else {
        out.println(web_auth::isOtaPasswordDefault() ? F("     OTA password: default - change it with 'set ota password'")
                                                     : F("     OTA password: set"));
    }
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
    dashboard::setWifiRadio(ON);
    out.println(F("[OK] WiFi on"));
}

static void handleWifiOff(const char* /*args*/, Print& out) {
    dashboard::setWifiRadio(OFF);
    out.println(F("[OK] WiFi off until reboot or 'enable wifi' ('set wifi onboot' sets the boot state)"));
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
        out.println(F("[ERR] Usage: set wifi onboot <true|false|1|0|on|off>"));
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
        out.println(F("[ERR] WiFi is off - run 'enable wifi' first"));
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
        out.println(F("[ERR] Usage: set wifi txpower <19.5|19|18.5|17|15|13|11|8.5|7|5|2|-1> (dBm)"));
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
/** `run touch calibration`: start the three-tap calibration on the display. */
static void handleTouchCalibration(const char* /*args*/, Print& out) {
    display::startTouchCalibration();
    out.println(F("[OK] Tap the three crosses on the display"));
}

static void handleVoutGet(const char* /*args*/, Print& out) {
    uint16_t val = amplifier::getLastRmsVoltage();
    char buf[48];
    snprintf(buf, sizeof(buf), "[OK] Voltage set to %uV", static_cast<unsigned>(val));
    out.println(buf);
}

/** `show bemf`: print the back-EMF estimate and the limit in force. */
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
        releaseManualVout();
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
                 "[ERR] set vout: invalid argument '%s' (expected 0-120V or 0-100%%)", args);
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
                 "[ERR] set vout: invalid argument '%s' (expected 0-120V or 0-100%%)", args);
        out.println(buf);
        return;
    }

    if (isPercent) {
        if (val > 100u) {
            char buf[64];
            snprintf(buf, sizeof(buf),
                     "[ERR] set vout: percent out of range '%u%%' (expected 0-100%%)",
                     static_cast<unsigned>(val));
            out.println(buf);
            return;
        }
        const float fraction = static_cast<float>(val) / 100.0f;
        amplifier::setVoutOverride(fraction);
        amplifier::setOutput(fraction);
        char buf[48];
        snprintf(buf, sizeof(buf), "[OK] Voltage set to %u%%", static_cast<unsigned>(val));
        out.println(buf);
    } else {
        if (val > static_cast<uint16_t>(AMPLIFIER_MAX_VOLTAGE_VAC)) {
            char buf[64];
            snprintf(buf, sizeof(buf),
                     "[ERR] set vout: voltage out of range '%uV' (expected 0-%uV)",
                     static_cast<unsigned>(val),
                     static_cast<unsigned>(AMPLIFIER_MAX_VOLTAGE_VAC));
            out.println(buf);
            return;
        }
        const float fraction = static_cast<float>(val) / AMPLIFIER_MAX_VOLTAGE_VAC;
        amplifier::setVoutOverride(fraction);
        amplifier::setOutput(fraction);
        char buf[48];
        snprintf(buf, sizeof(buf), "[OK] Voltage set to %uV", static_cast<unsigned>(val));
        out.println(buf);
    }
}
#endif // ARDUINO — handleVoutGet / handleVoutSet

// Raw SPI DAC write — bypasses all firmware DAC management.
// Identical to the working test sketch: re-inits SPI, toggles CS manually.
// Usage: "set dac raw <0-16383>"
static void handleDacRaw(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(F("[ERR] Usage: set dac raw <0-16383>"));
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

static void handleCoolingFan(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(F("[ERR] Usage: set cooling fan <0-255> | <0-100%> | auto"));
        out.println(F("       Plain number  = raw duty cycle (0-255)"));
        out.println(F("       With '%'      = fan speed 0-100%%"));
        out.println(F("       'enable cooling' = restore LUT control"));
        return;
    }

    if (strcmp(args, "auto") == 0) {
        cooling::setFanAuto();
        out.println(F("[OK] Fan back on LUT control"));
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
                 "[ERR] set cooling fan: invalid argument '%s' (expected <duty> or <%%>)", args);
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
                 "[ERR] set cooling fan: invalid argument '%s' (expected <duty> or <%%>)", args);
        out.println(buf);
        return;
    }

    if (isPercent) {
        if (val > 100u) {
            out.println(F("[ERR] set cooling fan: percentage must be 0-100"));
            return;
        }
        cooling::setFanSpeed(static_cast<uint8_t>(val), true);
        char buf[48];
        snprintf(buf, sizeof(buf), "[OK] Fan speed set to %u%% (LUT disabled)",
                 static_cast<unsigned>(val));
        out.println(buf);
    } else {
        if (val > 255u) {
            out.println(F("[ERR] set cooling fan: duty cycle must be 0-255"));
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
        out.println(F("[ERR] Usage: set cooling pump <0-255> | <0-100%> | auto"));
        out.println(F("       Plain number  = raw duty cycle (0-255)"));
        out.println(F("       With '%'      = pump speed 0-100%% (normalised)"));
        out.println(F("       'enable cooling' = restore LUT control"));
        return;
    }

    if (strcmp(args, "auto") == 0) {
        cooling::setPumpAuto();
        out.println(F("[OK] Pump back on LUT control"));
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
                 "[ERR] set cooling pump: invalid argument '%s' (expected <duty> or <%%>)", args);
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
                 "[ERR] set cooling pump: invalid argument '%s' (expected <duty> or <%%>)", args);
        out.println(buf);
        return;
    }

    if (isPercent) {
        // ── Normalised pump speed override (0–100 %) ─────────────────────
        if (val > 100u) {
            out.println(F("[ERR] set cooling pump: percentage must be 0-100"));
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
            out.println(F("[ERR] set cooling pump: duty cycle must be 0-255"));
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
        out.println(F("[ERR] Usage: set fault <reason>  (numeric mask or name, e.g. RmsOvervoltage)"));
        return;
    }
    if (state_machine::getState() == state_machine::State::Fault) {
        out.println(F("[ERR] Already in fault state - 'clear fault' first"));
        return;
    }
    state_machine::FaultReason reason;
    if (isdigit(static_cast<unsigned char>(*args))) {
        char* end = nullptr;
        const unsigned long mask = strtoul(args, &end, 10);
        while (*end == ' ' || *end == '\t') ++end;
        if (*end != '\0' || mask == 0u || mask > UINT8_MAX) {
            out.printf("[ERR] set fault: mask must be 1-255, got '%s'\n", args);
            return;
        }
        reason = static_cast<state_machine::FaultReason>(mask);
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
        amplifier::setRelayState(ON);
        out.println(F("[OK] relay.amplifier = ON"));
    } else if (strncmp(args, "off", 3) == 0 && (args[3] == '\0' || args[3] == ' ' || args[3] == '\t')) {
        amplifier::setRelayState(OFF);
        out.println(F("[OK] relay.amplifier = off"));
    } else {
        out.println(F("[ERR] Usage: set relay amplifier <on|off>"));
    }
}

static void handleRelayCompressor(const char* args, Print& out) {
    if (strncmp(args, "on",  2) == 0 && (args[2] == '\0' || args[2] == ' ' || args[2] == '\t')) {
        compressor::setRelayState(ON);
        out.println(F("[OK] relay.compressor = ON"));
    } else if (strncmp(args, "off", 3) == 0 && (args[3] == '\0' || args[3] == ' ' || args[3] == '\t')) {
        compressor::setRelayState(OFF);
        out.println(F("[OK] relay.compressor = off"));
    } else {
        out.println(F("[ERR] Usage: set relay compressor <on|off>"));
    }
}

#endif  // ARDUINO (relay handlers)

// ─── Compressor command handlers ──────────────────────────────────────────────
#ifdef ARDUINO

static void handleCompressorStart(const char* args, Print& out) {
    if (*args == '\0') {
        out.println(F("[ERR] Usage: start compressor <duration>  e.g.  1h30m0s  |  30m  |  45s"));
        return;
    }
    char errBuf[48];
    const uint32_t durationMs = conversions::parseDurationMs(args, errBuf, sizeof(errBuf));
    if (durationMs == 0u) {
        char buf[96];
        snprintf(buf, sizeof(buf),
                 "[ERR] start compressor: bad duration \"%s\" (%s)", args, errBuf);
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
        out.println(F("[ERR] Usage: set log level <0-5|off|error|warn|info|debug|verbose>"));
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

#ifdef ARDUINO
static void handleMockEnable(const char* /*args*/, Print& out)  { mock_commands::handleMock("enable", out); }
static void handleMockDisable(const char* /*args*/, Print& out) { mock_commands::handleMock("disable", out); }
static void handleMockStatus(const char* /*args*/, Print& out)  { mock_commands::handleMock("status", out); }
#endif

// ─── Command table ────────────────────────────────────────────────────────────
// Every name starts with a verb from verbs[] ("help" is the one exception).
// processLine() runs the longest name that matches, so order is free.

struct Verb {
    const char* name;
    const char* help;
};

static const Verb verbs[] = {
    {"start",    "Start the cooldown, or: start compressor <duration>"},
    {"stop",     "Abort the cooldown, or: stop compressor"},
    {"off",      "Power off the system entirely"},
    {"reboot",   "Reboot the system"},
#ifdef ARDUINO
    {"shutdown", "Shutdown the system"},
#endif
    {"show",     "Print a value or status; 'show' alone lists them"},
    {"set",      "Change a setting; 'set' alone lists them"},
    {"enable",   "Turn a feature on; 'enable' alone lists them"},
    {"disable",  "Turn a feature off; 'disable' alone lists them"},
    {"clear",    "Clear a fault or stored item; 'clear' alone lists them"},
    {"run",      "Run a one-off action; 'run' alone lists them"},
};

static const Command commandMap[] = {
    {"start",                    handleStart,              "Begin the cooldown process (from Off or Idle)"},
    {"stop",                     handleStop,               "Abort the process and return to Idle"},
    {"off",                      handleOff,                "Power off the system entirely"},
    {"reboot",                   handleReboot,             "Reboot the system"},
    {"help",                     handleHelp,               "List the verbs and their items; 'help <verb>' for one verb in full"},

    {"show status",              handleStatus,             "Print current state and running flag"},
    {"show summary",             handleSummary,            "Print a full snapshot of all system values"},
    {"show board",               handleBoard,              "Print compile-time board/platform info"},
    {"show fsm",                 handleFsmState,           "Print current FSM state with time-in-state and status"},
    {"show fsm history",         handleFsmHistory,         "Print recent FSM state transitions (newest first)"},
    {"show fault history",       handleFaultHistory,       "Print fault log with reason and clear method (newest first)"},
    {"show pt1000",              handlePt1000,             "Print the PT1000 raw count, resistance and temperature"},
    {"show wifi networks",       handleWifiScan,           "List visible WiFi networks (serial port only)"},
    {"show passwords",           handlePasswordStatus,     "Show whether the dashboard and OTA passwords are set"},

    {"set fault",                handleFaultPush,          "Push a fault record: set fault <reason>"},
    {"set cooling fan",          handleCoolingFan,         "Set fan: <0-255> raw duty, <0-100%> percent, or 'auto' to resume the LUT."},
    {"set cooling pump",         handleCoolingPump,        "Set pump: <0-255> raw duty, <0-100%> percent, or 'auto' to resume the LUT."},
    {"set wifi network",         handleWifiSet,            "Save a network: set wifi network <ssid>, then enter the passphrase when asked"},
    {"set wifi onboot",          handleWifiOnBoot,         "Start WiFi at boot: <true|false|1|0|on|off>; no argument prints the setting"},
    {"set dashboard password",   handleDashboardPassword,  "Set or remove the dashboard password (asked for on the next line)"},
    {"set ota password",         handleOtaPassword,        "Set the OTA update password (asked for on the next line)"},

    {"enable telemetry",         handleTelemetryOn,        "Enable telemetry output"},
    {"enable telemetry serial",  handleTelemetrySerialOn,  "Enable Serial frame dump"},
    {"enable telemetry delta",   handleTelemetryDeltaOn,   "Emit only changed values each tick"},
    {"enable cooling",           handleCoolingOn,          "Enable cooling system"},
    {"enable wifi",              handleWifiOn,             "Turn WiFi on until reboot"},

    {"disable telemetry",        handleTelemetryOff,       "Disable telemetry output"},
    {"disable telemetry serial", handleTelemetrySerialOff, "Disable Serial frame dump (default)"},
    {"disable telemetry delta",  handleTelemetryDeltaOff,  "Emit full frame each tick (default)"},
    {"disable cooling",          handleCoolingOff,         "Disable cooling system"},
    {"disable wifi",             handleWifiOff,            "Turn WiFi off until reboot"},

    {"clear fault",              handleFaultClear,         "Clear an active fault and return to Idle"},
    {"clear wifi network",       handleWifiForget,         "Erase the saved WiFi network and disconnect"},
    {"clear dashboard logins",   handleDashboardLogout,    "End every dashboard login, remembered ones included"},
#ifdef ARDUINO
    {"shutdown",                 handleShutdown,           "Shutdown the system"},
    {"start compressor",         handleCompressorStart,    "Start compressor run for <duration> (e.g. 1h30m, 45s)"},
    {"stop compressor",          handleCompressorStop,     "Stop the compressor immediately"},

    {"show wifi",                handleWifiStatus,         "Print WiFi link, signal, TX power and last disconnect reason"},
    {"show vout",                handleVoutGet,            "Get dac output voltage"},
    {"show bemf",                handleBackEmfGet,         "Show the back-EMF estimate and the limit in force"},
    {"show relay",               handleRelayStatus,        "Show current state of both relays"},
    {"show compressor",          handleCompressorStatus,   "Show compressor state, elapsed, and remaining run time"},
    {"show ota",                 handleOtaStatus,          "Print OTA partition info, firmware version, and endpoint URL"},
    {"show mock",                handleMockStatus,         "Print the sensor mock values"},

    {"set vout",                 handleVoutSet,            "Set dac output voltage (0-120V, 0-100%, or 'auto' to resume FSM)"},
    {"set bemf limit",           handleBackEmfLimitSet,    "Temporary back-EMF overstroke limit in V RMS (can only tighten; 0 removes)"},
    {"set wifi txpower",         handleWifiTxPower,        "Set max WiFi TX power in dBm until reboot; retries if not connected"},
    {"set relay amplifier",      handleRelayAmplifier,     "Energise or de-energise the amplifier relay (on|off)"},
    {"set relay compressor",     handleRelayCompressor,    "Energise or de-energise the compressor relay (on|off)"},
    {"set log level",            handleLogLevel,           "Set runtime log level: <0-5|off|error|warn|info|debug|verbose>"},
    {"set dac raw",              handleDacRaw,             "Raw SPI write to AD5453 (0-16383) - bypasses firmware DAC management"},
    // The rest of the line goes to mock_commands::handleMock().
    {"set mock",                 mock_commands::handleMock, "Sensor mock value: temp|rate|rms|current|voltage|stall|coldhead|ramp|relay"},

    {"enable dashboard",         handleDashboardOn,        "Enable dashboard WebSocket broadcasts"},
    {"enable mock",              handleMockEnable,         "Enter sensor mock mode"},
    {"disable dashboard",        handleDashboardOff,       "Disable dashboard WebSocket broadcasts"},
    {"disable mock",             handleMockDisable,        "Return to real sensors"},

    {"run reinit",               handleReinit,             "Re-initialize modules: 'run reinit' (all) or 'run reinit <name> [name...]'"},
    {"run touch calibration",    handleTouchCalibration,   "Calibrate the display touch panel (tap three crosses)"},
    {"run wifi retry",           handleWifiRetry,          "Start a new WiFi connection attempt now"},
    {"run ota update",           handleUpdateImage,        "Flash new firmware via HTTP upload (prompts for confirmation)"},
#endif
};

// ─── Help ─────────────────────────────────────────────────────────────────────

/** Widest help line; a log line holds logger::MAX_MSG_LEN - 1 characters. */
static constexpr uint8_t HELP_LINE_CHARS = 100;

/** Column the items start in, after the verb. */
static constexpr uint8_t HELP_ITEM_COLUMN = 12;

/** @return the part of @p name after "<verb> ", or nullptr if it is not one of the verb's commands. */
static const char* itemOfVerb(const char* name, const char* verb, size_t verbLen) {
    if (strncmp(name, verb, verbLen) != 0 || name[verbLen] != ' ') { return nullptr; }
    return name + verbLen + 1;
}

/** @return true if @p name is one of the verbs. */
static bool isVerb(const char* name, size_t nameLen) {
    for (const Verb& verb : verbs) {
        if (strlen(verb.name) == nameLen && strncmp(verb.name, name, nameLen) == 0) { return true; }
    }
    return false;
}

/**
 * Write the items of @p verb that share the first word of @p item as one
 * entry: "wifi network|onboot|txpower", or "telemetry [serial|delta]" when
 * the word is also a command by itself.
 */
static void formatItemGroup(const char* verb, size_t verbLen, const char* item, char* text, size_t textSize) {
    const size_t wordLen = strcspn(item, " ");
    char   tails[72]   = "";
    bool   wordAlone   = false;
    for (const Command& candidate : commandMap) {
        const char* other = itemOfVerb(candidate.name, verb, verbLen);
        if (other == nullptr || strcspn(other, " ") != wordLen || strncmp(other, item, wordLen) != 0) { continue; }
        if (other[wordLen] == '\0') { wordAlone = true; continue; }
        const size_t used = strlen(tails);
        snprintf(tails + used, sizeof(tails) - used, "%s%s", used > 0 ? "|" : "", other + wordLen + 1);
    }

    if (tails[0] == '\0') {
        snprintf(text, textSize, "%.*s", static_cast<int>(wordLen), item);
    } else if (wordAlone) {
        snprintf(text, textSize, "%.*s [%s]", static_cast<int>(wordLen), item, tails);
    } else {
        snprintf(text, textSize, "%.*s %s", static_cast<int>(wordLen), item, tails);
    }
}

/** @return true if an earlier command of @p verb has the same first item word as @p item. */
static bool itemGroupSeen(const char* verb, size_t verbLen, const Command& command, const char* item) {
    const size_t wordLen = strcspn(item, " ");
    for (const Command& earlier : commandMap) {
        if (&earlier == &command) { return false; }
        const char* other = itemOfVerb(earlier.name, verb, verbLen);
        if (other != nullptr && strcspn(other, " ") == wordLen && strncmp(other, item, wordLen) == 0) { return true; }
    }
    return false;
}

/**
 * Print a verb and the items it takes on one line, wrapped at
 * HELP_LINE_CHARS. The items are in brackets when the verb also runs alone.
 */
static void printVerbOverview(const Verb& verb, Print& out) {
    const size_t verbLen = strlen(verb.name);
    bool runsAlone = false;
    bool hasItems  = false;
    for (const Command& candidate : commandMap) {
        if (strcmp(candidate.name, verb.name) == 0) { runsAlone = true; }
        if (itemOfVerb(candidate.name, verb.name, verbLen) != nullptr) { hasItems = true; }
    }

    if (!hasItems) {
        out.printf("  %s\n", verb.name);
        return;
    }

    char line[HELP_LINE_CHARS + 1];
    snprintf(line, sizeof(line), "  %-*s", HELP_ITEM_COLUMN - 2, verb.name);

    bool firstGroup = true;
    for (const Command& candidate : commandMap) {
        const char* item = itemOfVerb(candidate.name, verb.name, verbLen);
        if (item == nullptr || itemGroupSeen(verb.name, verbLen, candidate, item)) { continue; }

        char group[96];
        formatItemGroup(verb.name, verbLen, item, group, sizeof(group));
        const char* lead = firstGroup ? (runsAlone ? "[" : "") : " | ";
        if (strlen(line) + strlen(lead) + strlen(group) + 1 > HELP_LINE_CHARS) {
            out.println(line);
            snprintf(line, sizeof(line), "%*s", HELP_ITEM_COLUMN, "");
            lead = "| ";
        }
        const size_t used = strlen(line);
        snprintf(line + used, sizeof(line) - used, "%s%s", lead, group);
        firstGroup = false;
    }
    const size_t used = strlen(line);
    snprintf(line + used, sizeof(line) - used, "%s", runsAlone ? "]" : "");
    out.println(line);
}

/** Print every command of @p verb with its description. */
static void printVerbCommands(const char* verb, size_t verbLen, Print& out) {
    for (const Command& candidate : commandMap) {
        const bool isBare = strlen(candidate.name) == verbLen && strncmp(candidate.name, verb, verbLen) == 0;
        if (!isBare && (strncmp(candidate.name, verb, verbLen) != 0 || candidate.name[verbLen] != ' ')) { continue; }
        out.printf("  %-24s  %s\n", candidate.name, candidate.help);
    }
}

/** "help": one line per verb. "help <verb>": that verb's commands in full. */
static void handleHelp(const char* args, Print& out) {
    const size_t verbLen = strcspn(args, " \t");
    if (verbLen == 0) {
        out.println(F("[OK] Commands. 'help <verb>' lists a verb's commands in full:"));
        for (const Verb& verb : verbs) { printVerbOverview(verb, out); }
        out.println("");
        return;
    }
    if (!isVerb(args, verbLen)) {
        out.printf("[ERR] '%.*s' is not a verb  (type 'help')\n", static_cast<int>(verbLen), args);
        return;
    }
    out.printf("[OK] %.*s commands:\n", static_cast<int>(verbLen), args);
    printVerbCommands(args, verbLen, out);
    out.println("");
}

// ─── Line editor bindings ─────────────────────────────────────────────────────
// Each verb is bound, which gives it the editor's help and tab completion.

/** Rebuild "<name> <args>" and run it through the command table. */
static void runFromEditor(const char* name, const char* args) {
    char line[maxLineLen + 2];
    snprintf(line, sizeof(line), "%s %s", name, args != nullptr ? args : "");
    processLine(line, *s_commandOut);
}

/** Editor callback for a bound verb; @p context is the verb's name. */
static void editorRunVerb(EmbeddedCli* /*cli*/, char* args, void* context) {
    runFromEditor(static_cast<const char*>(context), args);
}

/** Editor callback for anything unbound, so the table reports it. */
static void editorOnCommand(EmbeddedCli* /*cli*/, CliCommand* command) {
    runFromEditor(command->name, command->args);
}

static void editorWriteChar(EmbeddedCli* /*cli*/, char outgoingChar) {
    s_terminal->write(static_cast<uint8_t>(outgoingChar));
}

/** Build the line editor in its static buffer and add the bindings. */
static void createLineEditor() {
    EmbeddedCliConfig* config  = embeddedCliDefaultConfig();
    config->rxBufferSize       = CLI_RX_BUFFER_BYTES;
    config->cmdBufferSize      = CLI_CMD_BUFFER_BYTES;
    config->historyBufferSize  = CLI_HISTORY_BYTES;
    config->maxBindingCount    = CLI_MAX_BINDINGS;
    config->cliBuffer          = s_cliStorage;
    config->cliBufferSize      = sizeof(s_cliStorage);
    config->enableAutoComplete = false;  // Tab still completes; no live suggestions

    s_cli = embeddedCliNew(config);  // nullptr if the buffer is too small
    if (s_cli == nullptr) { return; }

    s_cli->writeChar = editorWriteChar;
    s_cli->onCommand = editorOnCommand;
    for (const Verb& verb : verbs) {
        embeddedCliAddBinding(s_cli, {verb.name, verb.help, false,
                                      const_cast<char*>(verb.name), editorRunVerb});
    }
}

/** @return true while the next line answers the 'run ota update' confirmation. */
static bool confirmationPending() {
#ifdef ARDUINO
    return s_awaitingUpdateConfirm;
#else
    return false;
#endif
}

/** @return true while the next line answers a hidden or confirmation prompt. */
static bool promptPending() {
    return confirmationPending() || s_secretPrompt != SecretPrompt::None;
}

/**
 * Find the longest command name that starts @p line and is followed by
 * end-of-string, space, or tab.
 * @param nameLen  Set to the length of the matched name.
 * @return nullptr if nothing matches.
 */
static const Command* findCommand(const char* line, size_t& nameLen) {
    const Command* bestMatch = nullptr;
    nameLen = 0;
    for (const Command& candidate : commandMap) {
        const size_t candidateLen = strlen(candidate.name);
        if (candidateLen <= nameLen || strncmp(candidate.name, line, candidateLen) != 0) { continue; }
        if (line[candidateLen] != '\0' && line[candidateLen] != ' ' && line[candidateLen] != '\t') { continue; }
        bestMatch = &candidate;
        nameLen   = candidateLen;
    }
    return bestMatch;
}

/**
 * @return true for commands only the USB serial console may run: the ones that
 *         open a prompt (secrets, OTA confirmation) or print only to the port.
 */
static bool isSerialOnly(const Command& command) {
#ifdef ARDUINO
    if (command.handler == handleUpdateImage) { return true; }
#endif
    return command.handler == handleWifiSet || command.handler == handleDashboardPassword ||
           command.handler == handleOtaPassword || command.handler == handleWifiScan;
}

/**
 * A known verb with nothing that matches after it: list what the verb takes.
 * @return false if the first word of @p line is not a verb.
 */
static bool printVerbUsage(const char* line, size_t tokenLen, Print& out) {
    if (!isVerb(line, tokenLen)) { return false; }

    out.printf("[ERR] Usage: %.*s <item>, one of:\n", static_cast<int>(tokenLen), line);
    for (const Command& candidate : commandMap) {
        if (itemOfVerb(candidate.name, line, tokenLen) == nullptr) { continue; }
        out.printf("  %-24s  %s\n", candidate.name, candidate.help);
    }
    return true;
}

// ─── Public API ───────────────────────────────────────────────────────────────

void processLine(const char* line, Print& out) {
#ifdef ARDUINO
    if (xTaskGetCurrentTaskHandle() != s_commandTask) {
        out.println(F("[ERR] Commands must run on the loop task"));
        return;
    }
#endif
    const logger::CommandScope commandScope;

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

    size_t         bestNameLen = 0;
    const Command* bestMatch   = findCommand(line, bestNameLen);

    const char* tokenEnd = line;
    while (*tokenEnd && *tokenEnd != ' ' && *tokenEnd != '\t') { ++tokenEnd; }
    const size_t tokenLen = static_cast<size_t>(tokenEnd - line);

    // Echo. A network name stays out of the log, so the arguments of
    // 'set wifi network' and of any line that matched nothing are left out.
    if (bestMatch == nullptr && !confirmationPending()) {
        out.printf("[commands] Received > %.*s\n", static_cast<int>(tokenLen), line);
    } else if (bestMatch != nullptr && bestMatch->handler == handleWifiSet) {
        out.println(F("[commands] Received > set wifi network <hidden>"));
    } else {
        out.printf("[commands] Received > %s\n", line);
    }

#ifdef ARDUINO
    // ── OTA confirmation intercept ────────────────────────────────────────────
    // When the operator has typed 'run ota update' we enter a confirmation gate.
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
                out.println(F("     (WiFi not connected - connect first, then run 'show ota' for the URL)"));
            }
            out.println("");
        } else {
            out.println(F("[OK] Update cancelled."));
            out.println("");
        }
        return;
    }
#endif

    if (bestMatch != nullptr) {
        const char* args = line + bestNameLen;
        while (*args == ' ' || *args == '\t') { ++args; }
        bestMatch->handler(args, out);
        return;
    }

    if (printVerbUsage(line, tokenLen, out)) { return; }

    // Unknown — show just the first token so the message stays tidy.
    char msg[80];
    snprintf(msg, sizeof(msg),
             "[ERR] Unknown command: '%.*s'  (type 'help')",
             static_cast<int>(tokenLen), line);
    out.println(msg);
}

void processWebLine(const char* line, Print& out) {
    while (*line == ' ' || *line == '\t') { ++line; }
    if (*line == '\0') { return; }
    const logger::CommandScope commandScope;

    // An open prompt belongs to the serial console: a web line must not answer it.
    if (promptPending()) {
        out.println(F("[ERR] The serial console is waiting for an answer; web command not run"));
        return;
    }

    size_t         nameLen = 0;
    const Command* match   = findCommand(line, nameLen);
    if (match != nullptr && isSerialOnly(*match)) {
        // Name only: the arguments may hold a network name.
        out.printf("[ERR] '%s' is only available on the USB serial console\n", match->name);
        return;
    }
    processLine(line, out);
}

/** Print @p text as a JSON string, escaping quotes and backslashes. */
static void printJsonString(const char* text, Print& out) {
    out.print("\"");
    for (; *text != '\0'; ++text) {
        if (*text == '"' || *text == '\\') { out.print("\\"); }
        const char single[2] = {*text, '\0'};
        out.print(single);
    }
    out.print("\"");
}

void printWebCommandsJson(Print& out) {
    out.print("[");
    bool first = true;
    for (const Command& command : commandMap) {
        if (isSerialOnly(command)) { continue; }
        if (!first) { out.print(","); }
        first = false;
        out.print("{\"name\":");
        printJsonString(command.name, out);
        out.print(",\"help\":");
        printJsonString(command.help, out);
        out.print("}");
    }
    out.print("]");
}

void init() {
    s_secretPrompt = SecretPrompt::None;
    lineLen      = 0;
    lineBuf[0]   = '\0';
    s_terminal   = nullptr;
    s_commandOut = nullptr;
    createLineEditor();
#ifdef ARDUINO
    s_commandTask = xTaskGetCurrentTaskHandle();  // setup() runs on the loop task
    if (s_cli == nullptr) { Log.println(F("[ERR] Console line editor buffer too small")); }
    setConsoleSinks(Serial, Log);
#endif
}

void setConsoleSinks(Print& terminal, Print& out) {
    s_terminal   = &terminal;
    s_commandOut = &out;
}

void consoleInput(char incomingChar) {
    if (s_cli == nullptr || s_commandOut == nullptr) { return; }

    if (!promptPending()) {
        embeddedCliReceiveChar(s_cli, incomingChar);
        embeddedCliProcess(s_cli);
        return;
    }

    // A prompt's answer skips the editor: no echo and no history.
    if (incomingChar != '\r' && incomingChar != '\n') {
        if (lineLen < maxLineLen) { lineBuf[lineLen++] = incomingChar; }
        return;
    }
    if (lineLen == 0) { return; }
    lineBuf[lineLen] = '\0';
    lineLen          = 0;
    processLine(lineBuf, *s_commandOut);
}

void service() {
#ifdef ARDUINO
    if (secretPromptExpired()) {
        s_secretPrompt = SecretPrompt::None;
        lineLen        = 0;
        Log.println(F("[ERR] The prompt timed out; nothing saved"));
    }

    while (Serial.available()) {
        consoleInput(static_cast<char>(Serial.read()));
    }
#endif
}

} // namespace commands
