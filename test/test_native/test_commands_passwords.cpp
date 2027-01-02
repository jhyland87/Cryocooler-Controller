/**
 * @file test_commands_passwords.cpp
 * @brief Native unit tests for the dashboard and OTA password commands.
 *
 * This file has no main().  It exposes run_commands_passwords_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "Print.h"
#include "serial_commands.h"
#include "web_auth.h"
#include "web_auth_stub.h"
#include "config.h"
#include "commands_test_helpers.h"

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

void run_commands_passwords_tests() {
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
}
