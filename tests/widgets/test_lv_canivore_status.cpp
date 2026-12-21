// LVCanivoreStatus against a REAL LVGL display: what the CANivore card shows for its bus's health. A fault
// must say so in text ("ERR") as well as color, an idle bus reads 0.0% in the gray of "not in use", and a
// card too small for text shows one LED instead.
//
// BEHAVIOR: SYSDIAG-009 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_canivore_status.h"
#include "widgets/lv_theme_canary.h"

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

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;
canivore_status_t g_status;
bool g_have = true;
char g_asked_for[64];

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}
uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

bool provide(const char *name, canivore_status_t *out) {
  std::snprintf(g_asked_for, sizeof(g_asked_for), "%s", name);
  if (!g_have) {
    return false;
  }
  *out = g_status;
  return true;
}

void set_status(uint8_t health, bool util_known, uint16_t util, uint16_t fps) {
  g_status = {};
  g_status.health = health;
  g_status.utilization_known = util_known;
  g_status.utilization_hundredths_percent = util;
  g_status.fps_known = util_known;
  g_status.frames_per_second = fps;
}

// Poll past the widget's rate limit so a changed status is picked up.
void refresh(LVCanivoreStatus &widget) {
  g_tick_ms += 1000;
  widget.poll();
  lv_obj_update_layout(lv_screen_active());
  lv_refr_now(g_display);
}

// The card is: the title, the reading, the frame rate, then (once a small card needs it) the LED.
lv_obj_t *title_label(LVCanivoreStatus &w) {
  return lv_obj_get_child(w.object(), 0);
}
lv_obj_t *value_label(LVCanivoreStatus &w) {
  return lv_obj_get_child(w.object(), 1);
}
lv_obj_t *status_label(LVCanivoreStatus &w) {
  return lv_obj_get_child(w.object(), 2);
}
lv_obj_t *led(LVCanivoreStatus &w) {
  return lv_obj_get_child(w.object(), 3);
}

bool value_is_color(LVCanivoreStatus &w, lv_color_t color) {
  return lv_color_eq(lv_obj_get_style_text_color(value_label(w), LV_PART_MAIN), color);
}

bool hidden(lv_obj_t *obj) {
  return lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

}  // namespace

void setUp(void) {
  lv_obj_clean(lv_screen_active());
  set_status(CAN_BUS_HEALTHY, true, 210, 288);
  g_have = true;
  g_asked_for[0] = '\0';
}

void tearDown(void) {}

static void test_it_shows_the_name_the_utilization_and_the_frame_rate(void) {
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("canfd", lv_label_get_text(title_label(widget)));
  TEST_ASSERT_EQUAL_STRING("2.1%", lv_label_get_text(value_label(widget)));
  TEST_ASSERT_EQUAL_STRING("288 fps", lv_label_get_text(status_label(widget)));
  TEST_ASSERT_TRUE(value_is_color(widget, lv_theme_canary::accent()));  // carrying traffic: green
}

static void test_the_provider_is_asked_for_the_configured_name(void) {
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  TEST_ASSERT_EQUAL_STRING("canfd", g_asked_for);
}

static void test_an_unhealthy_bus_says_ERR_in_the_danger_color(void) {
  set_status(CAN_BUS_UNHEALTHY, true, 210, 288);
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("ERR", lv_label_get_text(value_label(widget)));
  TEST_ASSERT_TRUE(value_is_color(widget, lv_theme_canary::danger()));
}

static void test_an_idle_bus_reads_zero_in_the_not_in_use_gray(void) {
  set_status(CAN_BUS_HEALTHY, true, 0, 0);
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("0.0%", lv_label_get_text(value_label(widget)));
  TEST_ASSERT_EQUAL_STRING("0 fps", lv_label_get_text(status_label(widget)));
  TEST_ASSERT_TRUE(value_is_color(widget, lv_theme_canary::pending()));
}

static void test_a_saturated_bus_reads_100_percent(void) {
  set_status(CAN_BUS_HEALTHY, true, 10000, 9000);
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("100%", lv_label_get_text(value_label(widget)));
}

static void test_a_hub_with_nothing_yet_is_unknown_not_an_error(void) {
  g_have = false;
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("--", lv_label_get_text(value_label(widget)));
  TEST_ASSERT_EQUAL_STRING("--", lv_label_get_text(status_label(widget)));
  TEST_ASSERT_TRUE(value_is_color(widget, lv_theme_canary::pending()));
}

static void test_a_first_update_without_a_rate_is_unknown_but_healthy(void) {
  set_status(CAN_BUS_HEALTHY, false, 0, 0);
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("--", lv_label_get_text(value_label(widget)));
}

static void test_it_recovers_from_a_fault_and_back_repeatedly(void) {
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  for (int i = 0; i < 20; ++i) {
    set_status(CAN_BUS_UNHEALTHY, true, 100, 10);
    refresh(widget);
    TEST_ASSERT_EQUAL_STRING("ERR", lv_label_get_text(value_label(widget)));
    set_status(CAN_BUS_HEALTHY, true, 100, 10);
    refresh(widget);
    TEST_ASSERT_EQUAL_STRING("1.0%", lv_label_get_text(value_label(widget)));
    TEST_ASSERT_TRUE(value_is_color(widget, lv_theme_canary::accent()));
  }
}

static void test_a_fault_is_text_not_a_colored_block(void) {
  set_status(CAN_BUS_UNHEALTHY, false, 0, 0);
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  refresh(widget);
  lv_obj_t *label = value_label(widget);
  TEST_ASSERT_EQUAL_UINT8(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(label, LV_PART_MAIN));
  TEST_ASSERT_TRUE(std::strlen(lv_label_get_text(label)) > 0);
}

static void test_a_long_name_stays_on_one_line_within_the_card(void) {
  LVCanivoreStatus widget(lv_screen_active(), "A very long CANbus name for a tiny card", provide);
  lv_obj_set_size(widget.object(), 120, 100);
  refresh(widget);
  lv_obj_t *title = title_label(widget);
  TEST_ASSERT_TRUE(lv_obj_get_height(title) <=
                   lv_font_get_line_height(lv_obj_get_style_text_font(title, LV_PART_MAIN)));
  TEST_ASSERT_TRUE(lv_obj_get_width(title) <= 120);
}

static void test_a_wide_card_shows_all_three_lines(void) {
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  lv_obj_set_size(widget.object(), 180, 100);
  refresh(widget);
  TEST_ASSERT_FALSE(hidden(title_label(widget)));
  TEST_ASSERT_FALSE(hidden(value_label(widget)));
  TEST_ASSERT_FALSE(hidden(status_label(widget)));
}

static void test_a_tiny_card_shows_a_single_led_and_no_text(void) {
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  lv_obj_set_size(widget.object(), 26, 26);
  refresh(widget);
  TEST_ASSERT_TRUE(hidden(title_label(widget)));
  TEST_ASSERT_TRUE(hidden(value_label(widget)));
  TEST_ASSERT_TRUE(hidden(status_label(widget)));
  TEST_ASSERT_FALSE(hidden(led(widget)));
  TEST_ASSERT_TRUE(lv_obj_get_width(led(widget)) <= 26);
}

static void test_the_led_follows_the_health(void) {
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  lv_obj_set_size(widget.object(), 26, 26);
  refresh(widget);
  const lv_color_t in_use = lv_obj_get_style_bg_color(led(widget), LV_PART_MAIN);
  set_status(CAN_BUS_UNHEALTHY, true, 210, 288);
  refresh(widget);
  const lv_color_t faulted = lv_obj_get_style_bg_color(led(widget), LV_PART_MAIN);
  TEST_ASSERT_FALSE(lv_color_eq(in_use, faulted));
  TEST_ASSERT_TRUE(lv_color_eq(faulted, lv_theme_canary::danger()));
  set_status(CAN_BUS_HEALTHY, true, 0, 0);
  refresh(widget);
  const lv_color_t idle = lv_obj_get_style_bg_color(led(widget), LV_PART_MAIN);
  TEST_ASSERT_FALSE(lv_color_eq(idle, in_use));
  TEST_ASSERT_FALSE(lv_color_eq(idle, faulted));
}

static void test_a_card_that_grows_back_returns_to_text(void) {
  LVCanivoreStatus widget(lv_screen_active(), "canfd", provide);
  lv_obj_set_size(widget.object(), 26, 26);
  refresh(widget);
  lv_obj_set_size(widget.object(), 180, 100);
  refresh(widget);
  TEST_ASSERT_FALSE(hidden(value_label(widget)));
  TEST_ASSERT_TRUE(hidden(led(widget)));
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
  RUN_TEST(test_it_shows_the_name_the_utilization_and_the_frame_rate);
  RUN_TEST(test_the_provider_is_asked_for_the_configured_name);
  RUN_TEST(test_an_unhealthy_bus_says_ERR_in_the_danger_color);
  RUN_TEST(test_an_idle_bus_reads_zero_in_the_not_in_use_gray);
  RUN_TEST(test_a_saturated_bus_reads_100_percent);
  RUN_TEST(test_a_hub_with_nothing_yet_is_unknown_not_an_error);
  RUN_TEST(test_a_first_update_without_a_rate_is_unknown_but_healthy);
  RUN_TEST(test_it_recovers_from_a_fault_and_back_repeatedly);
  RUN_TEST(test_a_fault_is_text_not_a_colored_block);
  RUN_TEST(test_a_long_name_stays_on_one_line_within_the_card);
  RUN_TEST(test_a_wide_card_shows_all_three_lines);
  RUN_TEST(test_a_tiny_card_shows_a_single_led_and_no_text);
  RUN_TEST(test_the_led_follows_the_health);
  RUN_TEST(test_a_card_that_grows_back_returns_to_text);
  return UNITY_END();
}
