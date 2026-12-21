// BEHAVIOR: SYSDIAG-003 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "lv_can_status_format.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

using namespace lv_can_status;

void setUp() {}
void tearDown() {}

static const char *fmt(unsigned hundredths) {
  static char buffer[kUtilizationTextMax];
  format_utilization(hundredths, buffer, sizeof(buffer));
  return buffer;
}

static void test_one_decimal_truncated_for_normal_readings(void) {
  TEST_ASSERT_EQUAL_STRING("0.0%", fmt(0));
  TEST_ASSERT_EQUAL_STRING("0.0%", fmt(5));
  TEST_ASSERT_EQUAL_STRING("3.1%", fmt(314));
  TEST_ASSERT_EQUAL_STRING("3.1%", fmt(319));  // truncated, not rounded to 3.2
  TEST_ASSERT_EQUAL_STRING("9.9%", fmt(999));
  TEST_ASSERT_EQUAL_STRING("12.3%", fmt(1234));
  TEST_ASSERT_EQUAL_STRING("99.9%", fmt(9999));  // never reads 100% until saturated
}

static void test_a_valid_zero_is_shown_not_hidden(void) {
  TEST_ASSERT_EQUAL_STRING("0.0%", fmt(0));
}

static void test_a_saturated_bus_reads_100_without_decimals(void) {
  TEST_ASSERT_EQUAL_STRING("100%", fmt(10000));
}

static void test_out_of_range_readings_clamp_to_100(void) {
  TEST_ASSERT_EQUAL_STRING("100%", fmt(10001));
  TEST_ASSERT_EQUAL_STRING("100%", fmt(65535));
}

static void test_every_possible_reading_fits_the_buffer(void) {
  char buffer[kUtilizationTextMax];
  for (unsigned v = 0; v <= 10100; ++v) {
    format_utilization(v, buffer, sizeof(buffer));
    TEST_ASSERT_TRUE(std::strlen(buffer) < sizeof(buffer));
    TEST_ASSERT_TRUE(std::strlen(buffer) <= 5);  // "99.9%" is the longest
  }
}

static void test_a_tiny_or_missing_buffer_is_safe(void) {
  char tiny[3] = {'x', 'x', 'x'};
  format_utilization(314, tiny, sizeof(tiny));
  TEST_ASSERT_EQUAL_CHAR('\0', tiny[2]);  // truncated but terminated
  format_utilization(314, nullptr, 8);
  format_utilization(314, tiny, 0);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_one_decimal_truncated_for_normal_readings);
  RUN_TEST(test_a_valid_zero_is_shown_not_hidden);
  RUN_TEST(test_a_saturated_bus_reads_100_without_decimals);
  RUN_TEST(test_out_of_range_readings_clamp_to_100);
  RUN_TEST(test_every_possible_reading_fits_the_buffer);
  RUN_TEST(test_a_tiny_or_missing_buffer_is_safe);
  return UNITY_END();
}
