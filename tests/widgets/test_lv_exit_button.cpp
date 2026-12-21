// LVExitButton (the diagnostics page's X) against a REAL LVGL display: it sits top right inside the
// safe-area margin on the top layer, is big enough to hit, acts on a tap only after its settle time,
// leaves every touch outside it to the page, and gives everything back when deleted.
//
// BEHAVIOR: DIAG-001 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_exit_button.h"

#include <cstdint>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

namespace {

constexpr int32_t kInset = 10;

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;
uint32_t g_tick_ms = 50000;
uint32_t tick_cb() {
  return g_tick_ms;
}
void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

int g_exits = 0;
void on_exit(void *) {
  ++g_exits;
}

void set_size(int32_t w, int32_t h) {
  g_framebuffer.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
  lv_display_set_resolution(g_display, w, h);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
}

}  // namespace

static void test_the_x_sits_top_right_inside_the_margin_in_both_holds(void) {
  const int32_t sizes[2][2] = {{456, 280}, {280, 456}};
  for (const auto &size : sizes) {
    set_size(size[0], size[1]);
    LVExitButton button(kInset, on_exit, nullptr);
    lv_obj_update_layout(button.object());  // the top layer is not part of the screen's layout pass
    lv_area_t area;
    lv_obj_get_coords(button.object(), &area);
    TEST_ASSERT_EQUAL_INT(size[0] - kInset - 1, area.x2);
    TEST_ASSERT_EQUAL_INT(kInset, area.y1);
    TEST_ASSERT_EQUAL_INT(LVExitButton::kWidthPx, area.x2 - area.x1 + 1);
    TEST_ASSERT_EQUAL_INT(LVExitButton::kHeightPx, area.y2 - area.y1 + 1);
    // On the top layer: it belongs to no page.
    TEST_ASSERT_EQUAL_PTR(lv_layer_top(), lv_obj_get_parent(button.object()));
  }
}

static void test_a_touch_just_outside_the_drawn_button_still_hits_it(void) {
  // The drawn button is 56 x 44; a touch within the 14 px margin on any side counts, further does not.
  set_size(456, 280);
  LVExitButton button(kInset, on_exit, nullptr);
  lv_obj_update_layout(button.object());
  lv_area_t a;
  lv_obj_get_coords(button.object(), &a);
  const int32_t m = LVExitButton::kTapMarginPx;
  const lv_point_t inside[] = {{a.x1 - m, a.y1 + 10}, {a.x1 + 10, a.y1 - m}, {a.x2 + m, a.y2 - 5},
                               {a.x2 - 5, a.y2 + m},  {a.x1 - m, a.y1 - m},  {a.x2 + m, a.y2 + m}};
  for (const lv_point_t &p : inside) {
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_hit_test(button.object(), &p), "a touch in the margin missed");
  }
  const lv_point_t outside[] = {{a.x1 - m - 1, a.y1 + 10},
                                {a.x1 + 10, a.y1 - m - 1},
                                {a.x2 + m + 1, a.y2 - 5},
                                {a.x2 - 5, a.y2 + m + 1}};
  for (const lv_point_t &p : outside) {
    TEST_ASSERT_FALSE_MESSAGE(lv_obj_hit_test(button.object(), &p),
                              "the margin is wider than asked");
  }
  // The drawn button itself did not grow.
  TEST_ASSERT_EQUAL_INT(LVExitButton::kWidthPx, a.x2 - a.x1 + 1);
  TEST_ASSERT_EQUAL_INT(LVExitButton::kHeightPx, a.y2 - a.y1 + 1);
}

static void test_a_tap_acts_only_after_the_settle_time(void) {
  set_size(456, 280);
  g_exits = 0;
  LVExitButton button(kInset, on_exit, nullptr);
  lv_obj_send_event(button.object(), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_exits, "the finger that opened the page tapped the X");
  g_tick_ms += LVExitButton::kSettleMs - 1;
  lv_obj_send_event(button.object(), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_INT(0, g_exits);
  g_tick_ms += 1;
  lv_obj_send_event(button.object(), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_INT(1, g_exits);
}

static void test_the_x_is_the_only_thing_on_the_top_layer(void) {
  set_size(456, 280);
  LVExitButton button(kInset, on_exit, nullptr);
  // One small object, not a full-screen overlay: a touch anywhere else reaches the page.
  TEST_ASSERT_EQUAL_UINT32(1, lv_obj_get_child_count(lv_layer_top()));
  TEST_ASSERT_TRUE(lv_obj_get_width(button.object()) < 100);
}

static void test_the_x_gives_back_everything_it_took(void) {
  set_size(456, 280);
  lv_mem_monitor_t before;
  lv_mem_monitor(&before);
  for (int i = 0; i < 20; ++i) {
    LVExitButton button(kInset, on_exit, nullptr);
  }
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_EQUAL_size_t(before.free_size, after.free_size);
  TEST_ASSERT_EQUAL_UINT32(0, lv_obj_get_child_count(lv_layer_top()));
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(456, 280);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  g_framebuffer.assign(static_cast<size_t>(456) * 280, 0);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(g_display, flush_cb);

  UNITY_BEGIN();
  RUN_TEST(test_the_x_sits_top_right_inside_the_margin_in_both_holds);
  RUN_TEST(test_a_touch_just_outside_the_drawn_button_still_hits_it);
  RUN_TEST(test_a_tap_acts_only_after_the_settle_time);
  RUN_TEST(test_the_x_is_the_only_thing_on_the_top_layer);
  RUN_TEST(test_the_x_gives_back_everything_it_took);
  return UNITY_END();
}
