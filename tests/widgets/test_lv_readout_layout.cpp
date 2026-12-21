// How LVReadout sizes its rows and title for the footprint a page gives it.

#include "lv_readout_layout.h"

extern "C" {
#include "unity.h"
}

using namespace lv_readout;

void setUp() {}
void tearDown() {}

static void test_a_big_card_keeps_the_title_and_the_large_rows(void) {
  const Plan plan = plan_layout(456, 280, 8);
  TEST_ASSERT_TRUE(plan.title);
  TEST_ASSERT_FALSE(plan.rows_small);
  TEST_ASSERT_EQUAL_size_t(8, plan.visible_rows);
}

// BEHAVIOR: PAGE-054
static void test_a_shorter_card_steps_the_rows_down_before_dropping_the_title(void) {
  const Plan plan = plan_layout(228, 200, 8);
  TEST_ASSERT_TRUE(plan.title);
  TEST_ASSERT_TRUE(plan.rows_small);
  TEST_ASSERT_EQUAL_size_t(8, plan.visible_rows);
}

// BEHAVIOR: PAGE-054
static void test_a_shorter_card_still_drops_the_title_to_keep_every_row(void) {
  const Plan plan = plan_layout(228, 170, 8);
  TEST_ASSERT_FALSE(plan.title);
  TEST_ASSERT_TRUE(plan.rows_small);
  TEST_ASSERT_EQUAL_size_t(8, plan.visible_rows);
}

// BEHAVIOR: PAGE-054
static void test_a_card_too_short_for_every_row_shows_the_first_ones_that_fit(void) {
  const Plan plan = plan_layout(228, 100, 8);
  TEST_ASSERT_FALSE(plan.title);
  TEST_ASSERT_TRUE(plan.rows_small);
  TEST_ASSERT_EQUAL_size_t(5, plan.visible_rows);
  // The rows it shows really fit.
  TEST_ASSERT_TRUE(rows_height(plan.visible_rows, kSmallLinePx) <= 100 - 2 * kCardPadPx);
}

static void test_there_is_always_at_least_one_row_and_never_more_than_the_provider_has(void) {
  TEST_ASSERT_EQUAL_size_t(1, plan_layout(228, 10, 8).visible_rows);
  TEST_ASSERT_EQUAL_size_t(2, plan_layout(228, 60, 2).visible_rows);
  TEST_ASSERT_EQUAL_size_t(0, plan_layout(228, 40, 0).visible_rows);
}

static void test_a_row_in_a_one_cell_high_card_leaves_the_title_off(void) {
  const Plan plan = plan_layout(228, 56, 3);  // the IMU attitude in a 4x1 cell
  TEST_ASSERT_FALSE(plan.title);
  TEST_ASSERT_TRUE(plan.visible_rows >= 2);
}

static void test_a_card_too_narrow_for_the_large_font_uses_the_small_one_at_any_height(void) {
  const Plan roomy = plan_layout(120, 280, 3, true);
  TEST_ASSERT_FALSE(roomy.rows_small);
  const Plan narrow = plan_layout(120, 280, 3, false);
  TEST_ASSERT_TRUE(narrow.rows_small);
  TEST_ASSERT_TRUE(narrow.title);  // it still has the height for the title
  TEST_ASSERT_EQUAL_size_t(3, narrow.visible_rows);
  // Too short for every row even in the small font: the same fallback as a wide card.
  const Plan cramped = plan_layout(120, 70, 8, false);
  TEST_ASSERT_FALSE(cramped.title);
  TEST_ASSERT_TRUE(cramped.rows_small);
  TEST_ASSERT_TRUE(cramped.visible_rows < 8);
}

static void test_more_rows_never_get_larger_type_in_the_same_card(void) {
  const Plan few = plan_layout(228, 120, 3);
  const Plan many = plan_layout(228, 120, 8);
  TEST_ASSERT_TRUE(!few.rows_small || many.rows_small);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_a_big_card_keeps_the_title_and_the_large_rows);
  RUN_TEST(test_a_shorter_card_steps_the_rows_down_before_dropping_the_title);
  RUN_TEST(test_a_shorter_card_still_drops_the_title_to_keep_every_row);
  RUN_TEST(test_a_card_too_short_for_every_row_shows_the_first_ones_that_fit);
  RUN_TEST(test_there_is_always_at_least_one_row_and_never_more_than_the_provider_has);
  RUN_TEST(test_a_row_in_a_one_cell_high_card_leaves_the_title_off);
  RUN_TEST(test_a_card_too_narrow_for_the_large_font_uses_the_small_one_at_any_height);
  RUN_TEST(test_more_rows_never_get_larger_type_in_the_same_card);
  return UNITY_END();
}
