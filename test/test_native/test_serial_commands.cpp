/**
 * @file test_serial_commands.cpp
 * @brief Unit tests for the custom serial command handler.
 *
 * Tests call processLine() directly with a stub Print so that responses
 * can be inspected without real hardware.  main() lives in test_state_machine.cpp
 * and calls run_serial_command_tests() defined at the bottom of this file.
 */

#include <unity.h>
#include <cstring>
#include "Print.h"
#include "serial_commands.h"
#include "state_machine.h"
#include "telemetry.h"
#include "cooling.h"
#include "config.h"
#include "tick.h"
#include "wifi_credentials.h"
#include "dashboard.h"
#include "wifi_stub.h"
#include "web_auth.h"
#include "web_auth_stub.h"

extern "C" void stub_setMillis(uint32_t ms);

// ---------------------------------------------------------------------------
// Test helper: reset all state before each serial command test.
// ---------------------------------------------------------------------------

static void resetAll() {
    stub_setMillis(0);
    tick::setNowMs(0); state_machine::init();
    serial_commands::init();
    telemetry::enable();  // always start with telemetry on
    cooling::disable();   // reset fan speed and enabled state
    wifi_stub::reset();
    web_auth_stub::reset();
}

// ---------------------------------------------------------------------------
// Dispatch / parsing
// ---------------------------------------------------------------------------

void test_sc_empty_line_produces_no_output() {
    resetAll();
    Print output;
    serial_commands::processLine("", output);
    TEST_ASSERT_EQUAL_UINT32(0, output.length());
}

void test_sc_whitespace_only_produces_no_output() {
    resetAll();
    Print output;
    serial_commands::processLine("   \t  ", output);
    TEST_ASSERT_EQUAL_UINT32(0, output.length());
}

void test_sc_unknown_command_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("frobniculate", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
}

void test_sc_command_with_leading_whitespace() {
    resetAll();
    Print output;
    serial_commands::processLine("  show status", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
}

void test_sc_command_with_trailing_garbage_still_matches() {
    // The longest matching name runs and the rest is its argument, so "status blah" == "show status".
    resetAll();
    Print output;
    serial_commands::processLine("show status blah blah", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
}

// ---------------------------------------------------------------------------
// start
// ---------------------------------------------------------------------------

void test_sc_start_from_off_succeeds() {
    resetAll();
    Print output;
    serial_commands::processLine("start", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::CoarseCooldown),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_start_from_idle_succeeds() {
    resetAll();
    tick::setNowMs(100); state_machine::start();    // → CoarseCooldown
    tick::setNowMs(200); state_machine::stop();     // → Shutdown (not Idle directly)
    // Advance through the Shutdown duration so the state machine reaches Idle.
    const uint32_t tIdle = 200 + SHUTDOWN_DURATION_MS;
    stub_setMillis(tIdle);
    tick::setNowMs(tIdle);
    state_machine::update(295.0f, 0.0f, 0.0f, false);
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Idle),
                      static_cast<int8_t>(state_machine::getState()));
    Print output;
    stub_setMillis(tIdle + 100);
    serial_commands::processLine("start", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::CoarseCooldown),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_start_when_already_running_returns_error() {
    resetAll();
    tick::setNowMs(100); state_machine::start();  // already running
    Print output;
    serial_commands::processLine("start", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    // State must not change.
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::CoarseCooldown),
                      static_cast<int8_t>(state_machine::getState()));
}

// ---------------------------------------------------------------------------
// stop
// ---------------------------------------------------------------------------

void test_sc_stop_when_running_succeeds() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    stub_setMillis(200);
    tick::setNowMs(200);
    Print output;
    serial_commands::processLine("stop", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(state_machine::isRunning());
    // stop() enters Shutdown first; Idle is only reached after SHUTDOWN_DURATION_MS.
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Shutdown),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_stop_when_not_running_returns_error() {
    resetAll();  // Off, not running
    Print output;
    serial_commands::processLine("stop", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
}

// ---------------------------------------------------------------------------
// off
// ---------------------------------------------------------------------------

void test_sc_off_from_running_succeeds() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    stub_setMillis(200);
    tick::setNowMs(200);
    Print output;
    serial_commands::processLine("off", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_off_from_idle_succeeds() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    tick::setNowMs(200); state_machine::stop();   // → Shutdown
    Print output;
    stub_setMillis(300);
    tick::setNowMs(300);
    serial_commands::processLine("off", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
}

void test_sc_off_when_already_off_returns_error() {
    resetAll();  // starts in Off
    Print output;
    serial_commands::processLine("off", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    TEST_ASSERT_EQUAL(static_cast<int8_t>(state_machine::State::Off),
                      static_cast<int8_t>(state_machine::getState()));
}

// ---------------------------------------------------------------------------
// show status
// ---------------------------------------------------------------------------

void test_sc_status_returns_ok() {
    resetAll();
    Print output;
    serial_commands::processLine("show status", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
}

void test_sc_status_contains_state_name() {
    resetAll();
    Print output;
    serial_commands::processLine("show status", output);
    // In Off state the state name is "Off"
    TEST_ASSERT_TRUE(output.contains("Off"));
}

void test_sc_status_shows_running_yes_when_running() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    Print output;
    serial_commands::processLine("show status", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(output.contains("yes"));
}

void test_sc_status_shows_running_no_when_stopped() {
    resetAll();
    Print output;
    serial_commands::processLine("show status", output);
    TEST_ASSERT_TRUE(output.contains("no"));
}

// ---------------------------------------------------------------------------
// help
// ---------------------------------------------------------------------------

void test_sc_help_lists_verbs_and_items() {
    resetAll();
    Print output;
    serial_commands::processLine("help", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(output.contains("\n  start"));
    TEST_ASSERT_TRUE(output.contains("\n  off\n"));
    TEST_ASSERT_TRUE(output.contains("status | summary | board"));
    // Items sharing a first word are merged; brackets when the word runs alone.
    TEST_ASSERT_TRUE(output.contains("cooling fan|pump"));
    TEST_ASSERT_TRUE(output.contains("telemetry [serial|delta]"));
    // The descriptions are left to 'help <verb>'.
    TEST_ASSERT_FALSE(output.contains("Print current state"));
}

/** Every `help` line starts with a verb, or continues the line above it. */
void test_sc_help_entries_start_with_a_verb() {
    static const char* const allowedWords[] = {"start", "stop", "off", "reboot", "shutdown", "show", "set",
                                               "enable", "disable", "clear", "run"};
    resetAll();
    Print output;
    serial_commands::processLine("help", output);
    TEST_ASSERT_LESS_THAN_UINT32(Print::kCapacity - 1, output.length());  // nothing truncated

    // Entries are the lines indented by exactly two spaces.
    size_t entryCount = 0;
    for (const char* entry = strstr(output.str(), "\n  "); entry != nullptr; entry = strstr(entry + 1, "\n  ")) {
        const char* word = entry + 3;
        if (*word == ' ') { continue; }  // continuation line
        const size_t wordLen = strcspn(word, " \n");
        bool isAllowed = false;
        for (const char* allowedWord : allowedWords) {
            if (strlen(allowedWord) == wordLen && strncmp(word, allowedWord, wordLen) == 0) { isAllowed = true; }
        }
        TEST_ASSERT_TRUE_MESSAGE(isAllowed, word);
        ++entryCount;
    }
    TEST_ASSERT_GREATER_THAN_UINT32(0, entryCount);
}

/** A log line holds 127 characters, so no help line may be longer. */
void test_sc_help_lines_fit_a_log_line() {
    static const char* const lines[] = {"help", "help show", "help set"};
    for (const char* line : lines) {
        resetAll();
        Print output;
        serial_commands::processLine(line, output);
        for (const char* start = output.str(); *start != '\0';) {
            const size_t lineLen = strcspn(start, "\n");
            TEST_ASSERT_LESS_THAN_UINT32_MESSAGE(128, lineLen, start);
            start += lineLen + (start[lineLen] == '\n' ? 1 : 0);
        }
    }
}

void test_sc_help_verb_lists_its_commands_in_full() {
    resetAll();
    Print output;
    serial_commands::processLine("help show", output);
    TEST_ASSERT_TRUE(output.contains("[OK] show commands:"));
    TEST_ASSERT_TRUE(output.contains("show status"));
    TEST_ASSERT_TRUE(output.contains("Print current state and running flag"));
    TEST_ASSERT_FALSE(output.contains("set fault"));
}

void test_sc_help_unknown_verb_is_an_error() {
    resetAll();
    Print output;
    serial_commands::processLine("help bogus", output);
    TEST_ASSERT_TRUE(output.contains("[ERR] 'bogus' is not a verb"));
}

void test_sc_bare_or_unknown_item_prints_verb_usage() {
    static const char* const lines[] = {"show", "show bogus"};
    for (const char* line : lines) {
        resetAll();
        Print output;
        serial_commands::processLine(line, output);
        TEST_ASSERT_TRUE_MESSAGE(output.contains("[ERR] Usage: show <item>, one of:"), line);
        TEST_ASSERT_TRUE_MESSAGE(output.contains("show status"), line);
    }
}

// ---------------------------------------------------------------------------
// show board
// ---------------------------------------------------------------------------

void test_sc_board_returns_ok() {
    resetAll();
    Print output;
    serial_commands::processLine("show board", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
}

// ---------------------------------------------------------------------------
// show summary
// ---------------------------------------------------------------------------

void test_sc_summary_returns_ok() {
    resetAll();
    Print output;
    serial_commands::processLine("show summary", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
}

void test_sc_summary_contains_state_name() {
    resetAll();
    Print output;
    serial_commands::processLine("show summary", output);
    // In Off state the machine reports "Off"
    TEST_ASSERT_TRUE(output.contains("Off"));
}

void test_sc_summary_shows_running_status() {
    resetAll();
    tick::setNowMs(100); state_machine::start();
    Print output;
    serial_commands::processLine("show summary", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(output.contains("yes"));  // running: yes
}

// ---------------------------------------------------------------------------
// enable / disable telemetry
// ---------------------------------------------------------------------------

void test_sc_telemetry_off_disables() {
    resetAll();
    TEST_ASSERT_TRUE(telemetry::isEnabled());
    Print output;
    serial_commands::processLine("disable telemetry", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(telemetry::isEnabled());
}

void test_sc_telemetry_on_enables() {
    resetAll();
    telemetry::disable();  // start disabled
    Print output;
    serial_commands::processLine("enable telemetry", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(telemetry::isEnabled());
}

void test_sc_telemetry_off_idempotent() {
    // Disabling twice should not error.
    resetAll();
    Print output;
    serial_commands::processLine("disable telemetry", output);
    output.reset();
    serial_commands::processLine("disable telemetry", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(telemetry::isEnabled());
}

// ---------------------------------------------------------------------------
// enable / disable telemetry serial
// ---------------------------------------------------------------------------

void test_sc_telemetry_serial_on_enables() {
    resetAll();
    telemetry::disableSerial();
    Print output;
    serial_commands::processLine("enable telemetry serial", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(telemetry::isSerialEnabled());
    // Must not be swallowed by the shorter "enable telemetry" command.
    TEST_ASSERT_TRUE(telemetry::isEnabled());
}

void test_sc_telemetry_serial_off_disables() {
    resetAll();
    telemetry::enableSerial();
    Print output;
    serial_commands::processLine("disable telemetry serial", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_FALSE(telemetry::isSerialEnabled());
}

// ---------------------------------------------------------------------------
// set cooling fan <N>
// ---------------------------------------------------------------------------

void test_sc_cooling_fan_sets_speed() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan 40%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(40u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_zero_turns_off_fan() {
    resetAll();
    cooling::setFanSpeed(75);  // pre-set non-zero
    Print output;
    serial_commands::processLine("set cooling fan 0%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_100_percent() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan 100%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT8(100u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_no_arg_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
}

void test_sc_cooling_fan_out_of_range_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan 101%", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    // Fan speed must not have changed.
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_non_numeric_returns_error() {
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan abc", output);
    TEST_ASSERT_TRUE(output.contains("[ERR]"));
    TEST_ASSERT_EQUAL_UINT8(0u, cooling::getFanSpeed());
}

void test_sc_cooling_fan_does_not_match_cooling_on() {
    // Sending "set cooling fan 50%" must not accidentally trigger "cooling on".
    resetAll();
    Print output;
    serial_commands::processLine("set cooling fan 50%", output);
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    // cooling::enable() sets the pump on; it should NOT have been called.
    TEST_ASSERT_FALSE(cooling::isCoolingPumpOn());
    TEST_ASSERT_EQUAL_UINT8(50u, cooling::getFanSpeed());
}

// ---------------------------------------------------------------------------
// wifi credentials
// ---------------------------------------------------------------------------

void test_sc_wifi_set_echo_hides_network_name() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi network MyNetwork", p);
    TEST_ASSERT_TRUE(p.contains("set wifi network <hidden>"));
    TEST_ASSERT_FALSE(p.contains("MyNetwork"));
}

void test_sc_wifi_set_saves_and_requests_reconnect() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi network My Network  ", p);
    TEST_ASSERT_FALSE(wifi_stub::hasSaved());  // nothing saved until the passphrase arrives
    serial_commands::processLine("correct horse", p);
    TEST_ASSERT_TRUE(p.contains("[OK]"));
    TEST_ASSERT_EQUAL_STRING("My Network", wifi_stub::savedSsid());  // spaces kept, trailing trimmed
    TEST_ASSERT_EQUAL_STRING("correct horse", wifi_stub::savedPassphrase());
    TEST_ASSERT_TRUE(wifi_stub::reloadRequested());
}

void test_sc_wifi_passphrase_never_printed() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi network MyNetwork", p);
    serial_commands::processLine("hunter2hunter2", p);
    TEST_ASSERT_FALSE(p.contains("hunter2"));
    TEST_ASSERT_FALSE(p.contains("MyNetwork"));
}

void test_sc_wifi_passphrase_is_not_run_as_a_command() {
    resetAll();
    state_machine::init();
    Print p;
    serial_commands::processLine("set wifi network MyNetwork", p);
    serial_commands::processLine("start now please", p);
    TEST_ASSERT_FALSE(state_machine::isRunning());
    TEST_ASSERT_EQUAL_STRING("start now please", wifi_stub::savedPassphrase());
}

void test_sc_wifi_set_open_network() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi network Guest", p);
    serial_commands::processLine("open", p);
    TEST_ASSERT_TRUE(wifi_stub::hasSaved());
    TEST_ASSERT_EQUAL_STRING("", wifi_stub::savedPassphrase());
}

void test_sc_wifi_set_short_passphrase_saves_nothing() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi network MyNetwork", p);
    serial_commands::processLine("short", p);
    TEST_ASSERT_TRUE(p.contains("[ERR]"));
    TEST_ASSERT_FALSE(p.contains("short\n"));
    TEST_ASSERT_FALSE(wifi_stub::hasSaved());
    TEST_ASSERT_FALSE(wifi_stub::reloadRequested());

    // The prompt is over: the next line is an ordinary command again.
    p.reset();
    serial_commands::processLine("show status", p);
    TEST_ASSERT_TRUE(p.contains("[OK]"));
}

void test_sc_wifi_set_rejects_bad_ssid() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi network", p);
    TEST_ASSERT_TRUE(p.contains("[ERR]"));
    p.reset();
    serial_commands::processLine("set wifi network 123456789012345678901234567890123", p);  // 33
    TEST_ASSERT_TRUE(p.contains("[ERR]"));

    // No prompt was opened, so this is a command, not a passphrase.
    p.reset();
    serial_commands::processLine("show status", p);
    TEST_ASSERT_TRUE(p.contains("[OK]"));
    TEST_ASSERT_FALSE(wifi_stub::hasSaved());
}

void test_sc_wifi_set_times_out() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi network MyNetwork", p);
    stub_setMillis(60000);
    serial_commands::processLine("show status", p);
    TEST_ASSERT_TRUE(p.contains("timed out"));
    TEST_ASSERT_TRUE(p.contains("Received > show status"));
    TEST_ASSERT_FALSE(wifi_stub::hasSaved());
}

void test_sc_wifi_set_reports_flash_failure() {
    resetAll();
    wifi_stub::setSaveFails(true);
    Print p;
    serial_commands::processLine("set wifi network MyNetwork", p);
    serial_commands::processLine("hunter2hunter2", p);
    TEST_ASSERT_TRUE(p.contains("[ERR]"));
    TEST_ASSERT_FALSE(wifi_stub::reloadRequested());
}

void test_sc_wifi_forget_erases_and_reloads() {
    resetAll();
    wifi_credentials::save("MyNetwork", "hunter2hunter2");
    Print p;
    serial_commands::processLine("clear wifi network", p);
    TEST_ASSERT_TRUE(p.contains("[OK]"));
    TEST_ASSERT_FALSE(wifi_stub::hasSaved());
    TEST_ASSERT_TRUE(wifi_stub::reloadRequested());
}

void test_sc_wifi_on_off_do_not_touch_the_boot_setting() {
    resetAll();
    Print p;
    serial_commands::processLine("disable wifi", p);
    TEST_ASSERT_FALSE(dashboard::isWifiEnabled());
    TEST_ASSERT_TRUE(wifi_stub::onBoot());
    serial_commands::processLine("enable wifi", p);
    TEST_ASSERT_TRUE(dashboard::isWifiEnabled());
}

void test_sc_wifi_onboot_accepts_each_spelling() {
    static const char* const offWords[] = {"false", "0", "off", "FALSE", "Off"};
    static const char* const onWords[]  = {"true", "1", "on", "TRUE", "On"};
    char line[32];
    for (size_t wordIndex = 0; wordIndex < 5; ++wordIndex) {
        resetAll();
        Print p;
        snprintf(line, sizeof(line), "set wifi onboot %s", offWords[wordIndex]);
        serial_commands::processLine(line, p);
        TEST_ASSERT_FALSE_MESSAGE(wifi_stub::onBoot(), line);
        snprintf(line, sizeof(line), "set wifi onboot %s", onWords[wordIndex]);
        serial_commands::processLine(line, p);
        TEST_ASSERT_TRUE_MESSAGE(wifi_stub::onBoot(), line);
        TEST_ASSERT_TRUE(dashboard::isWifiEnabled());  // the running state is untouched
    }
}

void test_sc_wifi_onboot_rejects_other_words() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi onboot maybe", p);
    TEST_ASSERT_TRUE(p.contains("[ERR]"));
    TEST_ASSERT_TRUE(wifi_stub::onBoot());
}

void test_sc_wifi_onboot_without_argument_prints_setting() {
    resetAll();
    Print p;
    serial_commands::processLine("set wifi onboot off", p);
    p.reset();
    serial_commands::processLine("set wifi onboot", p);
    TEST_ASSERT_TRUE(p.contains("on boot: off"));
}

void test_sc_wifi_scan_refused_while_off() {
    resetAll();
    Print p;
    serial_commands::processLine("disable wifi", p);
    serial_commands::processLine("show wifi networks", p);
    TEST_ASSERT_TRUE(p.contains("[ERR]"));
    TEST_ASSERT_FALSE(wifi_stub::scanRequested());

    serial_commands::processLine("enable wifi", p);
    serial_commands::processLine("show wifi networks", p);
    TEST_ASSERT_TRUE(wifi_stub::scanRequested());
}

// ---------------------------------------------------------------------------
// dashboard / OTA passwords
// ---------------------------------------------------------------------------

void test_sc_dashboard_password_is_saved_and_never_printed() {
    resetAll();
    Print p;
    serial_commands::processLine("set dashboard password", p);
    TEST_ASSERT_EQUAL_STRING("", web_auth_stub::dashboardPassword());  // not until the next line
    serial_commands::processLine("s3cret-dash", p);
    TEST_ASSERT_TRUE(p.contains("[OK]"));
    TEST_ASSERT_EQUAL_STRING("s3cret-dash", web_auth_stub::dashboardPassword());
    TEST_ASSERT_FALSE(p.contains("s3cret-dash"));
}

void test_sc_dashboard_password_none_removes_it() {
    resetAll();
    Print p;
    web_auth::setDashboardPassword("s3cret-dash");
    serial_commands::processLine("set dashboard password", p);
    serial_commands::processLine("none", p);
    TEST_ASSERT_TRUE(p.contains("[OK]"));
    TEST_ASSERT_FALSE(web_auth::hasDashboardPassword());
}

void test_sc_dashboard_password_change_ends_every_login() {
    resetAll();
    Print p;
    serial_commands::processLine("set dashboard password", p);
    serial_commands::processLine("s3cret-dash", p);
    TEST_ASSERT_EQUAL_UINT(1, web_auth_stub::sessionClears());
    serial_commands::processLine("set dashboard password", p);
    serial_commands::processLine("none", p);
    TEST_ASSERT_EQUAL_UINT(2, web_auth_stub::sessionClears());
}

void test_sc_dashboard_logout_ends_every_login() {
    resetAll();
    Print p;
    serial_commands::processLine("clear dashboard logins", p);
    TEST_ASSERT_TRUE(p.contains("[OK]"));
    TEST_ASSERT_EQUAL_UINT(1, web_auth_stub::sessionClears());
}

void test_sc_ota_password_change_keeps_dashboard_logins() {
    resetAll();
    Print p;
    serial_commands::processLine("set ota password", p);
    serial_commands::processLine("firmware-0nly", p);
    TEST_ASSERT_EQUAL_UINT(0, web_auth_stub::sessionClears());
}

void test_sc_ota_password_starts_at_the_default() {
    resetAll();
    TEST_ASSERT_TRUE(web_auth::isOtaPasswordDefault());
    TEST_ASSERT_EQUAL_STRING(OTA_DEFAULT_PASSWORD, web_auth_stub::otaPassword());
    TEST_ASSERT_TRUE(web_auth::isValidPassword(OTA_DEFAULT_PASSWORD));
}

void test_sc_ota_password_is_saved_and_never_printed() {
    resetAll();
    Print p;
    serial_commands::processLine("set ota password", p);
    serial_commands::processLine("firmware-0nly", p);
    TEST_ASSERT_TRUE(p.contains("[OK]"));
    TEST_ASSERT_EQUAL_STRING("firmware-0nly", web_auth_stub::otaPassword());
    TEST_ASSERT_FALSE(p.contains("firmware-0nly"));
    TEST_ASSERT_EQUAL_STRING("", web_auth_stub::dashboardPassword());  // the other one is untouched
}

void test_sc_ota_password_default_restores_it() {
    resetAll();
    Print p;
    web_auth::setOtaPassword("firmware-0nly");
    serial_commands::processLine("set ota password", p);
    serial_commands::processLine("default", p);
    TEST_ASSERT_TRUE(web_auth::isOtaPasswordDefault());
}

void test_sc_web_password_rejects_bad_input() {
    static const char* const badPasswords[] = {
        "short",                                 // under 8
        "has a space in it",                     // spaces
        "123456789012345678901234567890123",     // 33
    };
    for (const char* badPassword : badPasswords) {
        resetAll();
        Print p;
        serial_commands::processLine("set ota password", p);
        serial_commands::processLine(badPassword, p);
        TEST_ASSERT_TRUE_MESSAGE(p.contains("[ERR]"), badPassword);
        TEST_ASSERT_TRUE_MESSAGE(web_auth::isOtaPasswordDefault(), badPassword);

        // The prompt is over: the next line is an ordinary command again.
        p.reset();
        serial_commands::processLine("show status", p);
        TEST_ASSERT_TRUE(p.contains("[OK]"));
    }
}

void test_sc_web_password_reports_flash_failure() {
    resetAll();
    web_auth_stub::setSaveFails(true);
    Print p;
    serial_commands::processLine("set dashboard password", p);
    serial_commands::processLine("s3cret-dash", p);
    TEST_ASSERT_TRUE(p.contains("[ERR]"));
    TEST_ASSERT_FALSE(web_auth::hasDashboardPassword());
}

void test_sc_web_password_prompt_times_out() {
    resetAll();
    Print p;
    serial_commands::processLine("set dashboard password", p);
    stub_setMillis(60000);
    serial_commands::processLine("show status", p);
    TEST_ASSERT_TRUE(p.contains("timed out"));
    TEST_ASSERT_FALSE(web_auth::hasDashboardPassword());
}

void test_sc_password_status_never_prints_a_password() {
    resetAll();
    web_auth::setDashboardPassword("s3cret-dash");
    Print p;
    serial_commands::processLine("show passwords", p);
    TEST_ASSERT_TRUE(p.contains("Dashboard password: set"));
    // the OTA line follows the build switch
    TEST_ASSERT_TRUE(p.contains(OTA_REQUIRE_PASSWORD ? "OTA password: default"
                                                     : "OTA password: NOT REQUIRED"));
    TEST_ASSERT_FALSE(p.contains("s3cret-dash"));
    TEST_ASSERT_FALSE(p.contains(OTA_DEFAULT_PASSWORD));
}

void test_wifi_ssid_length_limits() {
    TEST_ASSERT_FALSE(wifi_credentials::isValidSsid(""));
    TEST_ASSERT_TRUE(wifi_credentials::isValidSsid("a"));
    TEST_ASSERT_TRUE(wifi_credentials::isValidSsid("12345678901234567890123456789012"));    // 32
    TEST_ASSERT_FALSE(wifi_credentials::isValidSsid("123456789012345678901234567890123"));  // 33
}

void test_wifi_passphrase_length_limits() {
    char passphrase[66];
    memset(passphrase, 'x', sizeof(passphrase));

    passphrase[0] = '\0';
    TEST_ASSERT_TRUE(wifi_credentials::isValidPassphrase(passphrase));   // open network
    memset(passphrase, 'x', sizeof(passphrase));
    passphrase[7] = '\0';
    TEST_ASSERT_FALSE(wifi_credentials::isValidPassphrase(passphrase));
    passphrase[7] = 'x';
    passphrase[8] = '\0';
    TEST_ASSERT_TRUE(wifi_credentials::isValidPassphrase(passphrase));
    passphrase[8]  = 'x';
    passphrase[64] = '\0';
    TEST_ASSERT_TRUE(wifi_credentials::isValidPassphrase(passphrase));
    passphrase[64] = 'x';
    passphrase[65] = '\0';
    TEST_ASSERT_FALSE(wifi_credentials::isValidPassphrase(passphrase));
}

// ---------------------------------------------------------------------------
// Line editor (embedded-cli) front end
// ---------------------------------------------------------------------------

/** Type @p text into the console one byte at a time. */
static void typeText(const char* text) {
    for (const char* cursor = text; *cursor != '\0'; ++cursor) {
        serial_commands::consoleInput(*cursor);
    }
}

void test_console_command_runs_on_enter() {
    resetAll();
    Print terminal;
    Print output;
    serial_commands::setConsoleSinks(terminal, output);
    typeText("show status");
    TEST_ASSERT_EQUAL_UINT32(0, output.length());  // nothing until Enter
    typeText("\r\n");
    TEST_ASSERT_TRUE(output.contains("[commands] Received > show status"));
    TEST_ASSERT_TRUE(output.contains("[OK]"));
    TEST_ASSERT_TRUE(terminal.contains("show status"));  // typed characters are echoed
}

void test_console_unknown_command_reports_error() {
    resetAll();
    Print terminal;
    Print output;
    serial_commands::setConsoleSinks(terminal, output);
    typeText("disable telemetry\n");
    TEST_ASSERT_FALSE(telemetry::isEnabled());
    output.reset();
    typeText("frobniculate\n");
    TEST_ASSERT_TRUE(output.contains("[ERR] Unknown command"));
}

void test_console_backspace_edits_the_line() {
    resetAll();
    Print terminal;
    Print output;
    serial_commands::setConsoleSinks(terminal, output);
    typeText("disable telemetrx\by\n");
    TEST_ASSERT_FALSE(telemetry::isEnabled());
}

void test_console_up_arrow_recalls_history() {
    resetAll();
    Print terminal;
    Print output;
    serial_commands::setConsoleSinks(terminal, output);
    typeText("disable telemetry\n");
    telemetry::enable();
    typeText("\x1B[A\n");
    TEST_ASSERT_FALSE(telemetry::isEnabled());
}

void test_console_tab_completes_a_verb() {
    resetAll();
    Print terminal;
    Print output;
    serial_commands::setConsoleSinks(terminal, output);
    typeText("sho\tstatus\n");  // Tab adds the space after the verb
    TEST_ASSERT_TRUE(output.contains("[commands] Received > show status"));
}

void test_console_secret_is_not_echoed_or_recalled() {
    resetAll();
    Print terminal;
    Print output;
    serial_commands::setConsoleSinks(terminal, output);
    typeText("set dashboard password\r\n");
    typeText("s3cret-dash\r\n");
    TEST_ASSERT_EQUAL_STRING("s3cret-dash", web_auth_stub::dashboardPassword());
    TEST_ASSERT_FALSE(terminal.contains("s3cret-dash"));
    TEST_ASSERT_FALSE(output.contains("s3cret-dash"));
    typeText("\x1B[A\x1B[A\x1B[A");  // walk back through history
    TEST_ASSERT_FALSE(terminal.contains("s3cret-dash"));
}

void test_sc_network_name_is_never_echoed() {
    resetAll();
    Print output;
    serial_commands::processLine("set wifi network HomeNet", output);
    serial_commands::processLine("wifi set HomeNet", output);         // old name
    serial_commands::processLine("set wifi netwrk HomeNet", output);  // typo
    TEST_ASSERT_FALSE(output.contains("HomeNet"));
}

// ---------------------------------------------------------------------------
// dashboard console (processWebLine)
// ---------------------------------------------------------------------------

void test_sc_web_line_runs_an_ordinary_command() {
    resetAll();
    Print output;
    serial_commands::processWebLine("  show status", output);
    TEST_ASSERT_TRUE(output.contains("Received > show status"));
    TEST_ASSERT_FALSE(output.contains("[ERR]"));
}

void test_sc_web_line_refuses_secret_commands() {
    resetAll();
    Print output;
    serial_commands::processWebLine("set dashboard password", output);
    serial_commands::processWebLine("set ota password", output);
    serial_commands::processWebLine("set wifi network HomeNet", output);
    TEST_ASSERT_TRUE(output.contains("'set dashboard password' is only available on the USB serial console"));
    TEST_ASSERT_TRUE(output.contains("'set ota password' is only available"));
    TEST_ASSERT_TRUE(output.contains("'set wifi network' is only available"));
    TEST_ASSERT_FALSE(output.contains("HomeNet"));

    // No prompt was opened: the next serial line is a command, not a password.
    Print next;
    serial_commands::processLine("show status", next);
    TEST_ASSERT_TRUE(next.contains("Received > show status"));
    TEST_ASSERT_EQUAL_STRING("", web_auth_stub::dashboardPassword());
}

void test_sc_web_line_never_answers_a_serial_prompt() {
    resetAll();
    Print output;
    serial_commands::processLine("set dashboard password", output);
    serial_commands::processWebLine("web-guess", output);
    TEST_ASSERT_TRUE(output.contains("web command not run"));
    TEST_ASSERT_FALSE(output.contains("web-guess"));
    TEST_ASSERT_EQUAL_STRING("", web_auth_stub::dashboardPassword());

    // The prompt is still the serial console's to answer.
    serial_commands::processLine("s3cret-dash", output);
    TEST_ASSERT_EQUAL_STRING("s3cret-dash", web_auth_stub::dashboardPassword());
}

void test_sc_web_command_list_leaves_out_serial_only_commands() {
    Print output;
    serial_commands::printWebCommandsJson(output);
    TEST_ASSERT_TRUE(output.contains("{\"name\":\"show status\",\"help\":\""));
    TEST_ASSERT_TRUE(output.contains("\"name\":\"clear fault\""));
    TEST_ASSERT_FALSE(output.contains("set dashboard password"));
    TEST_ASSERT_FALSE(output.contains("set ota password"));
    TEST_ASSERT_FALSE(output.contains("set wifi network"));
    TEST_ASSERT_FALSE(output.contains("show wifi networks"));
}

// ---------------------------------------------------------------------------
// Entry point called by the shared test runner in test_state_machine.cpp
// ---------------------------------------------------------------------------

void test_frame_due_every_state_by_default(void) {
    state_machine::State lastSent = state_machine::State::Off;
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::Idle, lastSent, true));
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::Idle, lastSent, true));
}

void test_frame_due_idle_sends_once_when_idle_off(void) {
    state_machine::State lastSent = state_machine::State::Shutdown;
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::Idle, lastSent, false));
    TEST_ASSERT_FALSE(telemetry::frameDue(state_machine::State::Idle, lastSent, false));
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::CoarseCooldown, lastSent, false));
    TEST_ASSERT_TRUE(telemetry::frameDue(state_machine::State::CoarseCooldown, lastSent, false));
}

void run_serial_command_tests() {
    RUN_TEST(test_frame_due_every_state_by_default);
    RUN_TEST(test_frame_due_idle_sends_once_when_idle_off);
    // Dispatch / parsing
    RUN_TEST(test_sc_empty_line_produces_no_output);
    RUN_TEST(test_sc_whitespace_only_produces_no_output);
    RUN_TEST(test_sc_unknown_command_returns_error);
    RUN_TEST(test_sc_command_with_leading_whitespace);
    RUN_TEST(test_sc_command_with_trailing_garbage_still_matches);

    // start
    RUN_TEST(test_sc_start_from_off_succeeds);
    RUN_TEST(test_sc_start_from_idle_succeeds);
    RUN_TEST(test_sc_start_when_already_running_returns_error);

    // stop
    RUN_TEST(test_sc_stop_when_running_succeeds);
    RUN_TEST(test_sc_stop_when_not_running_returns_error);

    // off
    RUN_TEST(test_sc_off_from_running_succeeds);
    RUN_TEST(test_sc_off_from_idle_succeeds);
    RUN_TEST(test_sc_off_when_already_off_returns_error);

    // show status
    RUN_TEST(test_sc_status_returns_ok);
    RUN_TEST(test_sc_status_contains_state_name);
    RUN_TEST(test_sc_status_shows_running_yes_when_running);
    RUN_TEST(test_sc_status_shows_running_no_when_stopped);

    // help
    RUN_TEST(test_sc_help_lists_verbs_and_items);
    RUN_TEST(test_sc_help_entries_start_with_a_verb);
    RUN_TEST(test_sc_help_lines_fit_a_log_line);
    RUN_TEST(test_sc_help_verb_lists_its_commands_in_full);
    RUN_TEST(test_sc_help_unknown_verb_is_an_error);
    RUN_TEST(test_sc_bare_or_unknown_item_prints_verb_usage);

    // show board
    RUN_TEST(test_sc_board_returns_ok);

    // show summary
    RUN_TEST(test_sc_summary_returns_ok);
    RUN_TEST(test_sc_summary_contains_state_name);
    RUN_TEST(test_sc_summary_shows_running_status);

    // enable / disable telemetry
    RUN_TEST(test_sc_telemetry_off_disables);
    RUN_TEST(test_sc_telemetry_on_enables);
    RUN_TEST(test_sc_telemetry_off_idempotent);
    RUN_TEST(test_sc_telemetry_serial_on_enables);
    RUN_TEST(test_sc_telemetry_serial_off_disables);

    // set cooling fan <N>
    RUN_TEST(test_sc_cooling_fan_sets_speed);
    RUN_TEST(test_sc_cooling_fan_zero_turns_off_fan);
    RUN_TEST(test_sc_cooling_fan_100_percent);
    RUN_TEST(test_sc_cooling_fan_no_arg_returns_error);
    RUN_TEST(test_sc_cooling_fan_out_of_range_returns_error);
    RUN_TEST(test_sc_cooling_fan_non_numeric_returns_error);
    RUN_TEST(test_sc_cooling_fan_does_not_match_cooling_on);

    // wifi credentials
    RUN_TEST(test_sc_wifi_set_echo_hides_network_name);
    RUN_TEST(test_sc_wifi_set_saves_and_requests_reconnect);
    RUN_TEST(test_sc_wifi_passphrase_never_printed);
    RUN_TEST(test_sc_wifi_passphrase_is_not_run_as_a_command);
    RUN_TEST(test_sc_wifi_set_open_network);
    RUN_TEST(test_sc_wifi_set_short_passphrase_saves_nothing);
    RUN_TEST(test_sc_wifi_set_rejects_bad_ssid);
    RUN_TEST(test_sc_wifi_set_times_out);
    RUN_TEST(test_sc_wifi_set_reports_flash_failure);
    RUN_TEST(test_sc_wifi_forget_erases_and_reloads);
    RUN_TEST(test_sc_wifi_on_off_do_not_touch_the_boot_setting);
    RUN_TEST(test_sc_wifi_onboot_accepts_each_spelling);
    RUN_TEST(test_sc_wifi_onboot_rejects_other_words);
    RUN_TEST(test_sc_wifi_onboot_without_argument_prints_setting);
    RUN_TEST(test_sc_wifi_scan_refused_while_off);
    RUN_TEST(test_wifi_ssid_length_limits);

    // dashboard / OTA passwords
    RUN_TEST(test_sc_dashboard_password_is_saved_and_never_printed);
    RUN_TEST(test_sc_dashboard_password_none_removes_it);
    RUN_TEST(test_sc_dashboard_password_change_ends_every_login);
    RUN_TEST(test_sc_dashboard_logout_ends_every_login);
    RUN_TEST(test_sc_ota_password_change_keeps_dashboard_logins);
    RUN_TEST(test_sc_ota_password_starts_at_the_default);
    RUN_TEST(test_sc_ota_password_is_saved_and_never_printed);
    RUN_TEST(test_sc_ota_password_default_restores_it);
    RUN_TEST(test_sc_web_password_rejects_bad_input);
    RUN_TEST(test_sc_web_password_reports_flash_failure);
    RUN_TEST(test_sc_web_password_prompt_times_out);
    RUN_TEST(test_sc_password_status_never_prints_a_password);
    RUN_TEST(test_wifi_passphrase_length_limits);
    RUN_TEST(test_sc_network_name_is_never_echoed);
    RUN_TEST(test_sc_web_line_runs_an_ordinary_command);
    RUN_TEST(test_sc_web_line_refuses_secret_commands);
    RUN_TEST(test_sc_web_line_never_answers_a_serial_prompt);
    RUN_TEST(test_sc_web_command_list_leaves_out_serial_only_commands);

    // line editor front end
    RUN_TEST(test_console_command_runs_on_enter);
    RUN_TEST(test_console_unknown_command_reports_error);
    RUN_TEST(test_console_backspace_edits_the_line);
    RUN_TEST(test_console_up_arrow_recalls_history);
    RUN_TEST(test_console_tab_completes_a_verb);
    RUN_TEST(test_console_secret_is_not_echoed_or_recalled);
}
