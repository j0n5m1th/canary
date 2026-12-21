// BEHAVIOR: LOG-001, LOG-002 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "debug_log.h"

#include <stdbool.h>
#include <string.h>

#include "unity.h"

static char s_captured[256];
static bool s_captured_present;

static void capture_transport(const char *line, size_t len) {
  (void)len;
  strncpy(s_captured, line, sizeof(s_captured) - 1);
  s_captured[sizeof(s_captured) - 1] = '\0';
  s_captured_present = true;
}

static uint32_t fake_clock(void) {
  return 42;
}

void setUp(void) {
  s_captured[0] = '\0';
  s_captured_present = false;
  debug_log_set_transport(capture_transport);
  debug_log_set_sink(NULL);
  debug_log_set_clock(NULL);
}

void tearDown(void) {
  debug_log_set_transport(NULL);
  debug_log_set_clock(NULL);
}

// s_seq isn't resettable between tests (no reset function exists, and
// adding one just for tests isn't worth it), so these assertions check
// for the expected "[timestamp] message" suffix rather than an exact
// "#0000000042 " sequence prefix.
static void test_line_carries_registered_clock_timestamp(void) {
  debug_log_set_clock(fake_clock);
  debug_log_linef("hello %d", 1);
  TEST_ASSERT_TRUE(s_captured_present);
  TEST_ASSERT_NOT_NULL(strstr(s_captured, "[0000000042] hello 1"));
}

static void test_line_stamps_dashes_when_clock_unset(void) {
  debug_log_linef("hi");
  TEST_ASSERT_TRUE(s_captured_present);
  // Not [0000000000]: a line logged before the clock was installed must be
  // distinguishable from one logged at real uptime 0.
  TEST_ASSERT_NOT_NULL(strstr(s_captured, "[----------] hi"));
}

static void test_trace_channel_also_carries_timestamp(void) {
  debug_log_set_clock(fake_clock);
  debug_log_trace_linef("trace %d", 3);
  TEST_ASSERT_TRUE(s_captured_present);
  TEST_ASSERT_NOT_NULL(strstr(s_captured, "[0000000042] trace 3"));
}

static void test_sequence_number_prefix_still_present(void) {
  debug_log_linef("seq check");
  TEST_ASSERT_TRUE(s_captured_present);
  TEST_ASSERT_EQUAL_CHAR('#', s_captured[0]);
  TEST_ASSERT_NOT_NULL(strchr(s_captured, '['));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_line_carries_registered_clock_timestamp);
  RUN_TEST(test_line_stamps_dashes_when_clock_unset);
  RUN_TEST(test_trace_channel_also_carries_timestamp);
  RUN_TEST(test_sequence_number_prefix_still_present);
  return UNITY_END();
}
