// How an adaptive key/value card (the custom-page numeric and string kinds) lays itself out for the
// footprint it is given: the value always stays readable, the key gives way first.
//
// BEHAVIOR: PAGE-050 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "lv_key_value_layout.h"

extern "C" {
#include "unity.h"
}

using namespace lv_key_value_layout;

void setUp() {}
void tearDown() {}

static int form_of(int32_t cw, int32_t ch, int32_t key_w, int32_t value_w) {
  return static_cast<int>(plan(cw, ch, key_w, value_w).form);
}

static void test_a_card_with_room_is_the_plain_row(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRow),
                        form_of(212, 64, 90, 50));  // 4x1 on the 8x4 grid
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRow),
                        form_of(440, 29, 90, 50));  // 8x1 on the 8x8 grid
}

static void test_a_narrow_card_keeps_the_value_and_shortens_the_key(void) {
  const Plan p = plan(108, 29, 90, 50);  // 2x1: key + value is 146 > 108
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRowShortKey), static_cast<int>(p.form));
}

static void test_too_narrow_for_a_key_stacks_it_when_tall_enough_else_drops_it(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kStacked), form_of(60, 64, 90, 50));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kValueOnly), form_of(60, 29, 90, 50));
}

static void test_a_tall_card_stacks_key_over_a_larger_value(void) {
  const Plan p = plan(212, 134, 90, 50);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kStacked), static_cast<int>(p.form));
  TEST_ASSERT_TRUE(p.big_value);
}

static void test_a_value_wider_than_the_card_steps_down_the_font(void) {
  const Plan small = plan(200, 29, 90, 270);  // 270 * 2/3 = 180 fits
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kValueOnly), static_cast<int>(small.form));
  TEST_ASSERT_TRUE(small.small_value);
  const Plan tiny = plan(29, 29, 90, 50);  // 50 * 7/12 = 29 fits
  TEST_ASSERT_TRUE(tiny.tiny_value);
  const Plan none = plan(20, 29, 90, 50);  // nothing fits: it ends in "..."
  TEST_ASSERT_FALSE(none.small_value || none.tiny_value || none.big_value);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_card_with_room_is_the_plain_row);
  RUN_TEST(test_a_narrow_card_keeps_the_value_and_shortens_the_key);
  RUN_TEST(test_too_narrow_for_a_key_stacks_it_when_tall_enough_else_drops_it);
  RUN_TEST(test_a_tall_card_stacks_key_over_a_larger_value);
  RUN_TEST(test_a_value_wider_than_the_card_steps_down_the_font);
  return UNITY_END();
}
