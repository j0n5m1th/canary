// LVPageIndicator against a REAL LVGL display: after a page change the overlay
// must appear with the right name/dots/tier bars, hold, fade, and disappear on
// its own; it must be visible in the rendered frame and gone from it afterwards,
// never intercept touch, and cost nothing while hidden.
//
// BEHAVIOR: PAGE-012 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_page_indicator.h"
#include "widgets/lv_theme_canary.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kWidth = 456;
constexpr int32_t kHeight = 280;
constexpr int32_t kInset = 8;

using namespace lv_page_indicator;

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;
int g_invalidations = 0;
uint32_t g_tick_ms = 0;

uint32_t tick_cb() {
  return g_tick_ms;
}
void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}
void count_invalidation(lv_event_t *) {
  ++g_invalidations;
}

// Render what is pending so the framebuffer and layout are current.
void settle() {
  g_tick_ms += 50;
  lv_obj_update_layout(lv_layer_top());
  lv_refr_now(g_display);
}

uint16_t pixel(int32_t x, int32_t y) {
  return g_framebuffer[static_cast<size_t>(y) * static_cast<size_t>(kWidth) +
                       static_cast<size_t>(x)];
}

lv_point_t center_of(lv_obj_t *obj) {
  lv_area_t area;
  lv_obj_get_coords(obj, &area);
  return {(area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2};
}

// Depth-first search for a label showing exactly `text`.
lv_obj_t *find_label(lv_obj_t *obj, const char *text) {
  if (lv_obj_check_type(obj, &lv_label_class) && std::strcmp(lv_label_get_text(obj), text) == 0) {
    return obj;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    if (lv_obj_t *found = find_label(lv_obj_get_child(obj, static_cast<int32_t>(i)), text)) {
      return found;
    }
  }
  return nullptr;
}

size_t count_unhidden_children(lv_obj_t *parent) {
  size_t n = 0;
  for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
    if (!lv_obj_has_flag(lv_obj_get_child(parent, static_cast<int32_t>(i)), LV_OBJ_FLAG_HIDDEN)) {
      ++n;
    }
  }
  return n;
}

const bool kAllTiers[3] = {true, true, true};
const bool kOnlyStandard[3] = {true, false, false};

}  // namespace

void setUp(void) {
  lv_obj_clean(lv_layer_top());
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x808080), 0);
  settle();
  g_invalidations = 0;
}

void tearDown(void) {}

static void test_starts_hidden_and_inert(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  TEST_ASSERT_FALSE(indicator.visible());
  TEST_ASSERT_TRUE(lv_obj_has_flag(indicator.pill(), LV_OBJ_FLAG_HIDDEN));
  TEST_ASSERT_TRUE(lv_obj_has_flag(indicator.tier_column(), LV_OBJ_FLAG_HIDDEN));
  // Never intercepts touch or scrolling, shown or not.
  TEST_ASSERT_FALSE(lv_obj_has_flag(indicator.pill(), LV_OBJ_FLAG_CLICKABLE));
  TEST_ASSERT_FALSE(lv_obj_has_flag(indicator.pill(), LV_OBJ_FLAG_SCROLLABLE));
  TEST_ASSERT_FALSE(lv_obj_has_flag(indicator.tier_column(), LV_OBJ_FLAG_CLICKABLE));
}

static void test_show_displays_name_dots_and_lit_dot(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("CTRESwerve", 2, 5, 0, kAllTiers, 3, g_tick_ms);
  settle();

  TEST_ASSERT_TRUE(indicator.visible());
  TEST_ASSERT_EQUAL_UINT8(255, indicator.opacity());
  TEST_ASSERT_FALSE(lv_obj_has_flag(indicator.pill(), LV_OBJ_FLAG_HIDDEN));
  TEST_ASSERT_NOT_NULL(find_label(indicator.pill(), "CTRESwerve"));
  TEST_ASSERT_EQUAL_UINT(5, indicator.visible_dot_count());

  // Exactly one dot is lit (accent), the page's own position.
  lv_obj_t *dot_row = lv_obj_get_child(indicator.pill(), 1);
  size_t lit = 99;
  size_t lit_count = 0;
  for (size_t i = 0; i < 5; ++i) {
    lv_obj_t *dot = lv_obj_get_child(dot_row, static_cast<int32_t>(i));
    TEST_ASSERT_FALSE(lv_obj_has_flag(dot, LV_OBJ_FLAG_HIDDEN));
    if (lv_color_eq(lv_obj_get_style_bg_color(dot, LV_PART_MAIN), lv_theme_canary::accent())) {
      lit = i;
      ++lit_count;
    }
  }
  TEST_ASSERT_EQUAL_UINT(1, lit_count);
  TEST_ASSERT_EQUAL_UINT(2, lit);
  // Dots beyond the page count stay hidden.
  TEST_ASSERT_TRUE(lv_obj_has_flag(lv_obj_get_child(dot_row, 5), LV_OBJ_FLAG_HIDDEN));
}

static void test_swiping_to_the_next_page_moves_the_lit_dot(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  lv_obj_t *dot_row = nullptr;
  auto lit_dot = [&]() {
    dot_row = lv_obj_get_child(indicator.pill(), 1);
    for (size_t i = 0; i < 8; ++i) {
      lv_obj_t *dot = lv_obj_get_child(dot_row, static_cast<int32_t>(i));
      if (!lv_obj_has_flag(dot, LV_OBJ_FLAG_HIDDEN) &&
          lv_color_eq(lv_obj_get_style_bg_color(dot, LV_PART_MAIN), lv_theme_canary::accent())) {
        return static_cast<int>(i);
      }
    }
    return -1;
  };
  indicator.show("FMS", 0, 4, 0, kAllTiers, 3, g_tick_ms);
  TEST_ASSERT_EQUAL_INT(0, lit_dot());
  indicator.show("CTRESwerve", 1, 4, 0, kAllTiers, 3, g_tick_ms);
  TEST_ASSERT_EQUAL_INT(1, lit_dot());
}

static void test_many_pages_cap_the_dot_row(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("Cam", 14, 30, 2, kAllTiers, 3, g_tick_ms);
  TEST_ASSERT_EQUAL_UINT(kMaxDots, indicator.visible_dot_count());
  lv_obj_t *dot_row = lv_obj_get_child(indicator.pill(), 1);
  TEST_ASSERT_EQUAL_UINT(kMaxDots, count_unhidden_children(dot_row));
}

static void test_a_shrinking_tier_hides_the_extra_dots(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("A", 0, 8, 0, kAllTiers, 3, g_tick_ms);
  indicator.show("B", 0, 2, 0, kAllTiers, 3, g_tick_ms);
  TEST_ASSERT_EQUAL_UINT(2, indicator.visible_dot_count());
  TEST_ASSERT_EQUAL_UINT(2, count_unhidden_children(lv_obj_get_child(indicator.pill(), 1)));
}

static void test_tier_bars_show_only_when_there_is_another_tier(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);

  indicator.show("FMS", 0, 4, 0, kOnlyStandard, 3, g_tick_ms);
  TEST_ASSERT_EQUAL_UINT(0, indicator.visible_tier_count());
  TEST_ASSERT_TRUE(lv_obj_has_flag(indicator.tier_column(), LV_OBJ_FLAG_HIDDEN));

  indicator.show("FMS", 0, 4, 1, kAllTiers, 3, g_tick_ms);
  TEST_ASSERT_EQUAL_UINT(3, indicator.visible_tier_count());
  TEST_ASSERT_FALSE(lv_obj_has_flag(indicator.tier_column(), LV_OBJ_FLAG_HIDDEN));
  // The active tier's bar is the lit one.
  for (size_t i = 0; i < 3; ++i) {
    lv_obj_t *bar = lv_obj_get_child(indicator.tier_column(), static_cast<int32_t>(i));
    const bool lit =
        lv_color_eq(lv_obj_get_style_bg_color(bar, LV_PART_MAIN), lv_theme_canary::accent());
    TEST_ASSERT_EQUAL(i == 1, lit);
  }

  // An empty tier gets no bar (nothing to swipe to there).
  const bool standard_and_cameras[3] = {true, false, true};
  indicator.show("Cam0", 0, 1, 2, standard_and_cameras, 3, g_tick_ms);
  TEST_ASSERT_EQUAL_UINT(2, indicator.visible_tier_count());
  TEST_ASSERT_TRUE(
      lv_obj_has_flag(lv_obj_get_child(indicator.tier_column(), 1), LV_OBJ_FLAG_HIDDEN));
}

static void test_holds_then_fades_then_hides_by_itself(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  const uint32_t start = 5000;
  indicator.show("FMS", 0, 3, 0, kAllTiers, 3, start);

  indicator.poll(start + kHoldMs - 1);
  TEST_ASSERT_TRUE(indicator.visible());
  TEST_ASSERT_EQUAL_UINT8(255, indicator.opacity());

  indicator.poll(start + kHoldMs + kFadeMs / 2);
  TEST_ASSERT_TRUE(indicator.visible());
  TEST_ASSERT_TRUE(indicator.opacity() > 0 && indicator.opacity() < 255);

  indicator.poll(start + kTotalMs);
  TEST_ASSERT_FALSE(indicator.visible());
  TEST_ASSERT_TRUE(lv_obj_has_flag(indicator.pill(), LV_OBJ_FLAG_HIDDEN));
  TEST_ASSERT_TRUE(lv_obj_has_flag(indicator.tier_column(), LV_OBJ_FLAG_HIDDEN));
}

static void test_showing_again_restarts_the_hold(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("FMS", 0, 3, 0, kAllTiers, 3, 0);
  indicator.poll(kHoldMs + 100);  // mid-fade
  TEST_ASSERT_TRUE(indicator.opacity() < 255);

  indicator.show("CTRESwerve", 1, 3, 0, kAllTiers, 3, kHoldMs + 100);
  TEST_ASSERT_EQUAL_UINT8(255, indicator.opacity());
  indicator.poll(kHoldMs + 100 + kHoldMs - 1);
  TEST_ASSERT_TRUE(indicator.visible());
  TEST_ASSERT_EQUAL_UINT8(255, indicator.opacity());
}

static void test_timing_survives_the_tick_counter_wrapping(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  const uint32_t start = 0xFFFFFF00u;
  indicator.show("FMS", 0, 3, 0, kAllTiers, 3, start);
  indicator.poll(start + 600);  // wraps past zero; still inside the hold
  TEST_ASSERT_TRUE(indicator.visible());
  TEST_ASSERT_EQUAL_UINT8(255, indicator.opacity());
  indicator.poll(start + kTotalMs);
  TEST_ASSERT_FALSE(indicator.visible());
}

static void test_hide_is_immediate_and_idempotent(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("FMS", 0, 3, 0, kAllTiers, 3, g_tick_ms);
  indicator.hide();
  TEST_ASSERT_FALSE(indicator.visible());
  indicator.hide();
  TEST_ASSERT_FALSE(indicator.visible());
}

static void test_long_page_names_are_shortened(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("AVeryLongDiscoveredCameraName", 0, 1, 2, kAllTiers, 3, g_tick_ms);
  TEST_ASSERT_NOT_NULL(find_label(indicator.pill(), "AVeryLongDiscov..."));
  TEST_ASSERT_NULL(find_label(indicator.pill(), "AVeryLongDiscoveredCameraName"));
}

static void test_pill_sits_inside_the_safe_area_at_bottom_center(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("CTRESwerve", 0, 8, 0, kAllTiers, 3, g_tick_ms);
  settle();
  lv_area_t area;
  lv_obj_get_coords(indicator.pill(), &area);
  TEST_ASSERT_TRUE_MESSAGE(area.y2 <= kHeight - 1 - kInset,
                           "pill overlaps the bottom safe-area inset");
  TEST_ASSERT_TRUE(area.x1 >= kInset && area.x2 <= kWidth - 1 - kInset);
  const int32_t center_x = (area.x1 + area.x2) / 2;
  TEST_ASSERT_INT32_WITHIN(2, kWidth / 2, center_x);

  lv_obj_get_coords(indicator.tier_column(), &area);
  TEST_ASSERT_TRUE_MESSAGE(area.x2 <= kWidth - 1 - kInset,
                           "tier bars overlap the right safe-area inset");
}

static void test_overlay_is_in_the_rendered_frame_then_gone(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  settle();
  const lv_point_t pill_center_before = {kWidth / 2, kHeight - kInset - 30};
  const uint16_t background = pixel(pill_center_before.x, pill_center_before.y);

  indicator.show("CTRESwerve", 0, 5, 0, kAllTiers, 3, g_tick_ms);
  settle();
  const lv_point_t center = center_of(indicator.pill());
  const uint16_t over_pill = pixel(center.x - 60, center.y);  // left of the dots, on the pill body
  TEST_ASSERT_NOT_EQUAL_MESSAGE(background, over_pill, "pill is not drawn into the frame");
  // The tier column is drawn at the right edge too.
  const lv_point_t tier_center = center_of(indicator.tier_column());
  TEST_ASSERT_NOT_EQUAL(background, pixel(tier_center.x, tier_center.y - 2));

  indicator.poll(g_tick_ms + kTotalMs + 10);
  settle();
  TEST_ASSERT_EQUAL_UINT16_MESSAGE(background, pixel(center.x - 60, center.y),
                                   "pill is still drawn after it expired");
  TEST_ASSERT_EQUAL_UINT16(background, pixel(tier_center.x, tier_center.y - 2));
}

static void test_polling_while_hidden_never_invalidates(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  settle();
  g_invalidations = 0;
  for (int i = 0; i < 1000; ++i) {
    indicator.poll(static_cast<uint32_t>(i) * 3);
  }
  settle();
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_invalidations, "an idle indicator invalidated the screen");
}

static void test_polling_during_the_hold_does_not_invalidate(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("FMS", 0, 3, 0, kAllTiers, 3, 0);
  settle();
  g_invalidations = 0;
  for (uint32_t t = 0; t < kHoldMs; t += 7) {
    indicator.poll(t);
  }
  settle();
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_invalidations, "holding at full opacity redrew the screen");
}

static void test_the_fade_invalidates_only_a_bounded_number_of_times(void) {
  LVPageIndicator indicator(lv_layer_top(), kInset);
  indicator.show("FMS", 0, 3, 0, kAllTiers, 3, 0);
  settle();
  g_invalidations = 0;
  // A 1 ms poll through the fade: stepped opacity bounds the redraw count even
  // though the main loop polls far faster than the fade changes.
  for (uint32_t t = kHoldMs; t < kTotalMs; ++t) {
    indicator.poll(t);
  }
  const int during_fade = g_invalidations;
  TEST_ASSERT_TRUE_MESSAGE(during_fade > 0, "the fade never reached the screen");
  TEST_ASSERT_TRUE_MESSAGE(during_fade < 400, "the fade invalidated on nearly every poll");
}

size_t pool_used_bytes() {
  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  return mon.total_size - mon.free_size;
}

// The indicator is built once at boot and lives for the life of the firmware, in
// LVGL's fixed pool (also home to the camera page's frame buffers). Pin its cost
// down, and that using it never grows or leaks that pool.
static void test_memory_cost_is_small_and_never_grows(void) {
  const size_t before = pool_used_bytes();
  size_t built = 0;
  {
    LVPageIndicator indicator(lv_layer_top(), kInset);
    built = pool_used_bytes() - before;
    std::printf("[heap] page indicator permanent cost: %zu bytes (host pointer width)\n", built);
    // ~14 small objects. Host builds use 8-byte pointers, so the board's figure
    // is lower; this guards against a regression that makes it grow.
    TEST_ASSERT_TRUE_MESSAGE(built < 8192, "the page indicator costs too much LVGL pool memory");

    // Showing, fading and hiding it many times allocates nothing further.
    indicator.show("CTRESwerve", 2, 8, 0, kAllTiers, 3, 0);
    const size_t after_first_show = pool_used_bytes();
    for (int i = 0; i < 500; ++i) {
      indicator.show(i % 2 ? "FMS" : "AVeryLongDiscoveredCameraName", static_cast<size_t>(i % 8), 8,
                     static_cast<size_t>(i % 3), kAllTiers, 3, static_cast<uint32_t>(i) * 10);
      indicator.poll(static_cast<uint32_t>(i) * 10 + kHoldMs + 100);
      indicator.hide();
    }
    TEST_ASSERT_TRUE_MESSAGE(pool_used_bytes() <= after_first_show + 64,
                             "showing the indicator repeatedly grows LVGL's pool");
  }
  TEST_ASSERT_TRUE_MESSAGE(pool_used_bytes() <= before + 64,
                           "tearing the indicator down leaks LVGL memory");
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(kWidth, kHeight);
  g_framebuffer.assign(static_cast<size_t>(kWidth) * kHeight, 0);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  // DIRECT mode renders only invalidated areas, at their real position in a
  // full-frame buffer: pixels are inspectable and invalidations still counted.
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_DIRECT);
  lv_display_set_flush_cb(g_display, flush_cb);
  lv_display_add_event_cb(g_display, count_invalidation, LV_EVENT_INVALIDATE_AREA, nullptr);

  UNITY_BEGIN();
  RUN_TEST(test_starts_hidden_and_inert);
  RUN_TEST(test_show_displays_name_dots_and_lit_dot);
  RUN_TEST(test_swiping_to_the_next_page_moves_the_lit_dot);
  RUN_TEST(test_many_pages_cap_the_dot_row);
  RUN_TEST(test_a_shrinking_tier_hides_the_extra_dots);
  RUN_TEST(test_tier_bars_show_only_when_there_is_another_tier);
  RUN_TEST(test_holds_then_fades_then_hides_by_itself);
  RUN_TEST(test_showing_again_restarts_the_hold);
  RUN_TEST(test_timing_survives_the_tick_counter_wrapping);
  RUN_TEST(test_hide_is_immediate_and_idempotent);
  RUN_TEST(test_long_page_names_are_shortened);
  RUN_TEST(test_pill_sits_inside_the_safe_area_at_bottom_center);
  RUN_TEST(test_overlay_is_in_the_rendered_frame_then_gone);
  RUN_TEST(test_polling_while_hidden_never_invalidates);
  RUN_TEST(test_polling_during_the_hold_does_not_invalidate);
  RUN_TEST(test_the_fade_invalidates_only_a_bounded_number_of_times);
  RUN_TEST(test_memory_cost_is_small_and_never_grows);
  return UNITY_END();
}
