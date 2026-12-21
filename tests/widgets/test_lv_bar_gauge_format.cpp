#include "lv_bar_gauge_format.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_clamp_within_range(void) {
  TEST_ASSERT_EQUAL_DOUBLE(5.0, lv_bar_gauge::clamp(5.0, 0.0, 10.0));
}

static void test_clamp_below_range(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, lv_bar_gauge::clamp(-5.0, 0.0, 10.0));
}

static void test_clamp_above_range(void) {
  TEST_ASSERT_EQUAL_DOUBLE(10.0, lv_bar_gauge::clamp(15.0, 0.0, 10.0));
}

static void test_clamp_degenerate_range_returns_min(void) {
  TEST_ASSERT_EQUAL_DOUBLE(5.0, lv_bar_gauge::clamp(100.0, 5.0, 5.0));
  TEST_ASSERT_EQUAL_DOUBLE(5.0, lv_bar_gauge::clamp(100.0, 5.0, 1.0));
}

static void test_to_bar_value_endpoints(void) {
  TEST_ASSERT_EQUAL_INT32(0, lv_bar_gauge::to_bar_value(0.0, 0.0, 10.0));
  TEST_ASSERT_EQUAL_INT32(lv_bar_gauge::kBarResolution,
                          lv_bar_gauge::to_bar_value(10.0, 0.0, 10.0));
}

static void test_to_bar_value_midpoint(void) {
  TEST_ASSERT_EQUAL_INT32(lv_bar_gauge::kBarResolution / 2,
                          lv_bar_gauge::to_bar_value(5.0, 0.0, 10.0));
}

static void test_to_bar_value_clamps_out_of_range(void) {
  TEST_ASSERT_EQUAL_INT32(0, lv_bar_gauge::to_bar_value(-100.0, 0.0, 10.0));
  TEST_ASSERT_EQUAL_INT32(lv_bar_gauge::kBarResolution,
                          lv_bar_gauge::to_bar_value(100.0, 0.0, 10.0));
}

static void test_to_bar_value_degenerate_range_is_zero(void) {
  TEST_ASSERT_EQUAL_INT32(0, lv_bar_gauge::to_bar_value(5.0, 5.0, 5.0));
}

static void test_band_for_value_good(void) {
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value(12.0, 11.5, 10.0) ==
                   lv_bar_gauge::ThresholdBand::kGood);
}

static void test_band_for_value_warning(void) {
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value(11.0, 11.5, 10.0) ==
                   lv_bar_gauge::ThresholdBand::kWarning);
}

static void test_band_for_value_danger(void) {
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value(9.0, 11.5, 10.0) ==
                   lv_bar_gauge::ThresholdBand::kDanger);
}

static void test_band_for_value_boundaries_are_inclusive_on_the_good_side(void) {
  // A value exactly at a threshold belongs to the band above it, not below.
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value(11.5, 11.5, 10.0) ==
                   lv_bar_gauge::ThresholdBand::kGood);
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value(10.0, 11.5, 10.0) ==
                   lv_bar_gauge::ThresholdBand::kWarning);
}

// --- high-is-bad banding (NT4BandwidthView's direction) ---------------------

static void test_band_high_is_bad_good(void) {
  // Well under the 4.0 Mbps warning point of a 5 Mbps budget.
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value_high_is_bad(1.0, 4.0, 4.75) ==
                   lv_bar_gauge::ThresholdBand::kGood);
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value_high_is_bad(0.0, 4.0, 4.75) ==
                   lv_bar_gauge::ThresholdBand::kGood);
}

static void test_band_high_is_bad_warning(void) {
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value_high_is_bad(4.5, 4.0, 4.75) ==
                   lv_bar_gauge::ThresholdBand::kWarning);
}

static void test_band_high_is_bad_danger(void) {
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value_high_is_bad(4.9, 4.0, 4.75) ==
                   lv_bar_gauge::ThresholdBand::kDanger);
  // Past the bar's own ceiling is still danger (banding uses the raw value).
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value_high_is_bad(9.0, 4.0, 4.75) ==
                   lv_bar_gauge::ThresholdBand::kDanger);
}

static void test_band_high_is_bad_boundaries_are_inclusive_on_the_good_side(void) {
  // Mirror image of band_for_value's convention: a value exactly at a
  // threshold belongs to the band on the GOOD (low) side of it.
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value_high_is_bad(4.0, 4.0, 4.75) ==
                   lv_bar_gauge::ThresholdBand::kGood);
  TEST_ASSERT_TRUE(lv_bar_gauge::band_for_value_high_is_bad(4.75, 4.0, 4.75) ==
                   lv_bar_gauge::ThresholdBand::kWarning);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_clamp_within_range);
  RUN_TEST(test_clamp_below_range);
  RUN_TEST(test_clamp_above_range);
  RUN_TEST(test_clamp_degenerate_range_returns_min);
  RUN_TEST(test_to_bar_value_endpoints);
  RUN_TEST(test_to_bar_value_midpoint);
  RUN_TEST(test_to_bar_value_clamps_out_of_range);
  RUN_TEST(test_to_bar_value_degenerate_range_is_zero);
  RUN_TEST(test_band_for_value_good);
  RUN_TEST(test_band_for_value_warning);
  RUN_TEST(test_band_for_value_danger);
  RUN_TEST(test_band_for_value_boundaries_are_inclusive_on_the_good_side);
  RUN_TEST(test_band_high_is_bad_good);
  RUN_TEST(test_band_high_is_bad_warning);
  RUN_TEST(test_band_high_is_bad_danger);
  RUN_TEST(test_band_high_is_bad_boundaries_are_inclusive_on_the_good_side);
  return UNITY_END();
}
