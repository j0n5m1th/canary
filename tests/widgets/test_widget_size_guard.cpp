// The "too small" placeholder a custom-page widget gets when its cell is below the kind's minimum size
// (pages/widget_size_guard.cpp, pages/widget_min_sizes.h), against a REAL LVGL display: it appears over the
// card, goes away when the cell grows, comes back when it shrinks again, absorbs taps, and never touches a
// card that is big enough or a kind with no minimum.
//
// BEHAVIOR: PAGE-051 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "pages/widget_min_sizes.h"
#include "pages/widget_size_guard.h"
#include "widgets/lv_theme_canary.h"

#include <cstring>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kWidth = 456;
constexpr int32_t kHeight = 280;

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}
uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

// A bare card standing in for a widget's root, with the guard attached for `type`.
lv_obj_t *make_card(WidgetType type, int32_t w, int32_t h) {
  lv_obj_t *card = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(card);
  lv_obj_add_style(card, &lv_theme_canary::card_style(), 0);
  lv_obj_t *label = lv_label_create(card);
  lv_label_set_text(label, "content");
  widget_size_guard_attach(card, type);
  lv_obj_set_size(card, w, h);
  lv_obj_update_layout(lv_screen_active());
  return card;
}

void resize(lv_obj_t *card, int32_t w, int32_t h) {
  lv_obj_set_size(card, w, h);
  lv_obj_update_layout(lv_screen_active());
}

const char *overlay_text(lv_obj_t *card) {
  lv_obj_t *overlay = widget_size_guard_overlay(card);
  return overlay == nullptr ? "" : lv_label_get_text(lv_obj_get_child(overlay, 0));
}

}  // namespace

void setUp(void) {
  if (g_display == nullptr) {
    lv_init();
    lv_tick_set_cb(tick_cb);
    g_framebuffer.assign(static_cast<size_t>(kWidth) * static_cast<size_t>(kHeight), 0);
    g_display = lv_display_create(kWidth, kHeight);
    lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                           static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                           LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(g_display, flush_cb);
  }
  lv_obj_clean(lv_screen_active());
}

void tearDown(void) {}

static void test_a_card_below_its_minimum_shows_the_placeholder(void) {
  lv_obj_t *card = make_card(WidgetType::kNT4NumericKeyValue, 40, 30);  // minimum 48 x 26
  TEST_ASSERT_TRUE(widget_size_guard_showing(card));
  lv_obj_t *overlay = widget_size_guard_overlay(card);
  TEST_ASSERT_TRUE(lv_obj_has_flag(overlay, LV_OBJ_FLAG_FLOATING));
  TEST_ASSERT_TRUE(
      lv_obj_has_flag(overlay, LV_OBJ_FLAG_CLICKABLE));  // absorbs a tap meant for the card
  TEST_ASSERT_TRUE(lv_obj_get_width(overlay) > 0);
}

static void test_a_card_at_or_above_its_minimum_is_left_alone(void) {
  lv_obj_t *card = make_card(WidgetType::kNT4NumericKeyValue, 48, 26);
  TEST_ASSERT_FALSE(widget_size_guard_showing(card));
  TEST_ASSERT_NULL(widget_size_guard_overlay(card));  // never built when never needed
}

static void test_the_placeholder_follows_the_cell_as_it_is_resized(void) {
  lv_obj_t *card = make_card(WidgetType::kNT4Selectable, 60, 40);  // minimum 96 x 26
  TEST_ASSERT_TRUE(widget_size_guard_showing(card));
  lv_obj_t *overlay = widget_size_guard_overlay(card);
  resize(card, 200, 40);  // a rotation / bigger cell
  TEST_ASSERT_FALSE(widget_size_guard_showing(card));
  resize(card, 60, 40);
  TEST_ASSERT_TRUE(widget_size_guard_showing(card));
  TEST_ASSERT_TRUE(overlay ==
                   widget_size_guard_overlay(card));  // the same object, not a new one each time
  TEST_ASSERT_EQUAL_UINT32(2, lv_obj_get_child_count(card));  // the content and the one overlay
}

static void test_the_message_says_what_is_needed_when_it_fits_and_shrinks_when_it_does_not(void) {
  lv_obj_t *roomy = make_card(WidgetType::kNT4Selectable, 90, 60);
  TEST_ASSERT_NOT_NULL(std::strstr(overlay_text(roomy), "Too small"));
  TEST_ASSERT_NOT_NULL(std::strstr(overlay_text(roomy), "min 96x26"));

  lv_obj_t *tight = make_card(WidgetType::kNT4CommandButton, 52, 40);  // minimum 56 x 26
  TEST_ASSERT_TRUE(widget_size_guard_showing(tight));
  TEST_ASSERT_NULL(std::strstr(overlay_text(tight), "min "));  // no room for the numbers

  lv_obj_t *sliver = make_card(WidgetType::kNT4CommandButton, 14, 14);
  TEST_ASSERT_TRUE(widget_size_guard_showing(sliver));  // still covered, just with no text at all
}

static void test_a_strip_needs_length_as_well_as_width_and_height(void) {
  // The CAN card's five LEDs need ~62 px along the longer side, only ~20 across.
  TEST_ASSERT_TRUE(widget_size_guard_showing(make_card(WidgetType::kLocalCanStatus, 50, 25)));
  TEST_ASSERT_FALSE(widget_size_guard_showing(make_card(WidgetType::kLocalCanStatus, 70, 25)));
  TEST_ASSERT_FALSE(
      widget_size_guard_showing(make_card(WidgetType::kLocalCanStatus, 25, 70)));  // vertical strip
}

static void test_a_pose_is_fine_as_a_tall_stack_or_a_wide_line_but_not_in_between(void) {
  // 64 x 52 for three stacked lines, or 160 x 26 for a single line: two rectangles, either will do.
  TEST_ASSERT_FALSE(widget_size_guard_showing(make_card(WidgetType::kNT4Pose2d, 70, 60)));
  TEST_ASSERT_FALSE(widget_size_guard_showing(make_card(WidgetType::kNT4Pose2d, 200, 30)));
  TEST_ASSERT_TRUE(widget_size_guard_showing(
      make_card(WidgetType::kNT4Pose2d, 110, 35)));  // too short for 2 lines
  TEST_ASSERT_TRUE(
      widget_size_guard_showing(make_card(WidgetType::kNT4Pose2d, 50, 200)));  // too narrow
}

static void test_a_kind_with_no_minimum_never_gets_one(void) {
  lv_obj_t *card = make_card(WidgetType::kNT4Field, 10, 10);  // a whole-page widget
  TEST_ASSERT_FALSE(widget_size_guard_showing(card));
  TEST_ASSERT_NULL(widget_size_guard_overlay(card));
  widget_size_guard_attach(nullptr, WidgetType::kNT4NumericKeyValue);  // a null root is ignored
}

static void test_every_kind_in_the_table_has_a_positive_minimum(void) {
  for (const WidgetMinSize &entry : kWidgetMinSizes) {
    TEST_ASSERT_TRUE(entry.min_w > 0 && entry.min_h > 0);
    TEST_ASSERT_NOT_NULL(widget_min_size(entry.type));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_card_below_its_minimum_shows_the_placeholder);
  RUN_TEST(test_a_card_at_or_above_its_minimum_is_left_alone);
  RUN_TEST(test_the_placeholder_follows_the_cell_as_it_is_resized);
  RUN_TEST(test_the_message_says_what_is_needed_when_it_fits_and_shrinks_when_it_does_not);
  RUN_TEST(test_a_strip_needs_length_as_well_as_width_and_height);
  RUN_TEST(test_a_pose_is_fine_as_a_tall_stack_or_a_wide_line_but_not_in_between);
  RUN_TEST(test_a_kind_with_no_minimum_never_gets_one);
  RUN_TEST(test_every_kind_in_the_table_has_a_positive_minimum);
  return UNITY_END();
}
