/**
 * @file test_commands_dispatch.cpp
 * @brief Native unit tests for command dispatch, parsing and `help`.
 *
 * This file has no main().  It exposes run_commands_dispatch_tests(), which is called
 * from test_state_machine.cpp::main() so all native tests share one binary.
 *
 * Run with:  pio test -e native
 */

#include <unity.h>
#include <cstring>
#include "Print.h"
#include "serial_commands.h"
#include "commands_test_helpers.h"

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

void run_commands_dispatch_tests() {
    // Dispatch / parsing
    RUN_TEST(test_sc_empty_line_produces_no_output);
    RUN_TEST(test_sc_whitespace_only_produces_no_output);
    RUN_TEST(test_sc_unknown_command_returns_error);
    RUN_TEST(test_sc_command_with_leading_whitespace);
    RUN_TEST(test_sc_command_with_trailing_garbage_still_matches);

    // help
    RUN_TEST(test_sc_help_lists_verbs_and_items);
    RUN_TEST(test_sc_help_entries_start_with_a_verb);
    RUN_TEST(test_sc_help_lines_fit_a_log_line);
    RUN_TEST(test_sc_help_verb_lists_its_commands_in_full);
    RUN_TEST(test_sc_help_unknown_verb_is_an_error);
    RUN_TEST(test_sc_bare_or_unknown_item_prints_verb_usage);
}
