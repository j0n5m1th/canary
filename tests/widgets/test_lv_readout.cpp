// LVReadout against a REAL LVGL display: the card draws its own text, so these tests render it and look at
// the pixels (each value in its level's color), and at the geometry it reports.

#include "widgets/lv_readout.h"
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
readout_t g_readout;
bool g_have = true;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}
uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

bool provide(readout_t *out) {
  if (!g_have) {
    return false;
  }
  *out = g_readout;
  return true;
}

void refresh(LVReadout &widget) {
  g_tick_ms += 1000;
  widget.poll();
  lv_obj_update_layout(lv_screen_active());
  lv_refr_now(g_display);
}

struct Spec {
  const char *label;
  const char *value;
  uint8_t level;
};

void set(std::initializer_list<Spec> rows) {
  g_readout = {};
  for (const Spec &s : rows) {
    readout_row_t &r = g_readout.row[g_readout.count++];
    std::strncpy(r.label, s.label, sizeof(r.label) - 1);
    std::strncpy(r.value, s.value, sizeof(r.value) - 1);
    r.level = s.level;
  }
}

// A card of this size at the screen's origin, refreshed once.
struct Card {
  LVReadout widget;
  Card(const char *title, int32_t w, int32_t h) : widget(lv_screen_active(), title, provide) {
    lv_obj_set_pos(widget.object(), 0, 0);
    lv_obj_set_size(widget.object(), w, h);
    refresh(widget);
  }
};

// How many pixels of `color` the framebuffer holds in x in [x1, x2], y in [y1, y2].
int32_t pixels_of(lv_color_t color, int32_t x1, int32_t x2, int32_t y1, int32_t y2) {
  const uint16_t want = lv_color_to_u16(color);
  int32_t n = 0;
  for (int32_t y = y1; y <= y2; ++y) {
    for (int32_t x = x1; x <= x2; ++x) {
      n += g_framebuffer[static_cast<size_t>(y) * kWidth + static_cast<size_t>(x)] == want ? 1 : 0;
    }
  }
  return n;
}

// The value half of row i (the right 60% of it: the label sits in the left part).
int32_t value_pixels(LVReadout &w, size_t i, lv_color_t color) {
  lv_area_t row;
  TEST_ASSERT_TRUE(w.row_area(i, &row));
  const int32_t x1 = row.x1 + (row.x2 - row.x1) * 4 / 10;
  return pixels_of(color, x1, row.x2, row.y1, row.y2);
}

}  // namespace

void setUp(void) {
  lv_obj_clean(lv_screen_active());
  g_have = true;
}
void tearDown(void) {}

static void test_each_reading_is_a_row_and_the_card_holds_what_it_was_given(void) {
  set({{"Pitch", "-0.7 deg", READOUT_NORMAL}, {"Roll", "0.5 deg", READOUT_NORMAL}});
  Card card("IMU", 228, 140);
  const readout_t &r = card.widget.reading();
  TEST_ASSERT_EQUAL_UINT8(2, r.count);
  TEST_ASSERT_EQUAL_STRING("Pitch", r.row[0].label);
  TEST_ASSERT_EQUAL_STRING("-0.7 deg", r.row[0].value);
  TEST_ASSERT_EQUAL_STRING("0.5 deg", r.row[1].value);
  TEST_ASSERT_EQUAL_size_t(2, card.widget.plan().visible_rows);
  TEST_ASSERT_TRUE(card.widget.title_shown());
  lv_area_t area;
  TEST_ASSERT_TRUE(card.widget.row_area(1, &area));
  TEST_ASSERT_FALSE(card.widget.row_area(2, &area));  // only two rows exist
}

static void test_a_card_with_no_label_has_no_title(void) {
  set({{"S0", "0 fps", READOUT_PENDING}});
  Card card("", 228, 140);
  TEST_ASSERT_FALSE(card.widget.title_shown());
}

static void test_a_values_color_follows_its_level(void) {
  set({{"A", "11", READOUT_NORMAL},
       {"B", "22", READOUT_GOOD},
       {"C", "33", READOUT_WARN},
       {"D", "44", READOUT_FAULT},
       {"E", "55", READOUT_PENDING}});
  Card card("Faults", 228, 280);
  TEST_ASSERT_TRUE(value_pixels(card.widget, 0, lv_theme_canary::text_primary()) > 0);
  TEST_ASSERT_TRUE(value_pixels(card.widget, 1, lv_theme_canary::accent()) > 0);
  TEST_ASSERT_TRUE(value_pixels(card.widget, 2, lv_theme_canary::warning()) > 0);
  TEST_ASSERT_TRUE(value_pixels(card.widget, 3, lv_theme_canary::danger()) > 0);
  TEST_ASSERT_TRUE(value_pixels(card.widget, 4, lv_theme_canary::text_secondary()) > 0);
  // and not another level's color
  TEST_ASSERT_EQUAL_INT32(0, value_pixels(card.widget, 3, lv_theme_canary::warning()));
  TEST_ASSERT_EQUAL_INT32(0, value_pixels(card.widget, 2, lv_theme_canary::danger()));
  TEST_ASSERT_EQUAL_INT32(0, value_pixels(card.widget, 1, lv_theme_canary::danger()));
}

static void test_a_level_that_clears_goes_back_to_the_plain_color_not_stuck(void) {
  set({{"Display", "99", READOUT_FAULT}});
  Card card("Faults", 228, 140);
  TEST_ASSERT_TRUE(value_pixels(card.widget, 0, lv_theme_canary::danger()) > 0);
  set({{"Display", "99", READOUT_NORMAL}});
  refresh(card.widget);
  TEST_ASSERT_EQUAL_INT32(0, value_pixels(card.widget, 0, lv_theme_canary::danger()));
  TEST_ASSERT_TRUE(value_pixels(card.widget, 0, lv_theme_canary::text_primary()) > 0);
  set({{"Display", "99", READOUT_WARN}});
  refresh(card.widget);
  TEST_ASSERT_TRUE(value_pixels(card.widget, 0, lv_theme_canary::warning()) > 0);
  TEST_ASSERT_EQUAL_INT32(0, value_pixels(card.widget, 0, lv_theme_canary::text_primary()));
}

static void test_a_changing_value_is_repainted(void) {
  set({{"RX rate", "9 kbps", READOUT_NORMAL}});
  Card card("WiFi", 228, 140);
  lv_area_t row;
  TEST_ASSERT_TRUE(card.widget.row_area(0, &row));
  const int32_t before = pixels_of(lv_theme_canary::text_primary(), row.x1, row.x2, row.y1, row.y2);
  set({{"RX rate", "1.27 Mbps", READOUT_NORMAL}});
  refresh(card.widget);
  const int32_t after = pixels_of(lv_theme_canary::text_primary(), row.x1, row.x2, row.y1, row.y2);
  TEST_ASSERT_TRUE(after > before);  // a longer value covers more pixels
  TEST_ASSERT_EQUAL_STRING("1.27 Mbps", card.widget.reading().row[0].value);
}

static void test_no_reading_shows_dashes_and_no_rows(void) {
  g_have = false;
  Card card("IMU", 228, 140);
  TEST_ASSERT_EQUAL_UINT8(0, card.widget.reading().count);
  lv_area_t row;
  TEST_ASSERT_FALSE(card.widget.row_area(0, &row));
  // The dashes are drawn in the pending color, in the middle of the card.
  TEST_ASSERT_TRUE(pixels_of(lv_theme_canary::text_secondary(), 60, 168, 40, 100) > 0);
}

static void test_a_reading_arriving_later_replaces_the_dashes(void) {
  g_have = false;
  Card card("IMU", 228, 140);
  g_have = true;
  set({{"Pitch", "1.0 deg", READOUT_GOOD}});
  refresh(card.widget);
  TEST_ASSERT_EQUAL_UINT8(1, card.widget.reading().count);
  TEST_ASSERT_TRUE(value_pixels(card.widget, 0, lv_theme_canary::accent()) > 0);
  // And losing it again goes back to the dashes.
  g_have = false;
  refresh(card.widget);
  TEST_ASSERT_EQUAL_UINT8(0, card.widget.reading().count);
  lv_area_t row;
  TEST_ASSERT_FALSE(card.widget.row_area(0, &row));
}

static void test_fewer_rows_stop_being_drawn(void) {
  set({{"A", "1", READOUT_FAULT}, {"B", "2", READOUT_FAULT}, {"C", "3", READOUT_FAULT}});
  Card card("X", 228, 280);
  lv_area_t third;
  TEST_ASSERT_TRUE(card.widget.row_area(2, &third));
  TEST_ASSERT_TRUE(pixels_of(lv_theme_canary::danger(), third.x1, third.x2, third.y1, third.y2) >
                   0);
  set({{"A", "1", READOUT_FAULT}});
  refresh(card.widget);
  TEST_ASSERT_EQUAL_UINT8(1, card.widget.reading().count);
  TEST_ASSERT_EQUAL_INT32(
      0, pixels_of(lv_theme_canary::danger(), 0, kWidth - 1, third.y1 + 2, third.y2));
}

static void test_a_provider_with_more_rows_than_the_widget_holds_is_clamped(void) {
  g_readout = {};
  g_readout.count = 200;
  for (uint8_t i = 0; i < READOUT_MAX_ROWS; ++i) {
    std::strcpy(g_readout.row[i].label, "r");
    std::strcpy(g_readout.row[i].value, "v");
  }
  Card card("X", 456, 280);
  TEST_ASSERT_EQUAL_UINT8(READOUT_MAX_ROWS, card.widget.reading().count);
  TEST_ASSERT_EQUAL_size_t(READOUT_MAX_ROWS, card.widget.plan().visible_rows);
}

// BEHAVIOR: PAGE-054
static void test_a_short_card_shows_only_the_rows_that_fit(void) {
  set({{"A", "1", READOUT_NORMAL},
       {"B", "2", READOUT_NORMAL},
       {"C", "3", READOUT_NORMAL},
       {"D", "4", READOUT_NORMAL},
       {"E", "5", READOUT_NORMAL},
       {"F", "6", READOUT_NORMAL}});
  Card card("X", 228, 70);
  const size_t visible = card.widget.plan().visible_rows;
  TEST_ASSERT_TRUE(visible < 6);
  TEST_ASSERT_TRUE(visible >= 1);
  TEST_ASSERT_FALSE(card.widget.title_shown());
  // Every row it does show sits inside the card, one under the other without overlap.
  lv_area_t card_area, previous{};
  lv_obj_get_coords(card.widget.object(), &card_area);
  for (size_t i = 0; i < visible; ++i) {
    lv_area_t a;
    TEST_ASSERT_TRUE(card.widget.row_area(i, &a));
    TEST_ASSERT_TRUE(a.y1 >= card_area.y1 && a.y2 <= card_area.y2);
    if (i > 0) {
      TEST_ASSERT_TRUE(a.y1 > previous.y2);
    }
    previous = a;
  }
  lv_area_t beyond;
  TEST_ASSERT_FALSE(card.widget.row_area(visible, &beyond));
}

// BEHAVIOR: PAGE-054
static void test_the_card_follows_a_resize_without_being_rebuilt(void) {
  set({{"A", "1", READOUT_NORMAL},
       {"B", "2", READOUT_NORMAL},
       {"C", "3", READOUT_NORMAL},
       {"D", "4", READOUT_NORMAL},
       {"E", "5", READOUT_NORMAL},
       {"F", "6", READOUT_NORMAL}});
  Card card("X", 228, 70);
  const size_t short_rows = card.widget.plan().visible_rows;
  lv_obj_set_size(card.widget.object(), 228, 280);
  refresh(card.widget);
  TEST_ASSERT_TRUE(card.widget.plan().visible_rows > short_rows);
  TEST_ASSERT_EQUAL_size_t(6, card.widget.plan().visible_rows);
  TEST_ASSERT_TRUE(card.widget.title_shown());
}

// BEHAVIOR: PAGE-054
static void test_a_card_too_narrow_for_its_rows_in_the_large_font_uses_the_small_font(void) {
  set({{"RX rate", "1.27 Mbps", READOUT_NORMAL}, {"TX total", "592318 B", READOUT_NORMAL}});
  Card wide("WiFi", 300, 140);
  TEST_ASSERT_FALSE(wide.widget.plan().rows_small);
  lv_obj_clean(lv_screen_active());
  Card narrow("WiFi", 110, 140);
  TEST_ASSERT_TRUE(narrow.widget.plan().rows_small);
  TEST_ASSERT_EQUAL_size_t(2, narrow.widget.plan().visible_rows);
}

static void test_a_long_label_gives_way_to_its_value_in_a_narrow_card(void) {
  set({{"Framework", "TimedRobot", READOUT_GOOD}});
  Card card("Robot", 100, 70);
  lv_area_t row;
  TEST_ASSERT_TRUE(card.widget.row_area(0, &row));
  const lv_font_t *font = lv_theme_canary::font_normal();
  lv_point_t size;
  lv_text_get_size(&size, "TimedRobot", font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_EXPAND);
  const int32_t value_x1 = row.x2 - size.x + 1;
  // The value is drawn whole, flush right, in its level's color...
  TEST_ASSERT_TRUE(pixels_of(lv_theme_canary::accent(), value_x1, row.x2, row.y1, row.y2) > 0);
  // ...and nothing of the label (the key color, gray) is drawn inside the value's span.
  TEST_ASSERT_EQUAL_INT32(
      0, pixels_of(lv_theme_canary::text_secondary(), value_x1, row.x2, row.y1, row.y2));
}

static void test_the_card_costs_the_lvgl_pool_a_few_hundred_bytes_not_a_few_kilobytes(void) {
  set({{"A", "1", READOUT_NORMAL},
       {"B", "2", READOUT_GOOD},
       {"C", "3", READOUT_NORMAL},
       {"D", "4", READOUT_NORMAL},
       {"E", "5", READOUT_NORMAL},
       {"F", "6", READOUT_NORMAL},
       {"G", "7", READOUT_NORMAL},
       {"H", "8", READOUT_NORMAL}});
  lv_mem_monitor_t before, after;
  lv_mem_monitor(&before);
  Card card("X", 228, 280);
  lv_mem_monitor(&after);
  const uint32_t used = static_cast<uint32_t>(before.free_size - after.free_size);
  // Eight rows built from label objects cost 11 KB of the 64 KiB pool; one drawn object stays far under.
  TEST_ASSERT_LESS_THAN_UINT32(1024, used);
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
  RUN_TEST(test_each_reading_is_a_row_and_the_card_holds_what_it_was_given);
  RUN_TEST(test_a_card_with_no_label_has_no_title);
  RUN_TEST(test_a_values_color_follows_its_level);
  RUN_TEST(test_a_level_that_clears_goes_back_to_the_plain_color_not_stuck);
  RUN_TEST(test_a_changing_value_is_repainted);
  RUN_TEST(test_no_reading_shows_dashes_and_no_rows);
  RUN_TEST(test_a_reading_arriving_later_replaces_the_dashes);
  RUN_TEST(test_fewer_rows_stop_being_drawn);
  RUN_TEST(test_a_provider_with_more_rows_than_the_widget_holds_is_clamped);
  RUN_TEST(test_a_short_card_shows_only_the_rows_that_fit);
  RUN_TEST(test_the_card_follows_a_resize_without_being_rebuilt);
  RUN_TEST(test_a_card_too_narrow_for_its_rows_in_the_large_font_uses_the_small_font);
  RUN_TEST(test_a_long_label_gives_way_to_its_value_in_a_narrow_card);
  RUN_TEST(test_the_card_costs_the_lvgl_pool_a_few_hundred_bytes_not_a_few_kilobytes);
  return UNITY_END();
}
