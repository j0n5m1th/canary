#include "lv_radial_gauge_format.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_clamp_within_range(void) {
  TEST_ASSERT_EQUAL_DOUBLE(5.0, lv_radial_gauge::clamp(5.0, 0.0, 10.0));
}

static void test_clamp_below_range(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, lv_radial_gauge::clamp(-5.0, 0.0, 10.0));
}

static void test_clamp_above_range(void) {
  TEST_ASSERT_EQUAL_DOUBLE(10.0, lv_radial_gauge::clamp(15.0, 0.0, 10.0));
}

static void test_clamp_degenerate_range_returns_min(void) {
  TEST_ASSERT_EQUAL_DOUBLE(5.0, lv_radial_gauge::clamp(100.0, 5.0, 1.0));
}

static void test_to_arc_value_endpoints(void) {
  TEST_ASSERT_EQUAL_INT32(0, lv_radial_gauge::to_arc_value(0.0, 0.0, 360.0));
  TEST_ASSERT_EQUAL_INT32(lv_radial_gauge::kArcResolution,
                          lv_radial_gauge::to_arc_value(360.0, 0.0, 360.0));
}

static void test_to_arc_value_midpoint(void) {
  TEST_ASSERT_EQUAL_INT32(lv_radial_gauge::kArcResolution / 2,
                          lv_radial_gauge::to_arc_value(180.0, 0.0, 360.0));
}

static void test_to_arc_value_clamps_out_of_range(void) {
  TEST_ASSERT_EQUAL_INT32(0, lv_radial_gauge::to_arc_value(-10.0, 0.0, 360.0));
  TEST_ASSERT_EQUAL_INT32(lv_radial_gauge::kArcResolution,
                          lv_radial_gauge::to_arc_value(9000.0, 0.0, 360.0));
}

static void test_to_arc_value_degenerate_range_is_zero(void) {
  TEST_ASSERT_EQUAL_INT32(0, lv_radial_gauge::to_arc_value(5.0, 5.0, 5.0));
}

static void test_arc_diameter_for_span(void) {
  TEST_ASSERT_EQUAL_INT32(56, lv_radial_gauge::arc_diameter_for_span(2));
  TEST_ASSERT_EQUAL_INT32(92, lv_radial_gauge::arc_diameter_for_span(3));
  TEST_ASSERT_EQUAL_INT32(128, lv_radial_gauge::arc_diameter_for_span(4));
}

static void test_arc_diameter_for_span_falls_back_to_smallest(void) {
  TEST_ASSERT_EQUAL_INT32(56, lv_radial_gauge::arc_diameter_for_span(0));
  TEST_ASSERT_EQUAL_INT32(56, lv_radial_gauge::arc_diameter_for_span(5));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_clamp_within_range);
  RUN_TEST(test_clamp_below_range);
  RUN_TEST(test_clamp_above_range);
  RUN_TEST(test_clamp_degenerate_range_returns_min);
  RUN_TEST(test_to_arc_value_endpoints);
  RUN_TEST(test_to_arc_value_midpoint);
  RUN_TEST(test_to_arc_value_clamps_out_of_range);
  RUN_TEST(test_to_arc_value_degenerate_range_is_zero);
  RUN_TEST(test_arc_diameter_for_span);
  RUN_TEST(test_arc_diameter_for_span_falls_back_to_smallest);
  return UNITY_END();
}
