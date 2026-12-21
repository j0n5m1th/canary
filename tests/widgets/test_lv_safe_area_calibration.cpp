// LVSafeAreaCalibration against a REAL LVGL display: red brackets at the true
// panel corners, green brackets at the distance given (the bezel clearance),
// and -- the page was pulled from the rotation after a board crash on swiping
// to it -- every object it made is released on teardown, repeatably, without
// disturbing the rest of the screen or leaking LVGL memory.
//
// BEHAVIOR: PAGE-013 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_safe_area_calibration.h"
#include "widgets/lv_theme_canary.h"

#include <cstdint>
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
uint32_t tick_cb() {
  return 0;
}

struct Extent {
  int32_t min_x = INT32_MAX;
  int32_t min_y = INT32_MAX;
  int32_t max_x = INT32_MIN;
  int32_t max_y = INT32_MIN;
  int count = 0;
};

// Bounding box of every bar of `color` that is a direct child of `parent`.
Extent extent_of(lv_obj_t *parent, lv_color_t color) {
  Extent e;
  for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
    lv_obj_t *child = lv_obj_get_child(parent, static_cast<int32_t>(i));
    if (!lv_color_eq(lv_obj_get_style_bg_color(child, LV_PART_MAIN), color) ||
        lv_obj_get_style_bg_opa(child, LV_PART_MAIN) != LV_OPA_COVER) {
      continue;
    }
    lv_area_t area;
    lv_obj_get_coords(child, &area);
    e.min_x = area.x1 < e.min_x ? area.x1 : e.min_x;
    e.min_y = area.y1 < e.min_y ? area.y1 : e.min_y;
    e.max_x = area.x2 > e.max_x ? area.x2 : e.max_x;
    e.max_y = area.y2 > e.max_y ? area.y2 : e.max_y;
    ++e.count;
  }
  return e;
}

size_t used_bytes() {
  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  return mon.total_size - mon.free_size;
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

static void test_brackets_sit_at_the_true_edge_and_at_the_clearance(void) {
  lv_obj_t *screen = lv_screen_active();
  LVSafeAreaCalibration calibration(screen, screen, 8);
  lv_obj_update_layout(screen);

  // Four corners, two bars each.
  const Extent red = extent_of(screen, lv_theme_canary::danger());
  const Extent green = extent_of(screen, lv_theme_canary::accent());
  TEST_ASSERT_EQUAL_INT(8, red.count);
  TEST_ASSERT_EQUAL_INT(8, green.count);

  // Red: flush against the panel's true edge, all four sides.
  TEST_ASSERT_EQUAL_INT(0, red.min_x);
  TEST_ASSERT_EQUAL_INT(0, red.min_y);
  TEST_ASSERT_EQUAL_INT(kWidth - 1, red.max_x);
  TEST_ASSERT_EQUAL_INT(kHeight - 1, red.max_y);

  // Green: exactly the clearance in from each edge -- the line the page content
  // must stay inside.
  TEST_ASSERT_EQUAL_INT(8, green.min_x);
  TEST_ASSERT_EQUAL_INT(8, green.min_y);
  TEST_ASSERT_EQUAL_INT(kWidth - 1 - 8, green.max_x);
  TEST_ASSERT_EQUAL_INT(kHeight - 1 - 8, green.max_y);
}

static void test_the_green_brackets_follow_the_distance_given(void) {
  lv_obj_t *screen = lv_screen_active();
  LVSafeAreaCalibration calibration(screen, screen, 14);
  lv_obj_update_layout(screen);
  const Extent green = extent_of(screen, lv_theme_canary::accent());
  TEST_ASSERT_EQUAL_INT(14, green.min_x);
  TEST_ASSERT_EQUAL_INT(kHeight - 1 - 14, green.max_y);
}

static void test_zero_distance_draws_only_the_true_edge_set(void) {
  lv_obj_t *screen = lv_screen_active();
  LVSafeAreaCalibration calibration(screen, screen, 0);
  lv_obj_update_layout(screen);
  TEST_ASSERT_EQUAL_INT(8, extent_of(screen, lv_theme_canary::danger()).count);
  TEST_ASSERT_EQUAL_INT(0, extent_of(screen, lv_theme_canary::accent()).count);
}

static void test_teardown_releases_every_object(void) {
  lv_obj_t *screen = lv_screen_active();
  const uint32_t children_before = lv_obj_get_child_count(screen);
  {
    LVSafeAreaCalibration calibration(screen, screen, 8);
    TEST_ASSERT_TRUE(lv_obj_get_child_count(screen) > children_before);
  }
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(children_before, lv_obj_get_child_count(screen),
                                   "the calibration page left objects behind");
}

static void test_teardown_in_the_page_managers_order_is_safe(void) {
  // page_manager deletes the widget first and its container afterwards. The
  // bars live on the screen (not in the container), so deleting the container
  // after the widget must neither double-free nor strand them.
  lv_obj_t *screen = lv_screen_active();
  const uint32_t children_before = lv_obj_get_child_count(screen);

  lv_obj_t *container = lv_obj_create(screen);
  auto *calibration = new LVSafeAreaCalibration(container, screen, 8);
  lv_obj_update_layout(screen);

  delete calibration;
  lv_obj_delete(container);
  TEST_ASSERT_EQUAL_UINT32(children_before, lv_obj_get_child_count(screen));
}

static void test_repeated_build_and_teardown_does_not_leak_memory(void) {
  lv_obj_t *screen = lv_screen_active();
  // One round to settle any one-time allocations, then compare.
  {
    LVSafeAreaCalibration warmup(screen, screen, 8);
  }
  const size_t baseline = used_bytes();
  for (int i = 0; i < 200; ++i) {
    LVSafeAreaCalibration calibration(screen, screen, 8);
    lv_obj_update_layout(screen);
  }
  TEST_ASSERT_TRUE_MESSAGE(used_bytes() <= baseline + 64,
                           "building and tearing down the calibration page leaks LVGL memory");
}

static void test_the_brackets_follow_the_display_when_the_board_is_turned(void) {
  // The brackets hang off the screen, so nothing re-lays them out on a rotation. Left in the shape
  // of the hold the page was opened in, they would run off the panel in the other hold and leave the
  // true corners unmarked.
  lv_obj_t *screen = lv_screen_active();
  LVSafeAreaCalibration calibration(screen, screen, 8);

  for (int turn = 0; turn < 3; ++turn) {
    const bool portrait = (turn % 2) == 0;
    lv_display_set_rotation(g_display, portrait ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
    lv_obj_update_layout(screen);
    const int32_t width = portrait ? kHeight : kWidth;
    const int32_t height = portrait ? kWidth : kHeight;
    TEST_ASSERT_EQUAL_INT(width, lv_display_get_horizontal_resolution(g_display));

    const Extent red = extent_of(screen, lv_theme_canary::danger());
    const Extent green = extent_of(screen, lv_theme_canary::accent());
    TEST_ASSERT_EQUAL_INT(0, red.min_x);
    TEST_ASSERT_EQUAL_INT(0, red.min_y);
    TEST_ASSERT_EQUAL_INT(width - 1, red.max_x);
    TEST_ASSERT_EQUAL_INT(height - 1, red.max_y);
    TEST_ASSERT_EQUAL_INT(8, green.min_x);
    TEST_ASSERT_EQUAL_INT(8, green.min_y);
    TEST_ASSERT_EQUAL_INT(width - 1 - 8, green.max_x);
    TEST_ASSERT_EQUAL_INT(height - 1 - 8, green.max_y);
  }
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_0);
}

static void test_a_rotation_after_teardown_does_not_reach_the_deleted_widget(void) {
  // The widget listens on the screen for a resize; the listener must go with it.
  lv_obj_t *screen = lv_screen_active();
  const uint32_t events_before = lv_obj_get_event_count(screen);
  {
    LVSafeAreaCalibration calibration(screen, screen, 8);
    TEST_ASSERT_EQUAL_UINT32(events_before + 1, lv_obj_get_event_count(screen));
  }
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(events_before, lv_obj_get_event_count(screen),
                                   "the calibration page left its screen listener behind");
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
  lv_obj_update_layout(screen);
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_0);
  lv_obj_update_layout(screen);
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(kWidth, kHeight);
  g_framebuffer.assign(static_cast<size_t>(kWidth) * kHeight, 0);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(g_display, flush_cb);

  UNITY_BEGIN();
  RUN_TEST(test_brackets_sit_at_the_true_edge_and_at_the_clearance);
  RUN_TEST(test_the_green_brackets_follow_the_distance_given);
  RUN_TEST(test_zero_distance_draws_only_the_true_edge_set);
  RUN_TEST(test_teardown_releases_every_object);
  RUN_TEST(test_teardown_in_the_page_managers_order_is_safe);
  RUN_TEST(test_repeated_build_and_teardown_does_not_leak_memory);
  RUN_TEST(test_the_brackets_follow_the_display_when_the_board_is_turned);
  RUN_TEST(test_a_rotation_after_teardown_does_not_reach_the_deleted_widget);
  return UNITY_END();
}
