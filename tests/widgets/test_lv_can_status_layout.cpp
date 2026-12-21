// How LVCanStatus sizes itself for the footprint a page gives it: the full readout in whichever
// form and font fits, the LED-only small mode, and LEDs as the last resort for a card too small
// for text.
//
// BEHAVIOR: SYSDIAG-007 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "lv_can_status_layout.h"

extern "C" {
#include "unity.h"
}

using namespace lv_can_status;

void setUp() {}
void tearDown() {}

// The pixel size of a 456x280 / 280x456 page's cells, as the page manager hands them out.
static void test_wide_card_shows_columns_in_the_large_font_with_a_title(void) {
  const Plan plan = plan_layout(446, 135);  // the Overview's 8x2 card
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kColumns), static_cast<int>(plan.form));
  TEST_ASSERT_FALSE(plan.compact);
  TEST_ASSERT_TRUE(plan.title);
}

static void test_tall_card_shows_rows_in_the_large_font(void) {
  const Plan plan = plan_layout(270, 217);  // the Overview in portrait
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRows), static_cast<int>(plan.form));
  TEST_ASSERT_FALSE(plan.compact);
}

static void test_a_one_row_strip_drops_the_title_before_the_font(void) {
  const Plan plan = plan_layout(446, 70);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kColumns), static_cast<int>(plan.form));
  TEST_ASSERT_FALSE(plan.compact);
  TEST_ASSERT_FALSE(plan.title);
}

static void test_a_cramped_card_uses_the_compact_font(void) {
  const Plan rows = plan_layout(128, 217);  // narrow: the readings need the small font
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRows), static_cast<int>(rows.form));
  TEST_ASSERT_TRUE(rows.compact);
  const Plan columns = plan_layout(280, 114);  // wide but short
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kColumns), static_cast<int>(columns.form));
  TEST_ASSERT_TRUE(columns.compact);
}

static void test_a_card_too_small_for_text_falls_back_to_leds(void) {
  const Plan thin = plan_layout(70, 456);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kLeds), static_cast<int>(thin.form));
  TEST_ASSERT_TRUE(thin.leds_vertical);
  const Plan strip = plan_layout(456, 35);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kLeds), static_cast<int>(strip.form));
  TEST_ASSERT_FALSE(strip.leds_vertical);
}

// A small declared footprint is how a page asks for the LED strip: it runs along the longer side.
static void test_a_small_footprint_gets_leds_along_the_longer_side(void) {
  const Plan wide = plan_layout(228, 70);  // 4x1 landscape
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kLeds), static_cast<int>(wide.form));
  TEST_ASSERT_FALSE(wide.leds_vertical);
  const Plan tall = plan_layout(57, 280);  // 1x4 landscape
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kLeds), static_cast<int>(tall.form));
  TEST_ASSERT_TRUE(tall.leds_vertical);
}

static void test_leds_fit_inside_the_card_at_every_size(void) {
  for (int32_t w = 20; w <= 456; w += 13) {
    for (int32_t h = 20; h <= 456; h += 17) {
      const Plan plan = plan_leds(w - 2 * kCardPadPx, h - 2 * kCardPadPx);
      const int32_t cw = w - 2 * kCardPadPx;
      const int32_t ch = h - 2 * kCardPadPx;
      TEST_ASSERT_TRUE(plan.led_px >= kLedMinPx && plan.led_px <= kLedMaxPx);
      // The LED strip never needs more than the card has, once the LEDs can be at least the
      // minimum size at all (below that the card is simply too small to read).
      if (plan.led_px > kLedMinPx) {
        const int32_t along = 5 * plan.led_px + 4 * kLedGapPx;
        TEST_ASSERT_TRUE(along <= (plan.leds_vertical ? ch : cw));
        TEST_ASSERT_TRUE(plan.led_px <= (plan.leds_vertical ? cw : ch));
      }
    }
  }
}

static void test_a_text_form_always_fits_its_card(void) {
  for (int32_t w = 40; w <= 456; w += 7) {
    for (int32_t h = 40; h <= 456; h += 7) {
      const Plan plan = plan_layout(w, h);
      if (plan.form == Form::kLeds) {
        continue;
      }
      const TextTier &t = plan.compact ? kCompact : kLarge;
      const int32_t cw = w - 2 * kCardPadPx;
      const int32_t ch = h - 2 * kCardPadPx;
      if (plan.form == Form::kColumns) {
        TEST_ASSERT_TRUE(fits_columns(t, cw, ch, plan.title));
      } else {
        TEST_ASSERT_TRUE(fits_rows(t, cw, ch, plan.title));
      }
    }
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_wide_card_shows_columns_in_the_large_font_with_a_title);
  RUN_TEST(test_tall_card_shows_rows_in_the_large_font);
  RUN_TEST(test_a_one_row_strip_drops_the_title_before_the_font);
  RUN_TEST(test_a_cramped_card_uses_the_compact_font);
  RUN_TEST(test_a_card_too_small_for_text_falls_back_to_leds);
  RUN_TEST(test_a_small_footprint_gets_leds_along_the_longer_side);
  RUN_TEST(test_leds_fit_inside_the_card_at_every_size);
  RUN_TEST(test_a_text_form_always_fits_its_card);
  return UNITY_END();
}
