// How LVChannelStatus sizes its squares and header for the footprint a page gives it.

#include "lv_channel_status_layout.h"

extern "C" {
#include "unity.h"
}

using namespace lv_channel_status;

void setUp() {}
void tearDown() {}

static void test_a_one_row_landscape_card_keeps_the_large_header_over_six_squares(void) {
  const Plan plan = plan_layout(228, 56, 6);  // a 4x1 cell of the Factory page
  TEST_ASSERT_TRUE(plan.header);
  TEST_ASSERT_FALSE(plan.header_small);
  TEST_ASSERT_TRUE(plan.led_px >= 20);
  // Six squares and their gaps fit the card's width.
  TEST_ASSERT_TRUE(6 * plan.led_px + 5 * kLedGapPx <= 228 - 2 * kCardPadPx);
}

static void test_a_short_card_steps_down_to_the_small_header_then_drops_it(void) {
  const Plan small = plan_layout(228, 44, 6);
  TEST_ASSERT_TRUE(small.header);
  TEST_ASSERT_TRUE(small.header_small);
  const Plan none = plan_layout(228, 32, 6);
  TEST_ASSERT_FALSE(none.header);
  TEST_ASSERT_TRUE(none.led_px >= kLedMinPx);
}

static void test_the_square_never_exceeds_its_maximum_or_goes_below_its_minimum(void) {
  TEST_ASSERT_EQUAL_INT(kLedMaxPx, plan_layout(456, 280, 2).led_px);
  TEST_ASSERT_EQUAL_INT(kLedMinPx, plan_layout(40, 30, 8).led_px);
}

static void test_more_channels_mean_smaller_squares_in_the_same_card(void) {
  TEST_ASSERT_TRUE(plan_layout(228, 56, 2).led_px >= plan_layout(228, 56, 6).led_px);
  TEST_ASSERT_TRUE(plan_layout(120, 56, 6).led_px < plan_layout(228, 56, 6).led_px);
}

static void test_zero_channels_does_not_divide_by_zero(void) {
  TEST_ASSERT_TRUE(plan_layout(228, 56, 0).led_px >= kLedMinPx);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_one_row_landscape_card_keeps_the_large_header_over_six_squares);
  RUN_TEST(test_a_short_card_steps_down_to_the_small_header_then_drops_it);
  RUN_TEST(test_the_square_never_exceeds_its_maximum_or_goes_below_its_minimum);
  RUN_TEST(test_more_channels_mean_smaller_squares_in_the_same_card);
  RUN_TEST(test_zero_channels_does_not_divide_by_zero);
  return UNITY_END();
}
