// LVRobotEnabledBorder against a REAL LVGL display: while active, the panel's four edges are
// painted in the accent color and pulse; inactive, nothing is drawn; it never intercepts touch.
//
// BEHAVIOR: DISP-024 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_robot_enabled_border.h"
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
constexpr int32_t kRadius = 28;

using namespace lv_robot_enabled_border;

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;
uint32_t g_tick_ms = 0;

uint32_t tick_cb() {
  return g_tick_ms;
}
void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

void settle() {
  g_tick_ms += 50;
  lv_obj_update_layout(lv_layer_top());
  lv_refr_now(g_display);
}

uint16_t pixel(int32_t x, int32_t y) {
  return g_framebuffer[static_cast<size_t>(y) * static_cast<size_t>(kWidth) +
                       static_cast<size_t>(x)];
}

}  // namespace

void setUp(void) {
  lv_obj_clean(lv_layer_top());
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x000000), 0);
  settle();
}

void tearDown(void) {}

static void test_it_starts_hidden_and_never_takes_touch(void) {
  LVRobotEnabledBorder border(lv_layer_top(), kRadius);
  TEST_ASSERT_FALSE(border.active());
  for (int i = 0; i < 4; ++i) {
    TEST_ASSERT_TRUE(lv_obj_has_flag(border.strip(i), LV_OBJ_FLAG_HIDDEN));
    TEST_ASSERT_FALSE(lv_obj_has_flag(border.strip(i), LV_OBJ_FLAG_CLICKABLE));
    TEST_ASSERT_FALSE(lv_obj_has_flag(border.strip(i), LV_OBJ_FLAG_SCROLLABLE));
  }
  settle();
  // Hidden: the panel stays black at all four edges.
  TEST_ASSERT_EQUAL_UINT16(0, pixel(0, 0));
  TEST_ASSERT_EQUAL_UINT16(0, pixel(kWidth / 2, 1));
}

static void test_active_paints_all_four_edges_and_leaves_the_middle(void) {
  LVRobotEnabledBorder border(lv_layer_top(), kRadius);
  border.set_active(true, g_tick_ms);
  // Brightest point of the pulse, so the edge color is not near black.
  g_tick_ms += kPeriodMs / 2;
  border.poll(g_tick_ms);
  settle();

  TEST_ASSERT_TRUE(border.active());
  TEST_ASSERT_TRUE(border.opacity() > kMinOpacity);
  TEST_ASSERT_NOT_EQUAL_UINT16(0, pixel(kWidth / 2, 1));            // top
  TEST_ASSERT_NOT_EQUAL_UINT16(0, pixel(kWidth / 2, kHeight - 2));  // bottom
  TEST_ASSERT_NOT_EQUAL_UINT16(0, pixel(1, kHeight / 2));           // left
  TEST_ASSERT_NOT_EQUAL_UINT16(0, pixel(kWidth - 2, kHeight / 2));  // right
  // The corner follows the panel's rounded corner: the arc is painted on the curve, and the square
  // corner outside it is not.
  TEST_ASSERT_NOT_EQUAL_UINT16(0, pixel(10, 10));
  TEST_ASSERT_EQUAL_UINT16(0, pixel(1, 1));
  // Inside the frame nothing is drawn: the page stays readable.
  TEST_ASSERT_EQUAL_UINT16(0, pixel(kWidth / 2, kHeight / 2));
  TEST_ASSERT_EQUAL_UINT16(0, pixel(kThicknessPx + 2, kThicknessPx + 2));
}

static void test_it_pulses_while_active_and_never_goes_dark(void) {
  LVRobotEnabledBorder border(lv_layer_top(), kRadius);
  border.set_active(true, g_tick_ms);
  const uint32_t start = g_tick_ms;
  const uint8_t at_start = border.opacity();
  TEST_ASSERT_EQUAL_UINT8(kMinOpacity, at_start);

  uint8_t brightest = at_start;
  for (uint32_t t = 0; t <= kPeriodMs; t += 10) {
    border.poll(start + t);
    TEST_ASSERT_TRUE(border.opacity() >= kMinOpacity);
    if (border.opacity() > brightest) {
      brightest = border.opacity();
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(brightest > at_start, "the border must pulse, not hold still");
}

static void test_deactivating_hides_it_at_once_and_it_can_come_back(void) {
  LVRobotEnabledBorder border(lv_layer_top(), kRadius);
  border.set_active(true, g_tick_ms);
  g_tick_ms += kPeriodMs / 2;
  border.poll(g_tick_ms);
  settle();
  TEST_ASSERT_NOT_EQUAL_UINT16(0, pixel(kWidth / 2, 1));

  border.set_active(false, g_tick_ms);
  border.poll(g_tick_ms + 500);  // polling while inactive does nothing
  settle();
  TEST_ASSERT_FALSE(border.active());
  TEST_ASSERT_EQUAL_UINT16(0, pixel(kWidth / 2, 1));
  TEST_ASSERT_EQUAL_UINT16(0, pixel(1, kHeight / 2));

  border.set_active(true, g_tick_ms);
  TEST_ASSERT_EQUAL_UINT8(kMinOpacity, border.opacity());  // restarts at its dimmest
}

static void test_the_sides_run_the_whole_height_after_the_panel_turns(void) {
  LVRobotEnabledBorder border(lv_layer_top(), kRadius);
  border.set_active(true, g_tick_ms);
  lv_obj_update_layout(lv_layer_top());
  TEST_ASSERT_EQUAL_INT32(kHeight - 2 * kRadius, lv_obj_get_height(border.strip(2)));
  TEST_ASSERT_EQUAL_INT32(kWidth - 2 * kRadius, lv_obj_get_width(border.strip(0)));

  // Portrait: the display's width and height swap while the border is up.
  lv_display_set_resolution(g_display, kHeight, kWidth);
  lv_obj_update_layout(lv_layer_top());
  border.poll(g_tick_ms + 10);
  lv_obj_update_layout(lv_layer_top());
  TEST_ASSERT_EQUAL_INT32(kWidth - 2 * kRadius, lv_obj_get_height(border.strip(2)));
  TEST_ASSERT_EQUAL_INT32(kWidth - 2 * kRadius, lv_obj_get_height(border.strip(3)));
  TEST_ASSERT_EQUAL_INT32(kHeight - 2 * kRadius, lv_obj_get_width(border.strip(0)));
  // The right strip sits on the new right edge, the bottom strip on the new bottom edge.
  TEST_ASSERT_EQUAL_INT32(kHeight - lv_robot_enabled_border::kThicknessPx,
                          lv_obj_get_x(border.strip(3)));
  TEST_ASSERT_EQUAL_INT32(kWidth - lv_robot_enabled_border::kThicknessPx,
                          lv_obj_get_y(border.strip(1)));

  lv_display_set_resolution(g_display, kWidth, kHeight);
  lv_obj_update_layout(lv_layer_top());
}

static void test_it_follows_the_accent_color(void) {
  LVRobotEnabledBorder border(lv_layer_top(), kRadius);
  for (int i = 0; i < 4; ++i) {
    TEST_ASSERT_TRUE(lv_color_eq(lv_obj_get_style_bg_color(border.strip(i), LV_PART_MAIN),
                                 lv_theme_canary::accent()));
  }
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(kWidth, kHeight);
  g_framebuffer.assign(static_cast<size_t>(kWidth) * kHeight, 0);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_DIRECT);
  lv_display_set_flush_cb(g_display, flush_cb);

  UNITY_BEGIN();
  RUN_TEST(test_it_starts_hidden_and_never_takes_touch);
  RUN_TEST(test_active_paints_all_four_edges_and_leaves_the_middle);
  RUN_TEST(test_it_pulses_while_active_and_never_goes_dark);
  RUN_TEST(test_deactivating_hides_it_at_once_and_it_can_come_back);
  RUN_TEST(test_the_sides_run_the_whole_height_after_the_panel_turns);
  RUN_TEST(test_it_follows_the_accent_color);
  return UNITY_END();
}
