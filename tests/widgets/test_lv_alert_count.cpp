// LVAlertCount (the Pre-Match page's tappable "Alert Count" card) against a REAL
// LVGL display and a plain count provider: the card shows how many alerts are
// active (not how many exist), follows the provider when it changes, and a tap
// calls the page manager's callback exactly once. The provider here is what the
// board gets from src/alerts/alerts_providers.cpp (whose own counting of the
// real table is covered by test_alerts_providers.cpp).
//
// BEHAVIOR: PAGE-042 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "widgets/lv_alert_count.h"

#include <cstdint>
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
uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}
void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

int g_taps = 0;
void on_tap() {
  ++g_taps;
}

size_t g_active_count = 0;
size_t provide_count() {
  return g_active_count;
}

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

void poll_now(LVAlertCount &card) {
  g_tick_ms += 1000;  // past the polled key/value's rate limit
  card.poll();
  lv_refr_now(g_display);
}

}  // namespace

void setUp(void) {
  g_active_count = 0;
  lv_obj_clean(lv_screen_active());
  g_taps = 0;
}

void tearDown(void) {}

static void test_provider_formats_the_active_count(void) {
  LVAlertCount card(lv_screen_active(), "Alert Count", on_tap, &provide_count, 0);
  (void)card;  // constructing it is what hands provide() its data source
  char text[16];
  TEST_ASSERT_TRUE(LVAlertCount::provide(text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("0", text);
  g_active_count = 2;
  TEST_ASSERT_TRUE(LVAlertCount::provide(text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("2", text);
}

static void test_card_shows_the_count_and_follows_changes(void) {
  LVAlertCount card(lv_screen_active(), "Alert Count", on_tap, &provide_count,
                    0);  // no rate limit
  poll_now(card);
  TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "Alert Count"));
  TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "0"));

  g_active_count = 2;
  poll_now(card);
  TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "2"));
  TEST_ASSERT_NULL(find_label(lv_screen_active(), "0"));

  g_active_count = 1;
  poll_now(card);
  TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "1"));
}

static void test_a_tap_calls_back_once(void) {
  LVAlertCount card(lv_screen_active(), "Alert Count", on_tap, &provide_count);
  TEST_ASSERT_TRUE(lv_obj_has_flag(card.object(), LV_OBJ_FLAG_CLICKABLE));
  lv_obj_send_event(card.object(), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_INT(1, g_taps);
  lv_obj_send_event(card.object(), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_INT(2, g_taps);
}

static void test_a_missing_callback_is_a_no_op(void) {
  LVAlertCount card(lv_screen_active(), "Alert Count", nullptr, &provide_count);
  lv_obj_send_event(card.object(), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_INT(0, g_taps);
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(kWidth, kHeight);
  g_framebuffer.assign(static_cast<size_t>(kWidth) * kHeight, 0);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(g_display, flush_cb);

  UNITY_BEGIN();
  RUN_TEST(test_provider_formats_the_active_count);
  RUN_TEST(test_card_shows_the_count_and_follows_changes);
  RUN_TEST(test_a_tap_calls_back_once);
  RUN_TEST(test_a_missing_callback_is_a_no_op);
  return UNITY_END();
}
