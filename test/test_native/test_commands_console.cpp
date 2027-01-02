/**
 * @file test_commands_console.cpp
 * @brief Native unit tests for the line editor front end and the dashboard console.
 *
 * This file has no main().  It exposes run_commands_console_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include "Print.h"
#include "serial_commands.h"
#include "telemetry.h"
#include "web_auth_stub.h"
#include "commands_test_helpers.h"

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

void run_commands_console_tests() {
    // dashboard console (processWebLine)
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
