// The diagnostics page's "Uptime" row text: time since power-up in its two most significant
// units, always short enough for the row.
//
// BEHAVIOR: DEVST-002 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "diagnostics/diagnostics_uptime.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

void setUp(void) {}
void tearDown(void) {}

static const char *format(uint64_t seconds) {
  static char text[32];
  diagnostics_format_uptime(seconds, text, sizeof(text));
  return text;
}

static void test_seconds_then_minutes_then_hours_then_days(void) {
  TEST_ASSERT_EQUAL_STRING("0s", format(0));
  TEST_ASSERT_EQUAL_STRING("41s", format(41));
  TEST_ASSERT_EQUAL_STRING("59s", format(59));
  TEST_ASSERT_EQUAL_STRING("1m 00s", format(60));
  TEST_ASSERT_EQUAL_STRING("7m 12s", format(7 * 60 + 12));
  TEST_ASSERT_EQUAL_STRING("59m 59s", format(3599));
  TEST_ASSERT_EQUAL_STRING("1h 00m", format(3600));
  TEST_ASSERT_EQUAL_STRING("2h 05m", format(2 * 3600 + 5 * 60 + 33));
  TEST_ASSERT_EQUAL_STRING("23h 59m", format(86399));
  TEST_ASSERT_EQUAL_STRING("1d 0h", format(86400));
  TEST_ASSERT_EQUAL_STRING("3d 4h", format(3 * 86400 + 4 * 3600 + 59 * 60));
}

static void test_a_very_long_uptime_stays_short(void) {
  // 136 years of seconds: the text is still two small fields.
  TEST_ASSERT_TRUE(std::strlen(format(4294967295ull)) <= 12);
  TEST_ASSERT_TRUE(std::strlen(format(1ull << 40)) <= 16);
}

static void test_a_small_or_missing_buffer_is_handled(void) {
  char tiny[4];
  diagnostics_format_uptime(7 * 60 + 12, tiny, sizeof(tiny));
  TEST_ASSERT_EQUAL_STRING("7m ", tiny);     // truncated, still terminated
  diagnostics_format_uptime(5, nullptr, 0);  // must not crash
  char one[1] = {'X'};
  diagnostics_format_uptime(5, one, 1);
  TEST_ASSERT_EQUAL_CHAR('\0', one[0]);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_seconds_then_minutes_then_hours_then_days);
  RUN_TEST(test_a_very_long_uptime_stays_short);
  RUN_TEST(test_a_small_or_missing_buffer_is_handled);
  return UNITY_END();
}
