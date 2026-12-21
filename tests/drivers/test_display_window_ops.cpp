// BEHAVIOR: DISP-007, DISP-008 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "drivers/amoled164/co5300_pixel_ops.h"
#include "drivers/lcd147/st7789_pixel_ops.h"

extern "C" {
#include "unity.h"
}

void setUp(void) {}
void tearDown(void) {}

static void test_amoled_rounding_preserves_even_areas(void) {
  co5300::InclusiveArea area{2, 4, 7, 9};
  co5300::round_area_even(area);
  TEST_ASSERT_EQUAL_INT32(2, area.x1);
  TEST_ASSERT_EQUAL_INT32(4, area.y1);
  TEST_ASSERT_EQUAL_INT32(7, area.x2);
  TEST_ASSERT_EQUAL_INT32(9, area.y2);
}

static void test_amoled_rounding_expands_odd_starts_and_spans(void) {
  co5300::InclusiveArea area{1, 3, 4, 6};
  co5300::round_area_even(area);
  TEST_ASSERT_EQUAL_INT32(0, area.x1);
  TEST_ASSERT_EQUAL_INT32(2, area.y1);
  TEST_ASSERT_EQUAL_INT32(5, area.x2);
  TEST_ASSERT_EQUAL_INT32(7, area.y2);
}

static void test_amoled_rounding_handles_single_pixel_and_panel_edges(void) {
  co5300::InclusiveArea origin{0, 0, 0, 0};
  co5300::round_area_even(origin);
  TEST_ASSERT_EQUAL_INT32(0, origin.x1);
  TEST_ASSERT_EQUAL_INT32(0, origin.y1);
  TEST_ASSERT_EQUAL_INT32(1, origin.x2);
  TEST_ASSERT_EQUAL_INT32(1, origin.y2);

  co5300::InclusiveArea far_edge{278, 454, 279, 455};
  co5300::round_area_even(far_edge);
  TEST_ASSERT_EQUAL_INT32(278, far_edge.x1);
  TEST_ASSERT_EQUAL_INT32(454, far_edge.y1);
  TEST_ASSERT_EQUAL_INT32(279, far_edge.x2);
  TEST_ASSERT_EQUAL_INT32(455, far_edge.y2);
}

static void assert_lcd_window(st7789::Rotation rotation, uint16_t expected_caset_start,
                              uint16_t expected_caset_end, uint16_t expected_raset_start,
                              uint16_t expected_raset_end) {
  const st7789::AddressWindow window =
      st7789::logical_to_address_window(2, 17, 4, 27, rotation, 34);
  TEST_ASSERT_EQUAL_UINT16(expected_caset_start, window.caset_start);
  TEST_ASSERT_EQUAL_UINT16(expected_caset_end, window.caset_end);
  TEST_ASSERT_EQUAL_UINT16(expected_raset_start, window.raset_start);
  TEST_ASSERT_EQUAL_UINT16(expected_raset_end, window.raset_end);
}

static void test_lcd_axis_offset_for_each_rotation(void) {
  assert_lcd_window(st7789::Rotation::Portrait, 36, 51, 4, 27);
  assert_lcd_window(st7789::Rotation::PortraitFlipped, 36, 51, 4, 27);
  assert_lcd_window(st7789::Rotation::Landscape, 2, 17, 38, 61);
  assert_lcd_window(st7789::Rotation::LandscapeFlipped, 2, 17, 38, 61);
}

static void test_lcd_window_boundaries_and_zero_offset(void) {
  const st7789::AddressWindow portrait =
      st7789::logical_to_address_window(0, 171, 0, 319, st7789::Rotation::Portrait, 34);
  TEST_ASSERT_EQUAL_UINT16(34, portrait.caset_start);
  TEST_ASSERT_EQUAL_UINT16(205, portrait.caset_end);
  TEST_ASSERT_EQUAL_UINT16(0, portrait.raset_start);
  TEST_ASSERT_EQUAL_UINT16(319, portrait.raset_end);

  const st7789::AddressWindow landscape =
      st7789::logical_to_address_window(0, 319, 0, 171, st7789::Rotation::Landscape, 0);
  TEST_ASSERT_EQUAL_UINT16(0, landscape.caset_start);
  TEST_ASSERT_EQUAL_UINT16(319, landscape.caset_end);
  TEST_ASSERT_EQUAL_UINT16(0, landscape.raset_start);
  TEST_ASSERT_EQUAL_UINT16(171, landscape.raset_end);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_amoled_rounding_preserves_even_areas);
  RUN_TEST(test_amoled_rounding_expands_odd_starts_and_spans);
  RUN_TEST(test_amoled_rounding_handles_single_pixel_and_panel_edges);
  RUN_TEST(test_lcd_axis_offset_for_each_rotation);
  RUN_TEST(test_lcd_window_boundaries_and_zero_offset);
  return UNITY_END();
}
