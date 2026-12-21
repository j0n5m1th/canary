// How LVToggleSwitch sizes itself for the footprint a page gives it: a row of key and switch, a
// shortened key, key stacked over a larger switch, or the switch alone.
//
// BEHAVIOR: PAGE-043 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include <cstdio>

#include "lv_toggle_switch_layout.h"

extern "C" {
#include "unity.h"
}

using namespace lv_toggle_switch_layout;

void setUp() {}
void tearDown() {}

static constexpr int32_t kKeyW = 60;     // a short key such as "Shooter" in the normal font
static constexpr int32_t kKeyLine = 24;  // its line height

static void test_a_standard_card_is_a_row_with_the_key_and_a_pill_switch(void) {
  const Plan p = plan(150, 34, kKeyW, kKeyLine);  // ~a 4x1 cell on the AMOLED
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRow), static_cast<int>(p.form));
  TEST_ASSERT_EQUAL_INT32(28, p.switch_h);
  TEST_ASSERT_EQUAL_INT32(56, p.switch_w);
}

static void test_a_long_key_is_shortened_rather_than_pushing_the_switch_out(void) {
  const Plan p = plan(110, 34, 200, kKeyLine);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kShortKey), static_cast<int>(p.form));
  TEST_ASSERT_EQUAL_INT32(110 - kGapPx - p.switch_w, p.key_w);
  TEST_ASSERT_TRUE(p.key_w >= kMinKeyPx);
}

static void test_a_narrow_short_card_drops_the_key_and_keeps_the_switch(void) {
  const Plan p = plan(70, 30, kKeyW, kKeyLine);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kSwitchOnly), static_cast<int>(p.form));
  TEST_ASSERT_TRUE(p.switch_w > 0 && p.switch_w <= 70);
}

static void test_a_tall_narrow_card_stacks_the_key_over_a_larger_switch(void) {
  const Plan p = plan(80, 100, 100, kKeyLine);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kStacked), static_cast<int>(p.form));
  TEST_ASSERT_TRUE(p.switch_h > kRowMaxSwitchHPx);
  TEST_ASSERT_TRUE(p.switch_h <= kStackedMaxSwitchHPx);
  TEST_ASSERT_TRUE(p.switch_w <= 80);
}

static void test_a_card_narrower_than_a_pill_shrinks_the_pill_to_fit(void) {
  const Plan p = plan(30, 34, kKeyW, kKeyLine);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kSwitchOnly), static_cast<int>(p.form));
  TEST_ASSERT_EQUAL_INT32(30, p.switch_w);
  TEST_ASSERT_EQUAL_INT32(15, p.switch_h);
}

static void test_the_switch_always_fits_its_card_and_is_a_pill(void) {
  // Every content size a page can hand out (the card's pad already taken off), for a short and a long key.
  for (int32_t key_w = 20; key_w <= 240; key_w += 110) {
    for (int32_t cw = 12; cw <= 460; cw += 4) {
      for (int32_t ch = kMinSwitchHPx; ch <= 280; ch += 6) {
        const Plan p = plan(cw, ch, key_w, kKeyLine);
        char message[96];
        std::snprintf(message, sizeof(message), "key %d card %d x %d: switch %d x %d",
                      static_cast<int>(key_w), static_cast<int>(cw), static_cast<int>(ch),
                      static_cast<int>(p.switch_w), static_cast<int>(p.switch_h));
        TEST_ASSERT_TRUE_MESSAGE(p.switch_w <= cw, message);
        TEST_ASSERT_TRUE_MESSAGE(p.switch_h <= ch, message);
        TEST_ASSERT_TRUE_MESSAGE(p.switch_w == p.switch_h * 2 || p.switch_w == p.switch_h * 2 + 1,
                                 message);
        if (p.form == Form::kRow) {
          TEST_ASSERT_TRUE_MESSAGE(key_w + kGapPx + p.switch_w <= cw, message);
        }
        if (p.form == Form::kShortKey) {
          TEST_ASSERT_TRUE_MESSAGE(p.key_w + kGapPx + p.switch_w <= cw, message);
        }
      }
    }
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_standard_card_is_a_row_with_the_key_and_a_pill_switch);
  RUN_TEST(test_a_long_key_is_shortened_rather_than_pushing_the_switch_out);
  RUN_TEST(test_a_narrow_short_card_drops_the_key_and_keeps_the_switch);
  RUN_TEST(test_a_tall_narrow_card_stacks_the_key_over_a_larger_switch);
  RUN_TEST(test_a_card_narrower_than_a_pill_shrinks_the_pill_to_fit);
  RUN_TEST(test_the_switch_always_fits_its_card_and_is_a_pill);
  return UNITY_END();
}
