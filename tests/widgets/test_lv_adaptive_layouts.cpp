// The sizing decisions of the adaptive custom-page cards (bar gauge, key + LED, radial gauge): each
// follows its own pixel size, keeps the standard look at the standard footprint, and degrades to the
// shape or the number (never a clipped label) when small.
//
// BEHAVIOR: PAGE-050 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "lv_bar_gauge_layout.h"
#include "lv_led_row_layout.h"
#include "lv_pose_layout.h"
#include "lv_radial_gauge_format.h"
#include "lv_selectable_layout.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

// ---- bar gauge ---------------------------------------------------------------------------------

static void test_bar_standard_card_is_unchanged(void) {
  using namespace lv_bar_gauge_layout;
  // The built-in Overview battery card: 204 x 34 inside, key "Battery", value "12.10".
  const Plan p = plan(204, 34, 90, 62);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kHeaderRow), static_cast<int>(p.form));
  TEST_ASSERT_FALSE(p.compact);
  TEST_ASSERT_EQUAL_INT(kStandardBarPx, p.bar_px);
}

static void test_bar_short_card_goes_compact(void) {
  using namespace lv_bar_gauge_layout;
  const Plan p = plan(440, 29, 90, 62);  // a one-row strip on a fine grid
  TEST_ASSERT_TRUE(p.compact);
  TEST_ASSERT_EQUAL_INT(kCompactBarPx, p.bar_px);
}

static void test_bar_narrow_card_keeps_value_and_shortens_then_drops_the_key(void) {
  using namespace lv_bar_gauge_layout;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kHeaderShortKey),
                        static_cast<int>(plan(110, 60, 90, 62).form));
  const Plan p = plan(60, 60, 90, 62);
  TEST_ASSERT_FALSE(p.show_key);
  TEST_ASSERT_TRUE(p.compact);
}

static void test_bar_tall_wide_card_gets_a_thicker_bar_and_tall_narrow_a_vertical_one(void) {
  using namespace lv_bar_gauge_layout;
  const Plan wide = plan(440, 270, 90, 62);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kHeaderRow), static_cast<int>(wide.form));
  TEST_ASSERT_TRUE(wide.bar_px > kStandardBarPx);
  const Plan tall = plan(50, 270, 90, 62);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kVertical), static_cast<int>(tall.form));
  const Plan sliver = plan(24, 270, 90, 62);  // too narrow for even a small reading
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kVertical), static_cast<int>(sliver.form));
  TEST_ASSERT_FALSE(sliver.show_value);
  TEST_ASSERT_FALSE(sliver.show_key);
}

// ---- key + LED ---------------------------------------------------------------------------------

static void test_led_row_standard_and_narrow(void) {
  using namespace lv_led_row;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRow),
                        static_cast<int>(plan_led_row(212, 64, 100).form));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRow),
                        static_cast<int>(plan_led_row(90, 29, 100).form));  // key "..."
  const Plan led_only = plan_led_row(45, 29, 100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kLedOnly), static_cast<int>(led_only.form));
}

static void test_led_row_tall_stacks_and_a_thin_strip_is_led_only(void) {
  using namespace lv_led_row;
  const Plan stacked = plan_led_row(212, 270, 100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kStacked), static_cast<int>(stacked.form));
  TEST_ASSERT_TRUE(stacked.led_px > kRowLedPx);
  const Plan thin = plan_led_row(29, 440, 100);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kLedOnly), static_cast<int>(thin.form));
  TEST_ASSERT_TRUE(thin.led_px <= 29);
}

// ---- radial gauge ------------------------------------------------------------------------------

static void test_radial_arc_fills_the_card_with_the_key_above_when_there_is_room(void) {
  using namespace lv_radial_gauge;
  const Plan big = plan(218, 180, 60);
  TEST_ASSERT_TRUE(big.show_key);
  TEST_ASSERT_EQUAL_INT(180 - kKeyLinePx - kRowGapPx, big.diameter);
  TEST_ASSERT_EQUAL_INT(4, big.value_tier);  // 28 pt inside a big arc
  const Plan strip = plan(440, 29, 60);      // a one-row strip: just the arc
  TEST_ASSERT_FALSE(strip.show_key);
  TEST_ASSERT_EQUAL_INT(29, strip.diameter);
  TEST_ASSERT_EQUAL_INT(0, strip.value_tier);
}

static void test_radial_key_that_does_not_fit_shrinks_then_is_cut_and_is_dropped_only_on_a_sliver(
    void) {
  using namespace lv_radial_gauge;
  TEST_ASSERT_FALSE(plan(50, 200, 90).show_key);  // too narrow for a few letters
  TEST_ASSERT_TRUE(plan(100, 200, 90).show_key);
  TEST_ASSERT_FALSE(plan(100, 200, 90).small_key);
  // "Flywheel 1" on a two-column card: too wide in the normal font, fits in the small one.
  const Plan shrunk = plan(96, 129, 104, 84);
  TEST_ASSERT_TRUE(shrunk.show_key);
  TEST_ASSERT_TRUE(shrunk.small_key);
  // Too wide even small: still shown (the label ends in "...") while there is room for a few letters.
  const Plan cut = plan(96, 129, 180, 150);
  TEST_ASSERT_TRUE(cut.show_key);
  TEST_ASSERT_TRUE(cut.small_key);
  TEST_ASSERT_FALSE(plan(60, 200, 180, 150).show_key);
}

// ---- selectable card: how the key and the value share a one-row card ------------------------------

static void test_selectable_key_takes_what_the_value_leaves_over(void) {
  using namespace lv_selectable_layout;
  // A long label next to a short choice: the whole room beside the value (less the gap), not a fixed 40%.
  const int32_t row = 420;
  const int32_t key = 250;   // "Auto Selectable (card)" at Montserrat 20
  const int32_t body = 130;  // "Option B", the check and the chevron
  TEST_ASSERT_EQUAL_INT(key, key_max_width(row, key, body));
  TEST_ASSERT_GREATER_THAN_INT32(row * 2 / 5, key);
  // Never more than it needs, and the gap is kept when the room is tight.
  TEST_ASSERT_EQUAL_INT(80, key_max_width(row, 80, body));
  TEST_ASSERT_EQUAL_INT(row - body - kMinGapPx, key_max_width(row, 400, body));
}

static void test_selectable_key_keeps_two_fifths_when_both_are_long(void) {
  using namespace lv_selectable_layout;
  const int32_t row = 400;
  TEST_ASSERT_EQUAL_INT(160,
                        key_max_width(row, 300, 380));  // the value wants it all: the key keeps 40%
  TEST_ASSERT_EQUAL_INT(160, key_max_width(row, 300, 1000));
  TEST_ASSERT_EQUAL_INT(100, key_max_width(row, 100, 1000));  // a short key is not widened
}

static void test_radial_value_tier_steps_with_the_diameter(void) {
  using namespace lv_radial_gauge;
  TEST_ASSERT_EQUAL_INT(4, value_tier_for_diameter(130));
  TEST_ASSERT_EQUAL_INT(3, value_tier_for_diameter(90));
  TEST_ASSERT_EQUAL_INT(2, value_tier_for_diameter(56));
  TEST_ASSERT_EQUAL_INT(1, value_tier_for_diameter(34));
  TEST_ASSERT_EQUAL_INT(0, value_tier_for_diameter(24));
}

// ---- pose ----------------------------------------------------------------------------------------

// A stand-in for LVGL's text measurement: 0.6 em per character, one em plus a little per line.
static lv_pose_layout::Size fake_measure(lv_pose_layout::Variant variant, int tier) {
  static const int32_t em[] = {24, 20, 16, 14};
  const int32_t px = em[tier];
  const int32_t chars = variant == lv_pose_layout::Variant::k3Line
                            ? 7
                            : (variant == lv_pose_layout::Variant::k2Line ? 14 : 21);
  const int32_t lines = variant == lv_pose_layout::Variant::k3Line
                            ? 3
                            : (variant == lv_pose_layout::Variant::k2Line ? 2 : 1);
  return {chars * px * 6 / 10, lines * (px * 7 / 6)};
}

static void test_pose_standard_card_is_the_three_line_row(void) {
  using namespace lv_pose_layout;
  // The built-in Swerve pose card (about 212 x 128 inside, key "Pose" ~45 px).
  const Plan p = plan(212, 128, 45, fake_measure);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Variant::k3Line), static_cast<int>(p.variant));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kRow), static_cast<int>(p.form));
  TEST_ASSERT_EQUAL_INT(0, p.tier);
}

static void test_pose_gets_shorter_shapes_in_shorter_cards(void) {
  using namespace lv_pose_layout;
  const Plan shorter = plan(212, 58, 45, fake_measure);  // a one-row strip on the 8x4 grid
  // Three lines at the large font no longer fit: a smaller font or fewer lines, but the key stays.
  TEST_ASSERT_TRUE(shorter.tier > 0 || shorter.variant != Variant::k3Line);
  TEST_ASSERT_TRUE(shorter.form != Form::kValueOnly);
  const Plan one = plan(212, 29, 45, fake_measure);  // a one-row strip on the 8x8 grid
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Variant::k1Line), static_cast<int>(one.variant));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kValueOnly),
                        static_cast<int>(one.form));  // no room for the key
}

static void test_pose_keeps_the_key_while_it_can_and_stacks_it_when_narrow(void) {
  using namespace lv_pose_layout;
  const Plan stacked = plan(134, 220, 45, fake_measure);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Form::kStacked), static_cast<int>(stacked.form));
  const Plan none = plan(30, 30, 45, fake_measure);  // nothing fits: ends in "..."
  TEST_ASSERT_TRUE(none.truncate);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_bar_standard_card_is_unchanged);
  RUN_TEST(test_bar_short_card_goes_compact);
  RUN_TEST(test_bar_narrow_card_keeps_value_and_shortens_then_drops_the_key);
  RUN_TEST(test_bar_tall_wide_card_gets_a_thicker_bar_and_tall_narrow_a_vertical_one);
  RUN_TEST(test_led_row_standard_and_narrow);
  RUN_TEST(test_led_row_tall_stacks_and_a_thin_strip_is_led_only);
  RUN_TEST(test_radial_arc_fills_the_card_with_the_key_above_when_there_is_room);
  RUN_TEST(test_radial_key_that_does_not_fit_shrinks_then_is_cut_and_is_dropped_only_on_a_sliver);
  RUN_TEST(test_selectable_key_takes_what_the_value_leaves_over);
  RUN_TEST(test_selectable_key_keeps_two_fifths_when_both_are_long);
  RUN_TEST(test_radial_value_tier_steps_with_the_diameter);
  RUN_TEST(test_pose_standard_card_is_the_three_line_row);
  RUN_TEST(test_pose_gets_shorter_shapes_in_shorter_cards);
  RUN_TEST(test_pose_keeps_the_key_while_it_can_and_stacks_it_when_narrow);
  return UNITY_END();
}
