// LVChannelStatus against a REAL LVGL display: the fault word and one square per channel, each channel's
// state shown by its fill, independent of the fault word.

#include "widgets/lv_channel_status.h"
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
channel_status_t g_status;
bool g_have = true;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}
uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

bool provide(channel_status_t *out) {
  if (!g_have) {
    return false;
  }
  *out = g_status;
  return true;
}

void refresh(LVChannelStatus &widget) {
  g_tick_ms += 1000;
  widget.poll();
  lv_obj_update_layout(lv_screen_active());
  lv_refr_now(g_display);
}

lv_obj_t *fault_label(LVChannelStatus &w) {
  return lv_obj_get_child(lv_obj_get_child(w.object(), 0), 1);
}
lv_obj_t *led(LVChannelStatus &w, int32_t i) {
  return lv_obj_get_child(lv_obj_get_child(w.object(), 1), i);
}
bool shown(lv_obj_t *o) {
  return !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN);
}
lv_color_t fill_of(lv_obj_t *o) {
  return lv_obj_get_style_bg_color(o, LV_PART_MAIN);
}

void set(uint8_t fault, uint8_t count, std::initializer_list<uint8_t> states) {
  g_status = {};
  g_status.fault = fault;
  g_status.count = count;
  uint8_t i = 0;
  for (uint8_t s : states) {
    g_status.state[i++] = s;
  }
}

}  // namespace

void setUp(void) {
  lv_obj_clean(lv_screen_active());
  g_have = true;
}
void tearDown(void) {}

static void test_a_healthy_group_says_OK_and_draws_one_square_per_channel(void) {
  set(CHANNEL_FAULT_NONE, 4, {CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_ACTIVE, CHANNEL_IDLE});
  LVChannelStatus widget(lv_screen_active(), "USB", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("OK", lv_label_get_text(fault_label(widget)));
  for (int32_t i = 0; i < 4; ++i) {
    TEST_ASSERT_TRUE(shown(led(widget, i)));
  }
  for (int32_t i = 4; i < CHANNEL_STATUS_MAX; ++i) {
    TEST_ASSERT_FALSE(shown(led(widget, i)));
  }
}

static void test_a_group_without_fault_information_shows_no_fault_word(void) {
  set(CHANNEL_FAULT_NOT_REPORTED, 2, {CHANNEL_IDLE, CHANNEL_ACTIVE});
  LVChannelStatus widget(lv_screen_active(), "I2C", provide);
  refresh(widget);
  TEST_ASSERT_FALSE(shown(fault_label(widget)));
  TEST_ASSERT_TRUE(shown(led(widget, 0)));
  // A later reading with a fault brings the word back.
  set(CHANNEL_FAULT_NONE, 2, {CHANNEL_IDLE, CHANNEL_ACTIVE});
  refresh(widget);
  TEST_ASSERT_TRUE(shown(fault_label(widget)));
}

static void test_a_fault_is_text_in_the_danger_color(void) {
  set(CHANNEL_FAULT_PRESENT, 2, {CHANNEL_ACTIVE, CHANNEL_IDLE});
  LVChannelStatus widget(lv_screen_active(), "I2C", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("FAULT", lv_label_get_text(fault_label(widget)));
  TEST_ASSERT_TRUE(lv_color_eq(lv_obj_get_style_text_color(fault_label(widget), LV_PART_MAIN),
                               lv_theme_canary::danger()));
}

static void test_a_fault_that_clears_goes_back_to_OK_not_stuck_red(void) {
  set(CHANNEL_FAULT_PRESENT, 1, {CHANNEL_IDLE});
  LVChannelStatus widget(lv_screen_active(), "IO", provide);
  refresh(widget);
  set(CHANNEL_FAULT_NONE, 1, {CHANNEL_IDLE});
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("OK", lv_label_get_text(fault_label(widget)));
  TEST_ASSERT_FALSE(lv_color_eq(lv_obj_get_style_text_color(fault_label(widget), LV_PART_MAIN),
                                lv_theme_canary::danger()));
}

static void test_squares_are_green_when_active_and_gray_when_idle_or_not_read(void) {
  set(CHANNEL_FAULT_NONE, 3, {CHANNEL_UNKNOWN, CHANNEL_IDLE, CHANNEL_ACTIVE});
  LVChannelStatus widget(lv_screen_active(), "IO", provide);
  refresh(widget);
  TEST_ASSERT_TRUE(lv_color_eq(fill_of(led(widget, 0)), lv_theme_canary::divider()));
  TEST_ASSERT_TRUE(lv_color_eq(fill_of(led(widget, 1)), lv_theme_canary::divider()));
  TEST_ASSERT_TRUE(lv_color_eq(fill_of(led(widget, 2)), lv_theme_canary::accent()));
}

static void test_a_group_fault_is_the_word_only_the_squares_keep_their_own_state(void) {
  set(CHANNEL_FAULT_PRESENT, 3, {CHANNEL_UNKNOWN, CHANNEL_IDLE, CHANNEL_ACTIVE});
  LVChannelStatus widget(lv_screen_active(), "IO", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("FAULT", lv_label_get_text(fault_label(widget)));
  TEST_ASSERT_TRUE(lv_color_eq(fill_of(led(widget, 0)), lv_theme_canary::divider()));
  TEST_ASSERT_TRUE(lv_color_eq(fill_of(led(widget, 1)), lv_theme_canary::divider()));
  TEST_ASSERT_TRUE(lv_color_eq(fill_of(led(widget, 2)), lv_theme_canary::accent()));
}

static void test_a_channel_changing_state_repaints_its_square(void) {
  set(CHANNEL_FAULT_NONE, 2, {CHANNEL_IDLE, CHANNEL_IDLE});
  LVChannelStatus widget(lv_screen_active(), "IO", provide);
  refresh(widget);
  const lv_color_t before = fill_of(led(widget, 1));
  set(CHANNEL_FAULT_NONE, 2, {CHANNEL_IDLE, CHANNEL_ACTIVE});
  refresh(widget);
  TEST_ASSERT_FALSE(lv_color_eq(before, fill_of(led(widget, 1))));
  TEST_ASSERT_TRUE(lv_color_eq(fill_of(led(widget, 1)), lv_theme_canary::accent()));
}

static void test_no_reading_shows_pending_dashes_and_no_squares_lit(void) {
  g_have = false;
  LVChannelStatus widget(lv_screen_active(), "USB", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("--", lv_label_get_text(fault_label(widget)));
  for (int32_t i = 0; i < CHANNEL_STATUS_MAX; ++i) {
    TEST_ASSERT_FALSE(shown(led(widget, i)));
  }
}

static void test_a_group_with_more_channels_than_the_widget_holds_is_clamped(void) {
  set(CHANNEL_FAULT_NONE, 200, {});
  LVChannelStatus widget(lv_screen_active(), "X", provide);
  refresh(widget);
  for (int32_t i = 0; i < CHANNEL_STATUS_MAX; ++i) {
    TEST_ASSERT_TRUE(shown(led(widget, i)));
  }
}

static void test_the_squares_fit_inside_the_card_in_a_one_row_cell(void) {
  set(CHANNEL_FAULT_NONE, 6,
      {CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_IDLE});
  LVChannelStatus widget(lv_screen_active(), "IO", provide);
  lv_obj_set_size(widget.object(), 228, 56);
  refresh(widget);
  lv_area_t card;
  lv_obj_get_coords(widget.object(), &card);
  for (int32_t i = 0; i < 6; ++i) {
    lv_area_t a;
    lv_obj_get_coords(led(widget, i), &a);
    TEST_ASSERT_TRUE(a.x1 >= card.x1 && a.x2 <= card.x2 && a.y1 >= card.y1 && a.y2 <= card.y2);
  }
}

static void test_the_widget_follows_a_resize_without_being_rebuilt(void) {
  set(CHANNEL_FAULT_NONE, 4, {CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_IDLE});
  LVChannelStatus widget(lv_screen_active(), "USB", provide);
  lv_obj_set_size(widget.object(), 228, 56);
  refresh(widget);
  const int32_t wide = lv_obj_get_width(led(widget, 0));
  lv_obj_set_size(widget.object(), 70, 120);
  refresh(widget);
  TEST_ASSERT_TRUE(lv_obj_get_width(led(widget, 0)) < wide);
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
  RUN_TEST(test_a_healthy_group_says_OK_and_draws_one_square_per_channel);
  RUN_TEST(test_a_group_without_fault_information_shows_no_fault_word);
  RUN_TEST(test_a_fault_is_text_in_the_danger_color);
  RUN_TEST(test_a_fault_that_clears_goes_back_to_OK_not_stuck_red);
  RUN_TEST(test_squares_are_green_when_active_and_gray_when_idle_or_not_read);
  RUN_TEST(test_a_group_fault_is_the_word_only_the_squares_keep_their_own_state);
  RUN_TEST(test_a_channel_changing_state_repaints_its_square);
  RUN_TEST(test_no_reading_shows_pending_dashes_and_no_squares_lit);
  RUN_TEST(test_a_group_with_more_channels_than_the_widget_holds_is_clamped);
  RUN_TEST(test_the_squares_fit_inside_the_card_in_a_one_row_cell);
  RUN_TEST(test_the_widget_follows_a_resize_without_being_rebuilt);
  return UNITY_END();
}
