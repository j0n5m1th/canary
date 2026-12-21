// LVAlertsList against a REAL LVGL display and a local row provider:
// an unchanged alert set must not cause any LVGL invalidation on poll -- re-setting every visible
// row's key label and color every 200ms would force a redraw of the whole list
// for data that almost never changes -- while real changes (new text, a
// different level, a different alert in a slot) must still reach the screen.
// The provider hands over the same plain LVAlertsListRow values the board gets
// from src/alerts/alerts_providers.cpp (whose own mapping from the real table
// is covered by test_alerts_providers.cpp).
//
// Invalidations are counted through LV_EVENT_INVALIDATE_AREA, which LVGL
// sends to the display for every area invalidated (public API, no LVGL
// internals involved).
//
// BEHAVIOR: ALERT-003 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "widgets/lv_alerts_list.h"
#include "widgets/lv_theme_canary.h"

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
int g_invalidations = 0;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

void count_invalidation(lv_event_t *) {
  ++g_invalidations;
}

// The rows the widget shows, most severe first -- the order the table's own
// selection gives on the board. Slot-numbered like the old table's wire
// indices, so a test can change one row in place between polls.
constexpr size_t kMaxTestRows = 12;  // the widget's kMaxRows
LVAlertsListRow g_rows[kMaxTestRows];
size_t g_row_count = 0;

size_t provide_rows(LVAlertsListRow *out, size_t max) {
  const size_t n = g_row_count < max ? g_row_count : max;
  for (size_t i = 0; i < n; ++i) {
    out[i] = g_rows[i];
  }
  return n;
}

void set_alert(size_t slot, LVAlertsListLevel level, const char *id, const char *text) {
  g_rows[slot] = LVAlertsListRow{level, id, text};
  if (slot + 1 > g_row_count) {
    g_row_count = slot + 1;
  }
}

// Render everything pending so the next measurement starts from a clean,
// fully laid-out screen.
void settle() {
  g_tick_ms += 100;
  lv_refr_now(g_display);
  g_invalidations = 0;
}

// One poll plus the layout/refresh pass it may trigger, returning how many
// areas LVGL invalidated because of it.
int invalidations_from_poll(LVAlertsList &view) {
  g_invalidations = 0;
  view.poll();
  g_tick_ms += 100;
  lv_refr_now(g_display);
  return g_invalidations;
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

}  // namespace

void setUp(void) {
  g_row_count = 0;
  lv_obj_clean(lv_screen_active());
  settle();
}

void tearDown(void) {}

static void test_unchanged_alerts_cause_no_invalidation(void) {
  set_alert(0, LVAlertsListLevel::kHigh, "info", "All good");
  set_alert(1, LVAlertsListLevel::kMedium, "battery", "Battery low");
  set_alert(2, LVAlertsListLevel::kLow, "pigeon", "Pigeon disconnected");

  LVAlertsList view(lv_screen_active(), &provide_rows, 0);  // no rate limit: every poll runs
  view.poll();
  settle();

  for (int i = 0; i < 5; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, invalidations_from_poll(view),
                                  "poll with unchanged alerts invalidated the screen");
  }
}

static void test_changed_text_still_updates(void) {
  set_alert(0, LVAlertsListLevel::kLow, "pigeon", "Pigeon disconnected");
  LVAlertsList view(lv_screen_active(), &provide_rows, 0);
  view.poll();
  settle();

  set_alert(0, LVAlertsListLevel::kLow, "pigeon", "Pigeon reconnected");
  TEST_ASSERT_TRUE(invalidations_from_poll(view) > 0);
  TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "Pigeon reconnected"));
  TEST_ASSERT_NULL(find_label(lv_screen_active(), "Pigeon disconnected"));
}

static void test_changed_level_updates_key_text_and_color(void) {
  set_alert(0, LVAlertsListLevel::kMedium, "battery", "Battery low");
  LVAlertsList view(lv_screen_active(), &provide_rows, 0);
  view.poll();
  settle();
  lv_obj_t *const key = find_label(lv_screen_active(), "[MED] battery");
  TEST_ASSERT_NOT_NULL(key);
  TEST_ASSERT_TRUE(
      lv_color_eq(lv_theme_canary::warning(), lv_obj_get_style_text_color(key, LV_PART_MAIN)));

  set_alert(0, LVAlertsListLevel::kHigh, "battery", "Battery low");  // escalated to HIGH
  TEST_ASSERT_TRUE(invalidations_from_poll(view) > 0);
  TEST_ASSERT_NULL_MESSAGE(find_label(lv_screen_active(), "[MED] battery"),
                           "old level still shown");
  TEST_ASSERT_TRUE_MESSAGE(find_label(lv_screen_active(), "[HIGH] battery") == key,
                           "same row's key label should now read HIGH");
  TEST_ASSERT_TRUE_MESSAGE(
      lv_color_eq(lv_theme_canary::danger(), lv_obj_get_style_text_color(key, LV_PART_MAIN)),
      "key color didn't follow the new level");
}

// A row slot reused for a different alert (the active set changed) must
// show the new alert's key, not keep the old one.
static void test_row_slot_reused_for_different_alert_updates_key(void) {
  set_alert(0, LVAlertsListLevel::kLow, "first", "First");
  LVAlertsList view(lv_screen_active(), &provide_rows, 0);
  view.poll();
  settle();

  // "first" goes inactive and "second" arrives: the provider hands the one
  // remaining active alert to slot 0, where "first" was shown.
  set_alert(0, LVAlertsListLevel::kLow, "second", "Second");
  g_row_count = 1;
  invalidations_from_poll(view);
  TEST_ASSERT_NOT_NULL(find_label(lv_screen_active(), "Second"));
  TEST_ASSERT_NULL(find_label(lv_screen_active(), "First"));
}

// The list's poll scratch and row key labels live in the object, so the object must come from LVGL's pool and
// give it all back: the C heap is the SRAM headroom.
static void test_list_object_is_made_from_the_lvgl_pool_and_freed_back(void) {
  lv_mem_monitor_t before;
  lv_mem_monitor(&before);

  LVAlertsList *view = new (kNoThrow) LVAlertsList(lv_screen_active(), &provide_rows, 0);
  TEST_ASSERT_NOT_NULL(view);
  lv_mem_monitor_t during;
  lv_mem_monitor(&during);
  TEST_ASSERT_TRUE_MESSAGE(before.free_size - during.free_size >= sizeof(LVAlertsList),
                           "the alerts list object did not come from the LVGL pool");

  delete view;
  lv_obj_clean(lv_screen_active());
  settle();
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_EQUAL_UINT32(before.free_size, after.free_size);
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(kWidth, kHeight);
  g_framebuffer.assign(static_cast<size_t>(kWidth) * kHeight, 0);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);  // FULL mode never sends
                                                           // LV_EVENT_INVALIDATE_AREA
  lv_display_set_flush_cb(g_display, flush_cb);
  lv_display_add_event_cb(g_display, count_invalidation, LV_EVENT_INVALIDATE_AREA, nullptr);

  UNITY_BEGIN();
  RUN_TEST(test_unchanged_alerts_cause_no_invalidation);
  RUN_TEST(test_changed_text_still_updates);
  RUN_TEST(test_changed_level_updates_key_text_and_color);
  RUN_TEST(test_row_slot_reused_for_different_alert_updates_key);
  RUN_TEST(test_list_object_is_made_from_the_lvgl_pool_and_freed_back);
  return UNITY_END();
}
