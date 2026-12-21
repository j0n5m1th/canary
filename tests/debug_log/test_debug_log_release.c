// BEHAVIOR: REL-001, REL-004 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)
//
// What a release build (CANARY_RELEASE=1, scripts/build.py --release) does to the log
// calls. This target is compiled with CANARY_RELEASE=1 and linked WITHOUT debug_log.c
// or any other source: if a log call still referenced a log function (or any symbol at
// all), the link would fail, which is the strongest proof that no call -- and so no format
// string -- survives into a release image.

#include "debug_log.h"

// This file's number in a release image's boot-trace codes (src/boot_trace.h).
#define BOOT_TRACE_FILE_ID 7
#include "boot_trace.h"

#include <stdbool.h>

#include "unity.h"

static int s_evaluations;

// What boot_trace_mark() records in a release build: only a code, via this function (the real
// one is in boot_trace.c, which this target does not link).
static uint32_t s_last_code;
static int s_code_count;
void boot_trace_mark_code(uint32_t code) {
  s_last_code = code;
  ++s_code_count;
}

// External linkage: in a release build the log macros never evaluate their arguments, so Clang
// would call a static helper unneeded.
int counted(void) {
  return ++s_evaluations;
}

void setUp(void) {
  s_evaluations = 0;
}

void tearDown(void) {}

static void test_the_log_calls_evaluate_nothing(void) {
  debug_log_linef("value %d", counted());
  debug_log_trace_linef("value %d and %s", counted(), "text");
  debug_log_line("a literal line");
  debug_log_uart_printf("[Tag] value %d\n", counted());
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_evaluations,
                                "a release build must not evaluate log arguments");
}

static void test_the_log_calls_are_single_statements(void) {
  // They sit in unbraced if/else bodies in the sources.
  if (s_evaluations == 0)
    debug_log_linef("taken %d", 1);
  else
    debug_log_linef("not taken %d", 2);
  for (int i = 0; i < 3; ++i)
    debug_log_trace_linef("%d", i);
  TEST_ASSERT_EQUAL_INT(0, s_evaluations);
}

static void test_a_variable_used_only_by_a_log_call_counts_as_used(void) {
  // Must not warn "unused variable" in a release build (the firmware builds with no warnings).
  const int only_logged = 7;
  debug_log_linef("only %d", only_logged);
  TEST_PASS();
}

static void test_a_boot_trace_mark_records_its_file_and_line_and_no_label(void) {
  s_code_count = 0;
  boot_trace_mark("amoled: co5300 0xC4");  // <- the line the decoder must report
  const uint32_t line = (uint32_t)__LINE__ - 1;
  TEST_ASSERT_EQUAL_INT(1, s_code_count);
  TEST_ASSERT_EQUAL_UINT32((7u << 16) | line, s_last_code);
}

static void test_a_boot_trace_label_is_not_evaluated(void) {
  boot_trace_mark(counted() ? "never" : "evaluated");
  TEST_ASSERT_EQUAL_INT(0, s_evaluations);
}

static void test_marks_on_different_lines_have_different_codes(void) {
  boot_trace_mark("a");
  const uint32_t first = s_last_code;
  boot_trace_mark("b");
  TEST_ASSERT_NOT_EQUAL_UINT32(first, s_last_code);
}

static void test_the_release_flag_is_visible_to_code_that_builds_log_lines(void) {
  // Code that formats a log line before handing it to the log starts with
  // `if (CANARY_RELEASE) return;` (release_build.h), so this must be a constant 1 here.
  TEST_ASSERT_EQUAL_INT(1, CANARY_RELEASE);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_log_calls_evaluate_nothing);
  RUN_TEST(test_the_log_calls_are_single_statements);
  RUN_TEST(test_a_variable_used_only_by_a_log_call_counts_as_used);
  RUN_TEST(test_a_boot_trace_mark_records_its_file_and_line_and_no_label);
  RUN_TEST(test_a_boot_trace_label_is_not_evaluated);
  RUN_TEST(test_marks_on_different_lines_have_different_codes);
  RUN_TEST(test_the_release_flag_is_visible_to_code_that_builds_log_lines);
  return UNITY_END();
}
