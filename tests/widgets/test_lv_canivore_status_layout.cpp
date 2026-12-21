// The sizing decisions behind the CANivore card: what it draws at each footprint a page can give it.
//
// BEHAVIOR: SYSDIAG-010 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "lv_canivore_status_layout.h"

extern "C" {
#include "unity.h"
}

using namespace lv_canivore;

void setUp(void) {}
void tearDown(void) {}

static void test_a_wide_card_shows_title_reading_and_frame_rate_in_the_large_font(void) {
  const Plan plan = plan_layout(150, 100);
  TEST_ASSERT_EQUAL(Form::kText, plan.form);
  TEST_ASSERT_FALSE(plan.compact);
  TEST_ASSERT_TRUE(plan.title);
  TEST_ASSERT_TRUE(plan.status);
}

static void test_a_short_card_drops_the_frame_rate_before_the_title(void) {
  // Room for the title and the reading (23 + 2 + 28 = 53 px) but not the frame rate under them.
  const Plan plan = plan_layout(150, 53 + 2 * kCardPadPx);
  TEST_ASSERT_EQUAL(Form::kText, plan.form);
  TEST_ASSERT_FALSE(plan.compact);
  TEST_ASSERT_TRUE(plan.title);
  TEST_ASSERT_FALSE(plan.status);
}

static void test_a_card_one_reading_tall_shows_only_the_reading(void) {
  const Plan plan = plan_layout(100, 28 + 2 * kCardPadPx);
  TEST_ASSERT_EQUAL(Form::kText, plan.form);
  TEST_ASSERT_FALSE(plan.compact);
  TEST_ASSERT_FALSE(plan.title);
  TEST_ASSERT_FALSE(plan.status);
}

static void test_a_narrow_card_uses_the_compact_font_before_giving_up_on_text(void) {
  const Plan plan = plan_layout(60, 40);  // 54 px wide inside: no room for "99.9%" at 24 px
  TEST_ASSERT_EQUAL(Form::kText, plan.form);
  TEST_ASSERT_TRUE(plan.compact);
}

static void test_a_card_too_small_for_text_shows_one_led(void) {
  const Plan plan = plan_layout(26, 26);
  TEST_ASSERT_EQUAL(Form::kLed, plan.form);
  TEST_ASSERT_FALSE(plan.title);
  TEST_ASSERT_FALSE(plan.status);
  TEST_ASSERT_EQUAL_INT32(26 - 2 * kCardPadPx, plan.led_px);
}

static void test_the_led_is_clamped_to_its_size_limits(void) {
  TEST_ASSERT_EQUAL_INT32(kLedMinPx, plan_layout(10, 10).led_px);
  // 44 px is the cap; only a card too narrow for text can still be taller than that.
  const Plan tall = plan_layout(30, 200);
  TEST_ASSERT_EQUAL(Form::kLed, tall.form);
  TEST_ASSERT_EQUAL_INT32(30 - 2 * kCardPadPx, tall.led_px);
  TEST_ASSERT_TRUE(tall.led_px <= kLedMaxPx);
}

static void test_the_plan_only_depends_on_the_size(void) {
  TEST_ASSERT_TRUE(plan_layout(150, 100) == plan_layout(150, 100));
  TEST_ASSERT_TRUE(plan_layout(150, 100) != plan_layout(26, 26));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_wide_card_shows_title_reading_and_frame_rate_in_the_large_font);
  RUN_TEST(test_a_short_card_drops_the_frame_rate_before_the_title);
  RUN_TEST(test_a_card_one_reading_tall_shows_only_the_reading);
  RUN_TEST(test_a_narrow_card_uses_the_compact_font_before_giving_up_on_text);
  RUN_TEST(test_a_card_too_small_for_text_shows_one_led);
  RUN_TEST(test_the_led_is_clamped_to_its_size_limits);
  RUN_TEST(test_the_plan_only_depends_on_the_size);
  return UNITY_END();
}
