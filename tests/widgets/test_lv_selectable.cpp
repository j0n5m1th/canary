// The Selectable's LVGL presentation (LVSelectableCard, LVSelectablePicker) against a REAL
// LVGL display, with a scripted touch pointer: card states and layouts, the picker overlay's
// geometry / layering / rows / scrolling / selection look, taps that select, drags that must not,
// the close paths, teardown that leaves nothing on the top layer, an options change while open, a
// display rotation while open, the compact (LCD147) layout, LVGL pool use, and the click guard
// (a swipe, or a touch that only woke a dark screen, never clicks a card).
//
// The widget's NT4 side (settle guard, idle close, publish, ...) is tested in
// tests/pages/test_page_activation_memory.cpp; the golden scenes pin the picture
// (tools/lv_preview/golden_render.cpp).
//
// BEHAVIOR: PAGE-030, PAGE-031, PAGE-032 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_selectable.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "lvgl.h"

#include "widgets/lv_click_guard.h"
#include "widgets/lv_theme_canary.h"
#include "widgets/selectable_state.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kInset = 10;  // PAGE_MANAGER_SAFE_AREA_INSET_PX

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;
uint32_t g_tick_ms = 0;

uint32_t tick_cb() {
  return g_tick_ms;
}
void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

// ---- a scripted pointer, like the real driver: the point is left unset on release ----------

bool g_down = false;
int32_t g_x = 0;
int32_t g_y = 0;

void pointer_read(lv_indev_t *, lv_indev_data_t *data) {
  if (g_down) {
    data->point.x = g_x;
    data->point.y = g_y;
  }
  data->state = g_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

lv_indev_t *g_pointer = nullptr;

void run(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 10) {
    g_tick_ms += 10;
    lv_timer_handler();
  }
}

void touch_down(int32_t x, int32_t y) {
  g_x = x;
  g_y = y;
  g_down = true;
  run(40);
}
void touch_move(int32_t x, int32_t y) {
  g_x = x;
  g_y = y;
  run(20);
}
void touch_up() {
  g_down = false;
  run(40);
}
void tap(int32_t x, int32_t y) {
  touch_down(x, y);
  touch_up();
}
// A drag from (x0,y0) to (x1,y1) in steps, then lift.
void drag(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int steps = 8) {
  touch_down(x0, y0);
  for (int i = 1; i <= steps; ++i) {
    touch_move(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
  }
  touch_up();
}

lv_point_t center_of(lv_obj_t *obj) {
  lv_obj_update_layout(lv_layer_top());
  lv_obj_update_layout(lv_screen_active());
  lv_area_t a;
  lv_obj_get_coords(obj, &a);
  return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}

void tap_on(lv_obj_t *obj) {
  const lv_point_t c = center_of(obj);
  tap(c.x, c.y);
}

// ---- recording listener ---------------------------------------------------------------------

struct Recorder {
  std::vector<size_t> rows;
  int closes = 0;
  int touches = 0;
};

void on_row(void *user, size_t index) {
  static_cast<Recorder *>(user)->rows.push_back(index);
}
void on_close(void *user) {
  ++static_cast<Recorder *>(user)->closes;
}
void on_touch(void *user) {
  ++static_cast<Recorder *>(user)->touches;
}

LVSelectablePickerListener listener_for(Recorder *r) {
  LVSelectablePickerListener l;
  l.row = on_row;
  l.close = on_close;
  l.touch = on_touch;
  l.user = r;
  return l;
}

SelectableOptions make_options(size_t count, const char *prefix = "Option ") {
  SelectableOptions o;
  for (size_t i = 0; i < count; ++i) {
    char name[40];
    std::snprintf(name, sizeof(name), "%s%u", prefix, static_cast<unsigned>(i));
    o.add(name);
  }
  return o;
}

LVSelectablePickerModel model_for(const SelectableOptions &o, int highlight = -1, int def = -1,
                                  bool unconfirmed = false, int flash = -1) {
  LVSelectablePickerModel m;
  m.options = &o;
  m.highlight = highlight;
  m.default_index = def;
  m.unconfirmed = unconfirmed;
  m.flash = flash;
  m.title = "Auto Selectable";
  m.inset_px = kInset;
  return m;
}

uint32_t children_of_top() {
  return lv_obj_get_child_count(lv_layer_top());
}

bool color_is(lv_color_t a, lv_color_t b) {
  return lv_color_eq(a, b);
}

lv_obj_t *first_label_of(lv_obj_t *parent) {
  for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
    lv_obj_t *c = lv_obj_get_child(parent, static_cast<int32_t>(i));
    if (lv_obj_check_type(c, &lv_label_class)) {
      return c;
    }
  }
  return nullptr;
}

lv_obj_t *find_label_with(lv_obj_t *parent, const char *text) {
  for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
    lv_obj_t *c = lv_obj_get_child(parent, static_cast<int32_t>(i));
    if (lv_obj_check_type(c, &lv_label_class) && std::strcmp(lv_label_get_text(c), text) == 0) {
      return c;
    }
  }
  return nullptr;
}

bool shown(lv_obj_t *obj) {
  return obj != nullptr && !lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

// The page indicator's stand-in: something already on the top layer when a picker opens.
lv_obj_t *g_indicator = nullptr;

}  // namespace

void setUp() {
  g_down = false;
  g_tick_ms += 1000;
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_0);
  lv_click_guard_set_dark_touch_source(nullptr);
  run(100);
}

void tearDown() {
  g_down = false;
  run(100);
  lv_click_guard_set_dark_touch_source(nullptr);
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, children_of_top(), "a test left something on the top layer");
}

// ============================================================================
// Geometry rules
// ============================================================================

// BEHAVIOR: PAGE-030
static void test_the_layout_follows_the_displays_short_side(void) {
  const lv_selectable::Layout amoled_l = lv_selectable::layout_for(456, 280);
  const lv_selectable::Layout amoled_p = lv_selectable::layout_for(280, 456);
  TEST_ASSERT_FALSE(amoled_l.compact);
  TEST_ASSERT_FALSE(amoled_p.compact);
  TEST_ASSERT_EQUAL_INT32(48, amoled_l.row_height);
  TEST_ASSERT_EQUAL_INT32(40, amoled_l.header_height);
  TEST_ASSERT_EQUAL_INT32(56, amoled_l.close_width);
  TEST_ASSERT_EQUAL_INT32(48, amoled_p.row_height);

  const lv_selectable::Layout lcd_l = lv_selectable::layout_for(320, 172);
  const lv_selectable::Layout lcd_p = lv_selectable::layout_for(172, 320);
  TEST_ASSERT_TRUE(lcd_l.compact);
  TEST_ASSERT_TRUE(lcd_p.compact);
  TEST_ASSERT_EQUAL_INT32(44, lcd_l.row_height);
  TEST_ASSERT_EQUAL_INT32(0, lcd_l.header_height);
}

// ============================================================================
// The picker overlay
// ============================================================================

// BEHAVIOR: PAGE-030
static void test_the_overlay_is_opaque_full_screen_and_above_the_page_indicator(void) {
  Recorder r;
  const SelectableOptions opts = make_options(3);
  {
    LVSelectablePicker picker(listener_for(&r), model_for(opts, 1));
    TEST_ASSERT_EQUAL_UINT32(2, children_of_top());
    lv_obj_t *overlay = picker.overlay();
    TEST_ASSERT_NOT_NULL(overlay);
    TEST_ASSERT_EQUAL_PTR_MESSAGE(lv_layer_top(), lv_obj_get_parent(overlay),
                                  "overlay not on the top layer");
    // Created after the indicator: above it.
    TEST_ASSERT_EQUAL_PTR(overlay, lv_obj_get_child(lv_layer_top(), -1));
    TEST_ASSERT_EQUAL_PTR(g_indicator, lv_obj_get_child(lv_layer_top(), 0));

    lv_obj_update_layout(lv_layer_top());
    lv_area_t a;
    lv_obj_get_coords(overlay, &a);
    TEST_ASSERT_EQUAL_INT32(0, a.x1);
    TEST_ASSERT_EQUAL_INT32(0, a.y1);
    TEST_ASSERT_EQUAL_INT32(456 - 1, a.x2);
    TEST_ASSERT_EQUAL_INT32(280 - 1, a.y2);
    TEST_ASSERT_EQUAL_UINT8(LV_OPA_COVER, lv_obj_get_style_bg_opa(overlay, LV_PART_MAIN));
    TEST_ASSERT_TRUE(
        color_is(lv_obj_get_style_bg_color(overlay, LV_PART_MAIN), lv_theme_canary::background()));
    TEST_ASSERT_TRUE(lv_obj_has_flag(overlay, LV_OBJ_FLAG_CLICKABLE));
    TEST_ASSERT_FALSE(lv_obj_has_flag(overlay, LV_OBJ_FLAG_SCROLLABLE));
  }
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, children_of_top(), "the overlay outlived the picker");
}

// BEHAVIOR: PAGE-030
static void test_a_touch_on_the_overlay_never_reaches_the_screen_below(void) {
  // A card under the overlay, tappable: a tap on that spot lands on the overlay instead.
  int below_clicks = 0;
  lv_obj_t *below = lv_obj_create(lv_screen_active());
  lv_obj_set_size(below, 456, 280);
  lv_obj_set_pos(below, 0, 0);
  lv_obj_add_flag(below, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(
      below, [](lv_event_t *e) { ++*static_cast<int *>(lv_event_get_user_data(e)); },
      LV_EVENT_CLICKED, &below_clicks);

  Recorder r;
  const SelectableOptions opts = make_options(2);  // the lower half of the screen is empty overlay
  {
    LVSelectablePicker picker(listener_for(&r), model_for(opts));
    tap(228, 250);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, below_clicks, "a tap went through the overlay");
    TEST_ASSERT_GREATER_THAN_INT(0, r.touches);
    TEST_ASSERT_TRUE(r.rows.empty());
  }
  tap(228, 250);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, below_clicks,
                                "the screen below should be tappable again once closed");
  lv_obj_delete(below);
}

// BEHAVIOR: PAGE-030
static void test_the_content_sits_inside_the_safe_area_with_a_header_and_48_px_rows(void) {
  Recorder r;
  const SelectableOptions opts = make_options(8);
  LVSelectablePicker picker(listener_for(&r), model_for(opts));
  lv_obj_update_layout(lv_layer_top());

  TEST_ASSERT_FALSE(picker.layout().compact);
  lv_area_t close_a, list_a, row_a;
  lv_obj_get_coords(picker.close_button(), &close_a);
  lv_obj_get_coords(picker.list(), &list_a);
  TEST_ASSERT_EQUAL_INT32(kInset, close_a.x1);
  TEST_ASSERT_EQUAL_INT32(kInset, close_a.y1);
  TEST_ASSERT_EQUAL_INT32(56, lv_area_get_width(&close_a));
  TEST_ASSERT_EQUAL_INT32(40, lv_area_get_height(&close_a));

  // The list is the rest: full safe-area width, from under the header to the bottom inset.
  TEST_ASSERT_EQUAL_INT32(kInset, list_a.x1);
  TEST_ASSERT_EQUAL_INT32(456 - kInset - 1, list_a.x2);
  TEST_ASSERT_GREATER_OR_EQUAL_INT32(close_a.y2, list_a.y1);
  TEST_ASSERT_EQUAL_INT32(280 - kInset - 1, list_a.y2);

  TEST_ASSERT_EQUAL_size_t(8, picker.row_count());
  for (size_t i = 0; i < 8; ++i) {
    lv_obj_t *row = picker.row(i);
    TEST_ASSERT_NOT_NULL(row);
    lv_obj_get_coords(row, &row_a);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(48, lv_area_get_height(&row_a), "row height");
    TEST_ASSERT_EQUAL_INT32_MESSAGE(lv_area_get_width(&list_a), lv_area_get_width(&row_a),
                                    "rows are full width");
  }
  TEST_ASSERT_NULL(picker.row(8));

  // Nothing of any row or the header is outside the safe area.
  TEST_ASSERT_TRUE(close_a.x1 >= kInset && close_a.y1 >= kInset);
}

// BEHAVIOR: PAGE-030
static void test_rows_carry_the_options_exact_text_in_the_robots_order(void) {
  Recorder r;
  SelectableOptions opts;
  opts.add("Zeta");
  opts.add("alpha");
  opts.add("Mid Name 3");
  LVSelectablePicker picker(listener_for(&r), model_for(opts));
  const char *expect[] = {"Zeta", "alpha", "Mid Name 3"};
  for (size_t i = 0; i < 3; ++i) {
    lv_obj_t *label = first_label_of(picker.row(i));
    TEST_ASSERT_NOT_NULL(label);
    TEST_ASSERT_EQUAL_STRING(expect[i], lv_label_get_text(label));
  }
}

// BEHAVIOR: PAGE-030
static void test_the_picker_opens_scrolled_to_the_current_option(void) {
  Recorder r;
  const SelectableOptions opts = make_options(16);
  for (int highlight : {0, 1, 7, 12, 15}) {
    LVSelectablePicker picker(listener_for(&r), model_for(opts, highlight));
    lv_obj_update_layout(lv_layer_top());
    lv_area_t list_a, row_a;
    lv_obj_get_coords(picker.list(), &list_a);
    lv_obj_get_coords(picker.row(static_cast<size_t>(highlight)), &row_a);
    char msg[64];
    std::snprintf(msg, sizeof(msg), "row %d not fully inside the list", highlight);
    TEST_ASSERT_TRUE_MESSAGE(row_a.y1 >= list_a.y1 && row_a.y2 <= list_a.y2, msg);
    // Centered in the list unless the list end stops it.
    const int32_t center_offset = (row_a.y1 + row_a.y2) / 2 - (list_a.y1 + list_a.y2) / 2;
    if (highlight >= 3 && highlight <= 12) {
      TEST_ASSERT_INT32_WITHIN_MESSAGE(24, 0, center_offset, "the current option is not centered");
    }
  }
}

// BEHAVIOR: PAGE-030
static void test_with_nothing_selected_the_picker_opens_at_the_top(void) {
  Recorder r;
  const SelectableOptions opts = make_options(16);
  LVSelectablePicker picker(listener_for(&r), model_for(opts, -1));
  lv_obj_update_layout(lv_layer_top());
  TEST_ASSERT_EQUAL_INT32(0, lv_obj_get_scroll_y(picker.list()));
}

// BEHAVIOR: PAGE-030
static void test_a_few_options_do_not_scroll_and_many_do_with_a_thin_scrollbar(void) {
  Recorder r;
  const SelectableOptions few = make_options(3);
  const SelectableOptions many = make_options(16);
  {
    LVSelectablePicker picker(listener_for(&r), model_for(few));
    lv_obj_update_layout(lv_layer_top());
    TEST_ASSERT_LESS_OR_EQUAL_INT32(0, lv_obj_get_scroll_bottom(picker.list()));  // everything fits
    TEST_ASSERT_EQUAL_INT32(0, lv_obj_get_scroll_y(picker.list()));
  }
  {
    LVSelectablePicker picker(listener_for(&r), model_for(many));
    lv_obj_update_layout(lv_layer_top());
    TEST_ASSERT_GREATER_THAN_INT32(
        0, lv_obj_get_scroll_bottom(picker.list()) + lv_obj_get_scroll_top(picker.list()));
    TEST_ASSERT_EQUAL_INT32(3, lv_obj_get_style_width(picker.list(), LV_PART_SCROLLBAR));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(picker.list(), LV_PART_SCROLLBAR),
                              lv_theme_canary::divider()));
    TEST_ASSERT_FALSE(lv_obj_has_flag(picker.list(), LV_OBJ_FLAG_SCROLL_ELASTIC));
    TEST_ASSERT_FALSE(lv_obj_has_flag(picker.list(), LV_OBJ_FLAG_SCROLL_MOMENTUM));
    TEST_ASSERT_EQUAL_INT((int)LV_DIR_VER, (int)lv_obj_get_scroll_dir(picker.list()));
  }
}

// BEHAVIOR: PAGE-030
static void test_a_half_row_peeks_to_signal_there_is_more_to_scroll(void) {
  // ~4.6 rows are visible on the AMOLED in landscape.
  Recorder r;
  const SelectableOptions many = make_options(16);
  LVSelectablePicker picker(listener_for(&r), model_for(many));
  lv_obj_update_layout(lv_layer_top());
  const int32_t list_h = lv_obj_get_height(picker.list());
  TEST_ASSERT_TRUE(list_h % 48 >= 16 && list_h % 48 <= 40);
  TEST_ASSERT_EQUAL_INT32(4, list_h / 48);
}

// BEHAVIOR: PAGE-030
static void test_the_selected_row_is_accent_dark_with_a_check_and_the_default_is_tagged(void) {
  Recorder r;
  const SelectableOptions opts = make_options(5);
  LVSelectablePicker picker(listener_for(&r), model_for(opts, /*highlight=*/2, /*default=*/4));
  lv_obj_t *selected = picker.row(2);
  lv_obj_t *plain = picker.row(1);
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_bg_color(selected, LV_PART_MAIN), lv_theme_canary::accent_dark()));
  TEST_ASSERT_EQUAL_UINT8(LV_OPA_COVER, lv_obj_get_style_bg_opa(selected, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_UINT8(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(plain, LV_PART_MAIN));
  TEST_ASSERT_NOT_NULL_MESSAGE(find_label_with(selected, LV_SYMBOL_OK),
                               "no check on the selected row");
  TEST_ASSERT_NULL(find_label_with(plain, LV_SYMBOL_OK));
  // Exactly one "default" tag, on the default's row.
  TEST_ASSERT_NOT_NULL(find_label_with(picker.row(4), "default"));
  for (size_t i = 0; i < 4; ++i) {
    TEST_ASSERT_NULL(find_label_with(picker.row(i), "default"));
  }
}

// BEHAVIOR: PAGE-030
static void test_an_unconfirmed_selection_is_warning_text_with_a_hollow_ring_not_a_check(void) {
  Recorder r;
  const SelectableOptions opts = make_options(5);
  LVSelectablePicker picker(listener_for(&r), model_for(opts, 3, -1, /*unconfirmed=*/true));
  lv_obj_t *row = picker.row(3);
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_text_color(row, LV_PART_MAIN), lv_theme_canary::warning()));
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_bg_color(row, LV_PART_MAIN), lv_theme_canary::surface()));
  TEST_ASSERT_NULL_MESSAGE(find_label_with(row, LV_SYMBOL_OK),
                           "an unconfirmed choice must not show a check");
  // The ring: the row's last child, a circle with a border and no fill.
  lv_obj_t *ring = lv_obj_get_child(row, -1);
  TEST_ASSERT_FALSE(lv_obj_check_type(ring, &lv_label_class));
  TEST_ASSERT_EQUAL_INT32(LV_RADIUS_CIRCLE, lv_obj_get_style_radius(ring, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_UINT8(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(ring, LV_PART_MAIN));
  TEST_ASSERT_GREATER_THAN_INT32(0, lv_obj_get_style_border_width(ring, LV_PART_MAIN));
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_border_color(ring, LV_PART_MAIN), lv_theme_canary::warning()));
}

// BEHAVIOR: PAGE-030
static void test_the_chosen_row_flashes_and_the_look_follows_updates_without_rebuilding_rows(void) {
  Recorder r;
  const SelectableOptions opts = make_options(5);
  LVSelectablePicker picker(listener_for(&r), model_for(opts, 1));
  lv_obj_t *rows_before[5];
  for (size_t i = 0; i < 5; ++i) {
    rows_before[i] = picker.row(i);
  }

  // The highlight moves (the robot's value changed while open): the check moves, no row object is rebuilt.
  picker.update(model_for(opts, 3));
  for (size_t i = 0; i < 5; ++i) {
    TEST_ASSERT_EQUAL_PTR_MESSAGE(rows_before[i], picker.row(i), "a restyle rebuilt a row");
  }
  TEST_ASSERT_NULL(find_label_with(picker.row(1), LV_SYMBOL_OK));
  TEST_ASSERT_NOT_NULL(find_label_with(picker.row(3), LV_SYMBOL_OK));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(picker.row(3), LV_PART_MAIN),
                            lv_theme_canary::accent_dark()));
  TEST_ASSERT_EQUAL_UINT8(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(picker.row(1), LV_PART_MAIN));

  // Our own choice just sent: flashed.
  picker.update(model_for(opts, 2, -1, /*unconfirmed=*/true, /*flash=*/2));
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_bg_color(picker.row(2), LV_PART_MAIN), lv_theme_canary::accent()));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(picker.row(2), LV_PART_MAIN),
                            lv_theme_canary::background()));
  // Back to the plain unconfirmed look when the flash is cleared.
  picker.update(model_for(opts, 2, -1, true, -1));
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_bg_color(picker.row(2), LV_PART_MAIN), lv_theme_canary::surface()));
}

// ============================================================================
// Touch: taps select, drags never do
// ============================================================================

// BEHAVIOR: PAGE-030
static void test_a_tap_on_a_row_reports_that_row(void) {
  Recorder r;
  const SelectableOptions opts = make_options(4);
  LVSelectablePicker picker(listener_for(&r), model_for(opts));
  tap_on(picker.row(2));
  TEST_ASSERT_EQUAL_size_t(1, r.rows.size());
  TEST_ASSERT_EQUAL_size_t(2, r.rows[0]);
  tap_on(picker.row(0));
  TEST_ASSERT_EQUAL_size_t(2, r.rows.size());
  TEST_ASSERT_EQUAL_size_t(0, r.rows[1]);
  TEST_ASSERT_EQUAL_INT(0, r.closes);
}

// BEHAVIOR: PAGE-030
static void test_every_row_of_a_full_list_can_be_tapped_after_scrolling_to_it(void) {
  Recorder r;
  const SelectableOptions opts = make_options(16);
  LVSelectablePicker picker(listener_for(&r), model_for(opts, 15));  // opens scrolled to the bottom
  tap_on(picker.row(15));
  TEST_ASSERT_EQUAL_size_t(1, r.rows.size());
  TEST_ASSERT_EQUAL_size_t(15, r.rows[0]);
}

// BEHAVIOR: PAGE-030
static void test_a_drag_scrolls_the_list_and_never_selects_a_row(void) {
  Recorder r;
  const SelectableOptions opts = make_options(16);
  LVSelectablePicker picker(listener_for(&r), model_for(opts, -1));
  lv_obj_update_layout(lv_layer_top());
  const lv_point_t start = center_of(picker.row(1));
  const int32_t before = lv_obj_get_scroll_y(picker.list());
  drag(start.x, start.y + 40, start.x, start.y - 100);
  TEST_ASSERT_TRUE_MESSAGE(r.rows.empty(), "a drag selected a row");
  TEST_ASSERT_GREATER_THAN_INT32_MESSAGE(before + 20, lv_obj_get_scroll_y(picker.list()),
                                         "a drag did not scroll");
  TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, r.touches,
                                       "a drag must count as touch (resets the idle timer)");

  // ...and the list stays where the finger left it (no momentum glide).
  const int32_t rest = lv_obj_get_scroll_y(picker.list());
  run(500);
  TEST_ASSERT_EQUAL_INT32(rest, lv_obj_get_scroll_y(picker.list()));

  // Scrolling the other way, too.
  drag(start.x, start.y - 40, start.x, start.y + 60);
  TEST_ASSERT_TRUE(r.rows.empty());
  TEST_ASSERT_LESS_THAN_INT32(rest, lv_obj_get_scroll_y(picker.list()));
}

// BEHAVIOR: PAGE-030, PAGE-031
static void test_a_drag_on_a_list_too_short_to_scroll_still_never_selects(void) {
  // Three rows fit: nothing scrolls, so LVGL would send a click on release. The click guard stops it.
  Recorder r;
  const SelectableOptions opts = make_options(3);
  LVSelectablePicker picker(listener_for(&r), model_for(opts));
  const lv_point_t c = center_of(picker.row(1));
  drag(c.x, c.y, c.x, c.y + 70);
  TEST_ASSERT_TRUE_MESSAGE(r.rows.empty(), "a drag on a short list selected a row");
  drag(c.x - 100, c.y, c.x + 100, c.y);
  TEST_ASSERT_TRUE_MESSAGE(r.rows.empty(), "a sideways swipe on a row selected it");
  // A tap with a little finger roll (under the tap limit) still selects.
  touch_down(c.x, c.y);
  touch_move(c.x + 10, c.y + 6);
  touch_up();
  TEST_ASSERT_EQUAL_size_t(1, r.rows.size());
  TEST_ASSERT_EQUAL_size_t(1, r.rows[0]);
}

// BEHAVIOR: PAGE-030
static void test_the_close_button_reports_a_close_and_is_not_a_row(void) {
  Recorder r;
  const SelectableOptions opts = make_options(4);
  LVSelectablePicker picker(listener_for(&r), model_for(opts));
  tap_on(picker.close_button());
  TEST_ASSERT_EQUAL_INT(1, r.closes);
  TEST_ASSERT_TRUE(r.rows.empty());
}

// BEHAVIOR: PAGE-030
static void test_a_tap_on_the_bare_overlay_does_nothing_but_count_as_a_touch(void) {
  Recorder r;
  const SelectableOptions opts = make_options(2);
  LVSelectablePicker picker(listener_for(&r), model_for(opts));
  tap(228, 265);  // under the two rows, inside the list
  tap(5, 140);    // in the margin outside the safe area
  TEST_ASSERT_TRUE(r.rows.empty());
  TEST_ASSERT_EQUAL_INT(0, r.closes);
  TEST_ASSERT_GREATER_OR_EQUAL_INT(2, r.touches);
}

// BEHAVIOR: PAGE-030
static void test_holding_a_finger_down_keeps_counting_as_touch(void) {
  Recorder r;
  const SelectableOptions opts = make_options(2);
  LVSelectablePicker picker(listener_for(&r), model_for(opts));
  touch_down(228, 265);
  const int at_press = r.touches;
  run(500);
  TEST_ASSERT_GREATER_THAN_INT_MESSAGE(at_press + 5, r.touches,
                                       "a held finger must keep the idle timer reset");
  touch_up();
}

// ============================================================================
// Teardown and robustness
// ============================================================================

// BEHAVIOR: PAGE-030
static void test_destroying_the_picker_leaves_nothing_on_the_top_layer_and_no_callbacks(void) {
  Recorder r;
  const SelectableOptions opts = make_options(6);
  for (int i = 0; i < 20; ++i) {
    LVSelectablePicker picker(listener_for(&r), model_for(opts, i % 6));
  }
  TEST_ASSERT_EQUAL_UINT32(1, children_of_top());
  // A tap where the rows were reaches nothing.
  tap(228, 100);
  TEST_ASSERT_TRUE(r.rows.empty());
  TEST_ASSERT_EQUAL_INT(0, r.closes);
}

// BEHAVIOR: PAGE-030
static void test_a_picker_whose_overlay_was_deleted_elsewhere_is_safe_to_use_and_destroy(void) {
  Recorder r;
  const SelectableOptions opts = make_options(6);
  LVSelectablePicker *picker = new LVSelectablePicker(listener_for(&r), model_for(opts, 2));
  lv_obj_t *overlay = picker->overlay();
  lv_obj_delete(overlay);  // e.g. someone cleaned the top layer
  TEST_ASSERT_NULL(picker->overlay());
  TEST_ASSERT_NULL(picker->list());
  TEST_ASSERT_EQUAL_size_t(0, picker->row_count());
  picker->update(model_for(opts, 3));  // a no-op, not a crash
  delete picker;                       // idempotent
  TEST_ASSERT_EQUAL_UINT32(1, children_of_top());
}

// BEHAVIOR: PAGE-030
static void test_a_listener_may_delete_the_picker_from_inside_its_own_callback(void) {
  struct Owner {
    LVSelectablePicker *picker = nullptr;
    int rows = 0;
    int closes = 0;
  } owner;
  const SelectableOptions opts = make_options(4);
  LVSelectablePickerListener l;
  l.user = &owner;
  l.row = [](void *u, size_t) {
    auto *o = static_cast<Owner *>(u);
    ++o->rows;
    delete o->picker;
    o->picker = nullptr;
  };
  l.close = [](void *u) {
    auto *o = static_cast<Owner *>(u);
    ++o->closes;
    delete o->picker;
    o->picker = nullptr;
  };

  owner.picker = new LVSelectablePicker(l, model_for(opts));
  tap_on(owner.picker->row(1));
  TEST_ASSERT_EQUAL_INT(1, owner.rows);
  TEST_ASSERT_NULL(owner.picker);
  TEST_ASSERT_EQUAL_UINT32(1, children_of_top());

  owner.picker = new LVSelectablePicker(l, model_for(opts));
  tap_on(owner.picker->close_button());
  TEST_ASSERT_EQUAL_INT(1, owner.closes);
  TEST_ASSERT_NULL(owner.picker);
  TEST_ASSERT_EQUAL_UINT32(1, children_of_top());
  run(200);  // LVGL must be able to carry on after the deletion
}

// BEHAVIOR: PAGE-030
static void test_an_options_change_rebuilds_the_rows_and_keeps_the_scroll_position(void) {
  Recorder r;
  const SelectableOptions sixteen = make_options(16);
  LVSelectablePicker picker(listener_for(&r), model_for(sixteen, 10));
  lv_obj_update_layout(lv_layer_top());
  const int32_t scrolled = lv_obj_get_scroll_y(picker.list());
  TEST_ASSERT_GREATER_THAN_INT32(0, scrolled);

  // The robot's list changed (a different one, same length): rows rebuilt with the new text, scroll kept.
  const SelectableOptions renamed = make_options(16, "Auto ");
  picker.update(model_for(renamed, 10));
  lv_obj_update_layout(lv_layer_top());
  TEST_ASSERT_EQUAL_size_t(16, picker.row_count());
  TEST_ASSERT_EQUAL_STRING("Auto 3", lv_label_get_text(first_label_of(picker.row(3))));
  TEST_ASSERT_EQUAL_INT32(scrolled, lv_obj_get_scroll_y(picker.list()));
  TEST_ASSERT_NOT_NULL(find_label_with(picker.row(10), LV_SYMBOL_OK));

  // Shorter and longer lists.
  const SelectableOptions three = make_options(3);
  picker.update(model_for(three, 1));
  lv_obj_update_layout(lv_layer_top());
  TEST_ASSERT_EQUAL_size_t(3, picker.row_count());
  TEST_ASSERT_NULL(picker.row(3));
  TEST_ASSERT_EQUAL_INT32_MESSAGE(0, lv_obj_get_scroll_y(picker.list()),
                                  "scroll not clamped to the shorter list");
  picker.update(model_for(sixteen, 1));
  TEST_ASSERT_EQUAL_size_t(16, picker.row_count());

  // The default moving is a rebuild too (the tag moves).
  picker.update(model_for(sixteen, 1, 5));
  TEST_ASSERT_NOT_NULL(find_label_with(picker.row(5), "default"));
  picker.update(model_for(sixteen, 1, 6));
  TEST_ASSERT_NULL(find_label_with(picker.row(5), "default"));
  TEST_ASSERT_NOT_NULL(find_label_with(picker.row(6), "default"));

  // Still tappable afterwards, with the new indices.
  tap_on(picker.row(0));
  TEST_ASSERT_EQUAL_size_t(1, r.rows.size());
  TEST_ASSERT_EQUAL_size_t(0, r.rows[0]);
}

// BEHAVIOR: PAGE-030
static void test_an_empty_option_list_builds_an_empty_picker_without_crashing(void) {
  Recorder r;
  const SelectableOptions none;
  LVSelectablePicker picker(listener_for(&r), model_for(none));
  TEST_ASSERT_EQUAL_size_t(0, picker.row_count());
  picker.update(model_for(none));
  LVSelectablePickerModel null_model;  // options == nullptr
  picker.update(null_model);
  TEST_ASSERT_EQUAL_size_t(0, picker.row_count());
}

// BEHAVIOR: PAGE-030
static void test_a_display_rotation_while_open_relays_the_overlay_out_and_it_keeps_working(void) {
  Recorder r;
  const SelectableOptions opts = make_options(16);
  LVSelectablePicker picker(listener_for(&r), model_for(opts, 8));

  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
  run(100);
  lv_obj_update_layout(lv_layer_top());
  TEST_ASSERT_EQUAL_INT32(280, lv_display_get_horizontal_resolution(g_display));

  lv_area_t overlay_a, list_a, row_a;
  lv_obj_get_coords(picker.overlay(), &overlay_a);
  TEST_ASSERT_EQUAL_INT32(280, lv_area_get_width(&overlay_a));
  TEST_ASSERT_EQUAL_INT32(456, lv_area_get_height(&overlay_a));
  lv_obj_get_coords(picker.list(), &list_a);
  TEST_ASSERT_EQUAL_INT32(kInset, list_a.x1);
  TEST_ASSERT_EQUAL_INT32(280 - kInset - 1, list_a.x2);
  TEST_ASSERT_EQUAL_INT32(456 - kInset - 1, list_a.y2);
  lv_obj_get_coords(picker.row(8), &row_a);
  TEST_ASSERT_EQUAL_INT32(48, lv_area_get_height(&row_a));
  TEST_ASSERT_EQUAL_INT32(lv_area_get_width(&list_a), lv_area_get_width(&row_a));

  // Still wired up in the new orientation (a synthetic click: the scripted pointer's coordinates are
  // raw panel coordinates, which LVGL would rotate).
  lv_obj_send_event(picker.row(8), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_size_t(1, r.rows.size());
  TEST_ASSERT_EQUAL_size_t(8, r.rows[0]);
}

// BEHAVIOR: PAGE-030
static void test_sixteen_long_rows_stay_within_a_small_share_of_the_lvgl_pool_and_free_it_all(
    void) {
  lv_mem_monitor_t before, during, after;
  lv_mem_monitor(&before);
  Recorder r;
  SelectableOptions opts;
  for (size_t i = 0; i < SelectableLimits::kMaxOptions; ++i) {
    char name[SelectableLimits::kOptionBufBytes];
    std::snprintf(name, sizeof(name), "Option name that is %02u chars...",
                  static_cast<unsigned>(i));  // 31 chars
    TEST_ASSERT_EQUAL_size_t(31, std::strlen(name));
    opts.add(name);
  }
  TEST_ASSERT_EQUAL_size_t(16, opts.count());
  {
    LVSelectablePicker picker(listener_for(&r), model_for(opts, 7, 2));
    lv_mem_monitor(&during);
    const size_t used = before.free_size - during.free_size;
    std::printf("[heap] 16-row picker uses %zu bytes of LVGL's pool (free %zu -> %zu)\n", used,
                before.free_size, during.free_size);
    // The host's pointers are twice the device's, so this overstates the device's cost; the bound
    // is a small fraction of the 64 KiB pool (LV_MEM_SIZE), asserted so growth is noticed.
    TEST_ASSERT_LESS_THAN_size_t_MESSAGE(24 * 1024, used,
                                         "a 16-row picker uses too much of the 64 KiB LVGL pool");

    // Selection restyles and rebuilds do not grow it either.
    for (int i = 0; i < 30; ++i) {
      picker.update(model_for(opts, i % 16, 2, (i % 2) == 0, i % 16));
    }
    lv_mem_monitor_t churn;
    lv_mem_monitor(&churn);
    TEST_ASSERT_LESS_THAN_size_t_MESSAGE(
        2048, during.free_size > churn.free_size ? during.free_size - churn.free_size : 0,
        "restyling rows leaked pool memory");
  }
  run(50);
  lv_mem_monitor(&after);
  const size_t leaked = before.free_size > after.free_size ? before.free_size - after.free_size : 0;
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(64, leaked, "closing the picker did not return its memory");
}

// BEHAVIOR: PAGE-030
static void test_the_picker_object_lives_in_the_lvgl_pool_not_the_c_heap(void) {
  // The C heap is ~3.6 KB on the AMOLED164: pool-allocated classes must take theirs from LVGL's pool.
  struct Probe : LVPoolAllocated {
    char pad[200];
  };
  lv_mem_monitor_t before, during, after;
  lv_mem_monitor(&before);
  Probe *probe = new Probe;
  lv_mem_monitor(&during);
  TEST_ASSERT_GREATER_OR_EQUAL_size_t_MESSAGE(sizeof(Probe), before.free_size - during.free_size,
                                              "new did not come from the LVGL pool");
  delete probe;
  lv_mem_monitor(&after);
  TEST_ASSERT_EQUAL_size_t(before.free_size, after.free_size);

  // The same for the picker itself.
  Recorder r;
  const SelectableOptions opts = make_options(4);
  lv_mem_monitor(&before);
  LVSelectablePicker *picker = new LVSelectablePicker(listener_for(&r), model_for(opts, 1));
  lv_mem_monitor(&during);
  TEST_ASSERT_GREATER_OR_EQUAL_size_t(sizeof(LVSelectablePicker),
                                      before.free_size - during.free_size);
  delete picker;
  run(50);
  lv_mem_monitor(&after);
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(
      64, before.free_size > after.free_size ? before.free_size - after.free_size : 0,
      "deleting the picker did not return its pool memory");
  // And it is small: no copy of the 16 x 32-byte option list (440 B with the host's 8-byte pointers).
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(600, sizeof(LVSelectablePicker), "the picker object grew");
}

// ============================================================================
// The compact (LCD147) layout
// ============================================================================

// BEHAVIOR: PAGE-030
static void test_the_small_display_gets_44_px_rows_no_header_and_a_close_row(void) {
  static std::vector<uint16_t> small_buffer(320 * 172, 0);
  lv_display_t *small = lv_display_create(320, 172);
  lv_display_set_color_format(small, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(small, small_buffer.data(), nullptr,
                         static_cast<uint32_t>(small_buffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(small, flush_cb);
  lv_display_set_default(small);
  lv_indev_set_display(g_pointer, small);  // the pointer touches whichever display is under test

  {
    Recorder r;
    const SelectableOptions opts = make_options(6);
    LVSelectablePicker picker(listener_for(&r), model_for(opts, 1));
    lv_obj_update_layout(lv_layer_top());
    TEST_ASSERT_TRUE(picker.layout().compact);
    TEST_ASSERT_NULL_MESSAGE(picker.close_button(), "the small display has no header strip");
    TEST_ASSERT_NOT_NULL(picker.close_row());

    lv_area_t list_a, row_a, close_a;
    lv_obj_get_coords(picker.list(), &list_a);
    TEST_ASSERT_EQUAL_INT32(kInset, list_a.y1);  // no header: the list starts at the top inset
    TEST_ASSERT_EQUAL_INT32(172 - kInset - 1, list_a.y2);
    lv_obj_get_coords(picker.row(0), &row_a);
    TEST_ASSERT_EQUAL_INT32(44, lv_area_get_height(&row_a));
    // The close action is the list's last row, below the options.
    lv_obj_get_coords(picker.close_row(), &close_a);
    TEST_ASSERT_EQUAL_INT32(44, lv_area_get_height(&close_a));
    lv_obj_get_coords(picker.row(5), &row_a);
    TEST_ASSERT_GREATER_OR_EQUAL_INT32(row_a.y2, close_a.y1);

    // It can be reached and tapped.
    lv_obj_scroll_to_view(picker.close_row(), LV_ANIM_OFF);
    tap_on(picker.close_row());
    TEST_ASSERT_EQUAL_INT(1, r.closes);
    TEST_ASSERT_TRUE(r.rows.empty());
    // Row taps still select.
    tap_on(picker.row(5));
    TEST_ASSERT_EQUAL_size_t(1, r.rows.size());
    TEST_ASSERT_EQUAL_size_t(5, r.rows[0]);
  }
  TEST_ASSERT_EQUAL_UINT32(0, children_of_top());  // its own top layer: nothing left
  lv_display_set_default(g_display);
  lv_indev_set_display(g_pointer, g_display);
  lv_display_delete(small);
}

// ============================================================================
// The card
// ============================================================================

namespace {

SelectableCard card_of(SelectableCardState state, const char *text, bool dimmed, bool tappable,
                       bool default_marker = false) {
  SelectableCard c;
  c.state = state;
  c.text = text;
  c.dimmed = dimmed;
  c.tappable = tappable;
  c.default_marker = default_marker;
  return c;
}

lv_obj_t *make_card_host(int32_t w, int32_t h) {
  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(host);
  lv_obj_set_size(host, w, h);
  lv_obj_set_pos(host, 0, 0);
  lv_obj_remove_flag(host, LV_OBJ_FLAG_SCROLLABLE);
  return host;
}

}  // namespace

// A check shown after the "default" tag must be the accent color: the tag's gray is a local style
// that would otherwise outrank the shared accent one (the card showed a gray check until rebuilt).
static void test_a_check_after_the_default_tag_is_the_accent_color(void) {
  lv_obj_t *host = make_card_host(456, 100);
  {
    LVSelectableCard card(host, "Auto Selectable", nullptr, nullptr);
    lv_obj_set_size(card.object(), 436, 64);
    lv_obj_update_layout(lv_screen_active());

    card.show(card_of(SelectableCardState::kDefault, "NEUTRAL", false, true, true));
    TEST_ASSERT_EQUAL_STRING("default", lv_label_get_text(card.marker_label()));

    card.show(card_of(SelectableCardState::kConfirmed, "Score 2", false, true));
    TEST_ASSERT_EQUAL_STRING(LV_SYMBOL_OK, lv_label_get_text(card.marker_label()));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.marker_label(), LV_PART_MAIN),
                              lv_theme_canary::accent()));
  }
  lv_obj_delete(host);
}

// BEHAVIOR: PAGE-025
static void test_the_card_shows_each_state_the_way_the_spec_says(void) {
  lv_obj_t *host = make_card_host(456, 100);
  {
    LVSelectableCard card(host, "Auto Selectable", nullptr, nullptr);
    lv_obj_set_size(card.object(), 436, 64);
    lv_obj_update_layout(lv_screen_active());
    TEST_ASSERT_FALSE(card.narrow());
    TEST_ASSERT_EQUAL_STRING("Auto Selectable", lv_label_get_text(card.key_label()));

    // Confirmed: primary text, accent check, chevron.
    card.show(card_of(SelectableCardState::kConfirmed, "Score 2", false, true));
    TEST_ASSERT_EQUAL_STRING("Score 2", lv_label_get_text(card.value_label()));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.value_label(), LV_PART_MAIN),
                              lv_theme_canary::text_primary()));
    TEST_ASSERT_TRUE(shown(card.marker_label()));
    TEST_ASSERT_EQUAL_STRING(LV_SYMBOL_OK, lv_label_get_text(card.marker_label()));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.marker_label(), LV_PART_MAIN),
                              lv_theme_canary::accent()));
    TEST_ASSERT_FALSE(shown(card.ring()));
    TEST_ASSERT_TRUE(shown(card.chevron()));

    // Unconfirmed: warning text and the hollow ring, no check.
    card.show(card_of(SelectableCardState::kUnconfirmed, "Score 1", false, true));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.value_label(), LV_PART_MAIN),
                              lv_theme_canary::warning()));
    TEST_ASSERT_TRUE(shown(card.ring()));
    TEST_ASSERT_FALSE(shown(card.marker_label()));
    TEST_ASSERT_EQUAL_INT32(LV_RADIUS_CIRCLE, lv_obj_get_style_radius(card.ring(), LV_PART_MAIN));

    // Default: the robot's default with the small "default" tag.
    card.show(card_of(SelectableCardState::kDefault, "NEUTRAL", false, true, true));
    TEST_ASSERT_EQUAL_STRING("NEUTRAL", lv_label_get_text(card.value_label()));
    TEST_ASSERT_TRUE(shown(card.marker_label()));
    TEST_ASSERT_EQUAL_STRING("default", lv_label_get_text(card.marker_label()));
    TEST_ASSERT_FALSE(shown(card.ring()));

    // Not in options: as-is, quiet.
    card.show(card_of(SelectableCardState::kNotInOptions, "legacy", false, true));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.value_label(), LV_PART_MAIN),
                              lv_theme_canary::text_secondary()));
    TEST_ASSERT_FALSE(shown(card.marker_label()));

    // No data / empty list: quiet, not tappable (no chevron).
    card.show(card_of(SelectableCardState::kNoData, "--", true, false));
    TEST_ASSERT_EQUAL_STRING("--", lv_label_get_text(card.value_label()));
    TEST_ASSERT_FALSE(shown(card.chevron()));
    card.show(card_of(SelectableCardState::kEmptyOptions, "no options", false, false));
    TEST_ASSERT_EQUAL_STRING("no options", lv_label_get_text(card.value_label()));
    TEST_ASSERT_FALSE(shown(card.chevron()));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.value_label(), LV_PART_MAIN),
                              lv_theme_canary::text_secondary()));

    // No selection: "--", but tappable.
    card.show(card_of(SelectableCardState::kNoSelection, "--", false, true));
    TEST_ASSERT_TRUE(shown(card.chevron()));

    // Disconnected / dimmed: faded, no marker, no chevron.
    card.show(card_of(SelectableCardState::kDisconnected, "Score 2", true, false));
    TEST_ASSERT_EQUAL_STRING("Score 2", lv_label_get_text(card.value_label()));
    TEST_ASSERT_EQUAL_UINT8(LV_OPA_60, lv_obj_get_style_text_opa(card.value_label(), LV_PART_MAIN));
    TEST_ASSERT_EQUAL_UINT8(LV_OPA_60, lv_obj_get_style_text_opa(card.key_label(), LV_PART_MAIN));
    TEST_ASSERT_FALSE(shown(card.marker_label()));
    TEST_ASSERT_FALSE(shown(card.ring()));
    TEST_ASSERT_FALSE(shown(card.chevron()));

    // And back to normal: full opacity again.
    card.show(card_of(SelectableCardState::kConfirmed, "Score 2", false, true));
    TEST_ASSERT_EQUAL_UINT8(LV_OPA_COVER,
                            lv_obj_get_style_text_opa(card.value_label(), LV_PART_MAIN));
  }
  lv_obj_delete(host);
}

// BEHAVIOR: PAGE-025
static void test_a_narrow_card_stacks_the_key_over_the_value_and_a_wide_one_keeps_them_in_a_row(
    void) {
  lv_obj_t *host = make_card_host(456, 100);
  {
    LVSelectableCard card(host, "Pass Selectable", nullptr, nullptr);
    card.show(card_of(SelectableCardState::kConfirmed, "ALLIANCE", false, true));

    lv_obj_set_size(card.object(), 218, 63);  // the default 4 x 1 footprint
    lv_obj_update_layout(lv_screen_active());
    TEST_ASSERT_TRUE(card.narrow());
    lv_area_t key_a, value_a, card_a;
    lv_obj_get_coords(card.key_label(), &key_a);
    lv_obj_get_coords(card.value_label(), &value_a);
    lv_obj_get_coords(card.object(), &card_a);
    TEST_ASSERT_LESS_THAN_INT32_MESSAGE(value_a.y1, key_a.y1, "the key must sit above the value");
    TEST_ASSERT_TRUE_MESSAGE(key_a.y1 >= card_a.y1 && value_a.y2 <= card_a.y2,
                             "the stacked content overflows the card");
    TEST_ASSERT_TRUE(key_a.x2 <= card_a.x2 && value_a.x2 <= card_a.x2);
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.key_label(), LV_PART_MAIN),
                              lv_theme_canary::text_secondary()));

    lv_obj_set_size(card.object(), 436, 63);
    lv_obj_update_layout(lv_screen_active());
    TEST_ASSERT_FALSE(card.narrow());
    lv_obj_get_coords(card.key_label(), &key_a);
    lv_obj_get_coords(card.value_label(), &value_a);
    TEST_ASSERT_GREATER_THAN_INT32_MESSAGE(key_a.x2, value_a.x1,
                                           "wide: the value sits right of the key");
    // Same line: vertically overlapping.
    TEST_ASSERT_TRUE(value_a.y1 <= key_a.y2 && key_a.y1 <= value_a.y2);

    lv_obj_set_size(card.object(), 130, 63);  // the 4-wide card in a portrait hold
    lv_obj_update_layout(lv_screen_active());
    TEST_ASSERT_TRUE(card.narrow());
  }
  lv_obj_delete(host);
}

// BEHAVIOR: PAGE-025
static void test_a_long_value_and_key_end_in_dots_and_never_leave_the_card(void) {
  lv_obj_t *host = make_card_host(456, 100);
  {
    LVSelectableCard card(host, "A Very Long Selectable Name That Cannot Fit", nullptr, nullptr);
    card.show(
        card_of(SelectableCardState::kConfirmed, "Steal Neutral Pieces And Return", false, true));
    lv_obj_set_size(card.object(), 436, 63);
    lv_obj_update_layout(lv_screen_active());
    lv_area_t card_a, key_a, value_a;
    lv_obj_get_coords(card.object(), &card_a);
    lv_obj_get_coords(card.key_label(), &key_a);
    lv_obj_get_coords(card.value_label(), &value_a);
    TEST_ASSERT_TRUE(key_a.x2 <= card_a.x2 && value_a.x2 <= card_a.x2);
    TEST_ASSERT_TRUE(key_a.x1 >= card_a.x1 && value_a.x1 >= card_a.x1);
    TEST_ASSERT_EQUAL_INT((int)LV_LABEL_LONG_MODE_DOTS,
                          (int)lv_label_get_long_mode(card.value_label()));
    TEST_ASSERT_EQUAL_INT((int)LV_LABEL_LONG_MODE_DOTS,
                          (int)lv_label_get_long_mode(card.key_label()));
    // The label shows a cut copy ending in dots (LVGL cuts its own copy in place); what the widget
    // writes back comes from the model, never from the label.
    const char *shown_text = lv_label_get_text(card.value_label());
    TEST_ASSERT_EQUAL_INT(0, std::strncmp(shown_text, "Steal", 5));
    TEST_ASSERT_LESS_THAN_size_t(std::strlen("Steal Neutral Pieces And Return"),
                                 std::strlen(shown_text));
    TEST_ASSERT_EQUAL_STRING("...", shown_text + std::strlen(shown_text) - 3);
  }
  lv_obj_delete(host);
}

// BEHAVIOR: PAGE-025
static void test_the_default_tag_gives_way_to_the_value_when_the_card_is_too_narrow_for_it(void) {
  lv_obj_t *host = make_card_host(456, 100);
  {
    LVSelectableCard card(host, "Pass", nullptr, nullptr);
    lv_obj_set_size(card.object(), 130, 63);
    lv_obj_update_layout(lv_screen_active());
    card.show(card_of(SelectableCardState::kDefault, "NEUTRAL", false, true, true));
    TEST_ASSERT_FALSE_MESSAGE(shown(card.marker_label()), "no room for the word 'default'");
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.value_label(), LV_PART_MAIN),
                              lv_theme_canary::text_secondary()));
    // Grown wide again: the tag returns.
    lv_obj_set_size(card.object(), 300, 63);
    lv_obj_update_layout(lv_screen_active());
    TEST_ASSERT_TRUE(shown(card.marker_label()));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(card.value_label(), LV_PART_MAIN),
                              lv_theme_canary::text_primary()));
  }
  lv_obj_delete(host);
}

// ============================================================================
// The click guard on a card (R1 swipe, R3 dark wake)
// ============================================================================

namespace {

int g_card_clicks = 0;

void count_if_accepted(lv_event_t *e) {
  if (lv_click_guard_accept(e)) {
    ++g_card_clicks;
  }
}

bool g_dark = false;
bool dark_source() {
  return g_dark;
}

}  // namespace

// BEHAVIOR: PAGE-031
static void test_a_tap_on_a_card_clicks_but_a_swipe_that_starts_and_ends_on_it_does_not(void) {
  g_card_clicks = 0;
  lv_obj_t *host = make_card_host(456, 100);
  {
    LVSelectableCard card(host, "Auto Selectable", count_if_accepted, nullptr);
    lv_obj_set_size(card.object(), 436, 64);
    lv_obj_set_pos(card.object(), 10, 10);
    lv_obj_update_layout(lv_screen_active());
    const lv_point_t c = center_of(card.object());

    tap(c.x, c.y);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_card_clicks, "a plain tap must click");

    // A finger roll under the tap limit still clicks.
    touch_down(c.x, c.y);
    touch_move(c.x + 12, c.y + 8);
    touch_up();
    TEST_ASSERT_EQUAL_INT(2, g_card_clicks);

    // Swipes that start and end on the card (LVGL would send CLICKED: the page does not scroll).
    drag(c.x - 90, c.y, c.x + 90, c.y);     // right, 180 px
    drag(c.x + 90, c.y, c.x - 90, c.y);     // left
    drag(c.x, c.y - 20, c.x, c.y + 20, 4);  // 40 px vertical: not a tap (>= 24)
    drag(c.x - 30, c.y, c.x + 40, c.y, 5);  // 70 px, a slow slide
    TEST_ASSERT_EQUAL_INT_MESSAGE(2, g_card_clicks, "a swipe over the card clicked it");

    // Back to a tap: not stuck.
    tap(c.x, c.y);
    TEST_ASSERT_EQUAL_INT(3, g_card_clicks);
  }
  lv_obj_delete(host);
}

// BEHAVIOR: PAGE-031
static void test_a_synthetic_click_with_no_pointer_is_accepted(void) {
  g_card_clicks = 0;
  lv_obj_t *host = make_card_host(456, 100);
  {
    LVSelectableCard card(host, "Auto Selectable", count_if_accepted, nullptr);
    // Even after a real swipe left stale state behind.
    const lv_point_t c = center_of(card.object());
    drag(c.x - 90, c.y, c.x + 90, c.y);
    lv_obj_send_event(card.object(), LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL_INT(1, g_card_clicks);
  }
  lv_obj_delete(host);
}

// BEHAVIOR: PAGE-032
static void test_a_touch_that_only_woke_a_dark_screen_never_clicks_a_card(void) {
  g_card_clicks = 0;
  lv_obj_t *host = make_card_host(456, 100);
  {
    LVSelectableCard card(host, "Auto Selectable", count_if_accepted, nullptr);
    lv_obj_set_size(card.object(), 436, 64);
    lv_obj_update_layout(lv_screen_active());
    const lv_point_t c = center_of(card.object());

    lv_click_guard_set_dark_touch_source(dark_source);
    g_dark = true;
    tap(c.x, c.y);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_card_clicks, "a dark-wake touch clicked the card");
    g_dark = false;  // the screen is lit for the next touch
    tap(c.x, c.y);
    TEST_ASSERT_EQUAL_INT(1, g_card_clicks);
    g_dark = true;  // dark again
    tap(c.x, c.y);
    TEST_ASSERT_EQUAL_INT(1, g_card_clicks);
    // Without a source registered (the LCD147, host builds), the screen is never dark.
    lv_click_guard_set_dark_touch_source(nullptr);
    tap(c.x, c.y);
    TEST_ASSERT_EQUAL_INT(2, g_card_clicks);
  }
  g_dark = false;
  lv_obj_delete(host);
}

// BEHAVIOR: PAGE-032
static void test_a_dark_wake_touch_never_selects_a_row_or_closes_the_picker(void) {
  Recorder r;
  const SelectableOptions opts = make_options(3);
  LVSelectablePicker picker(listener_for(&r), model_for(opts));
  lv_click_guard_set_dark_touch_source(dark_source);
  g_dark = true;
  tap_on(picker.row(1));
  tap_on(picker.close_button());
  g_dark = false;
  TEST_ASSERT_TRUE(r.rows.empty());
  TEST_ASSERT_EQUAL_INT(0, r.closes);
  tap_on(picker.row(1));
  TEST_ASSERT_EQUAL_size_t(1, r.rows.size());
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_framebuffer.assign(456 * 280, 0);
  g_display = lv_display_create(456, 280);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(g_display, flush_cb);
  lv_obj_add_style(lv_screen_active(), &lv_theme_canary::screen_style(), 0);
  lv_obj_remove_flag(lv_screen_active(), LV_OBJ_FLAG_SCROLLABLE);

  g_pointer = lv_indev_create();
  lv_indev_set_type(g_pointer, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(g_pointer, pointer_read);
  lv_timer_set_period(lv_indev_get_read_timer(g_pointer), 10);

  // Something already on the top layer, as the page indicator is in the firmware.
  g_indicator = lv_obj_create(lv_layer_top());
  lv_obj_remove_flag(g_indicator, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(g_indicator, 40, 20);

  UNITY_BEGIN();
  RUN_TEST(test_the_layout_follows_the_displays_short_side);
  RUN_TEST(test_the_overlay_is_opaque_full_screen_and_above_the_page_indicator);
  RUN_TEST(test_a_touch_on_the_overlay_never_reaches_the_screen_below);
  RUN_TEST(test_the_content_sits_inside_the_safe_area_with_a_header_and_48_px_rows);
  RUN_TEST(test_rows_carry_the_options_exact_text_in_the_robots_order);
  RUN_TEST(test_the_picker_opens_scrolled_to_the_current_option);
  RUN_TEST(test_with_nothing_selected_the_picker_opens_at_the_top);
  RUN_TEST(test_a_few_options_do_not_scroll_and_many_do_with_a_thin_scrollbar);
  RUN_TEST(test_a_half_row_peeks_to_signal_there_is_more_to_scroll);
  RUN_TEST(test_the_selected_row_is_accent_dark_with_a_check_and_the_default_is_tagged);
  RUN_TEST(test_an_unconfirmed_selection_is_warning_text_with_a_hollow_ring_not_a_check);
  RUN_TEST(test_the_chosen_row_flashes_and_the_look_follows_updates_without_rebuilding_rows);
  RUN_TEST(test_a_tap_on_a_row_reports_that_row);
  RUN_TEST(test_every_row_of_a_full_list_can_be_tapped_after_scrolling_to_it);
  RUN_TEST(test_a_drag_scrolls_the_list_and_never_selects_a_row);
  RUN_TEST(test_a_drag_on_a_list_too_short_to_scroll_still_never_selects);
  RUN_TEST(test_the_close_button_reports_a_close_and_is_not_a_row);
  RUN_TEST(test_a_tap_on_the_bare_overlay_does_nothing_but_count_as_a_touch);
  RUN_TEST(test_holding_a_finger_down_keeps_counting_as_touch);
  RUN_TEST(test_destroying_the_picker_leaves_nothing_on_the_top_layer_and_no_callbacks);
  RUN_TEST(test_a_picker_whose_overlay_was_deleted_elsewhere_is_safe_to_use_and_destroy);
  RUN_TEST(test_a_listener_may_delete_the_picker_from_inside_its_own_callback);
  RUN_TEST(test_an_options_change_rebuilds_the_rows_and_keeps_the_scroll_position);
  RUN_TEST(test_an_empty_option_list_builds_an_empty_picker_without_crashing);
  RUN_TEST(test_a_display_rotation_while_open_relays_the_overlay_out_and_it_keeps_working);
  RUN_TEST(test_sixteen_long_rows_stay_within_a_small_share_of_the_lvgl_pool_and_free_it_all);
  RUN_TEST(test_the_picker_object_lives_in_the_lvgl_pool_not_the_c_heap);
  RUN_TEST(test_the_small_display_gets_44_px_rows_no_header_and_a_close_row);
  RUN_TEST(test_the_card_shows_each_state_the_way_the_spec_says);
  RUN_TEST(test_a_check_after_the_default_tag_is_the_accent_color);
  RUN_TEST(test_a_narrow_card_stacks_the_key_over_the_value_and_a_wide_one_keeps_them_in_a_row);
  RUN_TEST(test_a_long_value_and_key_end_in_dots_and_never_leave_the_card);
  RUN_TEST(test_the_default_tag_gives_way_to_the_value_when_the_card_is_too_narrow_for_it);
  RUN_TEST(test_a_tap_on_a_card_clicks_but_a_swipe_that_starts_and_ends_on_it_does_not);
  RUN_TEST(test_a_synthetic_click_with_no_pointer_is_accepted);
  RUN_TEST(test_a_touch_that_only_woke_a_dark_screen_never_clicks_a_card);
  RUN_TEST(test_a_dark_wake_touch_never_selects_a_row_or_closes_the_picker);
  return UNITY_END();
}
