#include "lv_match_time_format.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_format_seconds_basic(void) {
  char buffer[16];
  lv_match_time::format_seconds(95.0, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("1:35", buffer);
}

static void test_format_seconds_under_a_minute_has_no_leading_minute_digit_dropped(void) {
  char buffer[16];
  lv_match_time::format_seconds(9.0, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("0:09", buffer);
}

static void test_format_seconds_rounds_to_nearest_second(void) {
  char buffer[16];
  lv_match_time::format_seconds(59.6, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("1:00", buffer);
}

static void test_format_seconds_zero(void) {
  char buffer[16];
  lv_match_time::format_seconds(0.0, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("0:00", buffer);
}

static void test_format_seconds_negative_is_no_match_clock(void) {
  char buffer[16];
  lv_match_time::format_seconds(-1.0, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("--:--", buffer);
}

static void test_format_seconds_buffer_too_small_fails(void) {
  char buffer[4];  // "1:35" + NUL needs 5 bytes
  TEST_ASSERT_EQUAL_size_t(0, lv_match_time::format_seconds(95.0, buffer, sizeof(buffer)));
}

static void test_band_normal_at_or_above_30(void) {
  TEST_ASSERT_TRUE(lv_match_time::band_for_seconds(30.0) == lv_match_time::ThresholdBand::kNormal);
  TEST_ASSERT_TRUE(lv_match_time::band_for_seconds(120.0) == lv_match_time::ThresholdBand::kNormal);
}

static void test_band_warning_between_15_and_30(void) {
  TEST_ASSERT_TRUE(lv_match_time::band_for_seconds(29.9) == lv_match_time::ThresholdBand::kWarning);
  TEST_ASSERT_TRUE(lv_match_time::band_for_seconds(15.0) == lv_match_time::ThresholdBand::kWarning);
}

static void test_band_critical_under_15(void) {
  TEST_ASSERT_TRUE(lv_match_time::band_for_seconds(14.9) ==
                   lv_match_time::ThresholdBand::kCritical);
  TEST_ASSERT_TRUE(lv_match_time::band_for_seconds(0.0) == lv_match_time::ThresholdBand::kCritical);
}

static void test_band_negative_is_normal_not_critical(void) {
  // No match clock running is a neutral state, not "time's nearly up".
  TEST_ASSERT_TRUE(lv_match_time::band_for_seconds(-1.0) == lv_match_time::ThresholdBand::kNormal);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_format_seconds_basic);
  RUN_TEST(test_format_seconds_under_a_minute_has_no_leading_minute_digit_dropped);
  RUN_TEST(test_format_seconds_rounds_to_nearest_second);
  RUN_TEST(test_format_seconds_zero);
  RUN_TEST(test_format_seconds_negative_is_no_match_clock);
  RUN_TEST(test_format_seconds_buffer_too_small_fails);
  RUN_TEST(test_band_normal_at_or_above_30);
  RUN_TEST(test_band_warning_between_15_and_30);
  RUN_TEST(test_band_critical_under_15);
  RUN_TEST(test_band_negative_is_normal_not_critical);
  return UNITY_END();
}
