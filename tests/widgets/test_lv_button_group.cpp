// The Selectable button group's LVGL presentation (LVButtonGroup) against a REAL LVGL display,
// with a scripted touch pointer: one button per option in the robot's order, equal stretch in both
// orientations, the horizontal / vertical flow and its re-flow on a display rotation (same objects,
// no rebuild), where the key label sits (left of a one-row group, in a strip above anything taller
// and above everything in portrait), every state (selected, our unconfirmed choice, the default
// marker, a value that is not an option, no options, too many, not announced, dimmed), tiny sizes
// (no crash, no negative size), ellipsis, taps that report the right index (also on the button that
// is already selected), a swipe that starts on a button never selecting, a touch that only woke a
// dark screen never selecting, and teardown.
//
// The widget's NT4 side (publish, tap guard, unconfirmed state) is tested in
// tests/pages/test_page_activation_memory.cpp; the golden scenes pin the picture
// (tools/lv_preview/golden_render.cpp).
//
// BEHAVIOR: PAGE-034, PAGE-031, PAGE-032 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_button_group.h"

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
void drag(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int steps = 8) {
  touch_down(x0, y0);
  for (int i = 1; i <= steps; ++i) {
    touch_move(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
  }
  touch_up();
}

lv_area_t coords_of(lv_obj_t *obj) {
  lv_obj_update_layout(lv_screen_active());
  lv_area_t a;
  lv_obj_get_coords(obj, &a);
  return a;
}

lv_point_t center_of(lv_obj_t *obj) {
  const lv_area_t a = coords_of(obj);
  return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}

int32_t width_of(lv_obj_t *obj) {
  const lv_area_t a = coords_of(obj);
  return lv_area_get_width(&a);
}
int32_t height_of(lv_obj_t *obj) {
  const lv_area_t a = coords_of(obj);
  return lv_area_get_height(&a);
}

bool color_is(lv_color_t a, lv_color_t b) {
  return lv_color_eq(a, b);
}
bool shown(lv_obj_t *obj) {
  return obj != nullptr && !lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

// ---- a recorder for taps ---------------------------------------------------------------------

struct Recorder {
  std::vector<size_t> taps;
};
void on_button(void *user, size_t index) {
  static_cast<Recorder *>(user)->taps.push_back(index);
}

SelectableOptions make_options(std::initializer_list<const char *> items) {
  SelectableOptions o;
  for (const char *item : items) {
    o.add(item);
  }
  return o;
}

LVButtonGroupModel model_for(const SelectableOptions &o, int selected = -1, int def = -1,
                             bool unconfirmed = false, int flash = -1, bool dimmed = false) {
  LVButtonGroupModel m;
  m.options = &o;
  m.selected = selected;
  m.default_index = def;
  m.unconfirmed = unconfirmed;
  m.flash = flash;
  m.dimmed = dimmed;
  return m;
}

// A host of a fixed size at (10, 10) on the screen for a group to be sized to (the page manager's
// grid cell, in the firmware).
lv_obj_t *make_host(int32_t w, int32_t h) {
  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(host);
  lv_obj_remove_flag(host,
                     static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
  lv_obj_set_pos(host, 10, 10);
  lv_obj_set_size(host, w, h);
  return host;
}

// A group in a host of w x h, with a recorder for its taps.
struct Fixture {
  lv_obj_t *host;
  Recorder rec;
  LVButtonGroup *group;

  Fixture(int32_t w, int32_t h, const char *key = "Pass Selectable") {
    host = make_host(w, h);
    group = new LVButtonGroup(host, key, on_button, &rec);
    lv_obj_set_size(group->object(), w, h);
  }
  ~Fixture() {
    delete group;
    lv_obj_delete(host);
  }
  Fixture(const Fixture &) = delete;
  Fixture &operator=(const Fixture &) = delete;
};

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
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, lv_obj_get_child_count(lv_screen_active()),
                                   "a test left an object on the screen");
}

// ============================================================================
// Buttons, order and stretch
// ============================================================================

// BEHAVIOR: PAGE-034
static void test_one_button_per_option_in_the_robots_order_carrying_the_option_text(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Zebra", "Apple", "Mango"});
  f.group->show(model_for(opts));
  TEST_ASSERT_EQUAL_size_t(3, f.group->button_count());
  const char *expect[] = {"Zebra", "Apple", "Mango"};  // never sorted
  int32_t last_x = -1;
  for (size_t i = 0; i < 3; ++i) {
    TEST_ASSERT_NOT_NULL(f.group->button(i));
    TEST_ASSERT_EQUAL_STRING(expect[i], lv_label_get_text(f.group->text_label(i)));
    const lv_area_t a = coords_of(f.group->button(i));
    TEST_ASSERT_TRUE_MESSAGE(a.x1 > last_x, "buttons are not left to right in option order");
    last_x = a.x1;
  }
  TEST_ASSERT_NULL(f.group->button(3));
}

// BEHAVIOR: PAGE-034
static void test_the_buttons_are_equal_and_fill_the_whole_group_in_landscape(void) {
  for (size_t n = 1; n <= 4; ++n) {
    Fixture f(436, 129);
    SelectableOptions opts;
    for (size_t i = 0; i < n; ++i) {
      char name[16];
      std::snprintf(name, sizeof(name), "Opt %u", static_cast<unsigned>(i));
      opts.add(name);
    }
    f.group->show(model_for(opts));
    TEST_ASSERT_FALSE(f.group->vertical());
    const lv_area_t group = coords_of(f.group->group());
    int32_t first_w = width_of(f.group->button(0));
    const lv_area_t first = coords_of(f.group->button(0));
    const lv_area_t last = coords_of(f.group->button(n - 1));
    TEST_ASSERT_INT32_WITHIN_MESSAGE(1, group.x1, first.x1,
                                     "the first button does not start at the group's edge");
    TEST_ASSERT_INT32_WITHIN_MESSAGE(1, group.x2, last.x2,
                                     "the last button does not end at the group's edge");
    for (size_t i = 0; i < n; ++i) {
      TEST_ASSERT_INT32_WITHIN_MESSAGE(1, first_w, width_of(f.group->button(i)),
                                       "unequal button widths");
      TEST_ASSERT_EQUAL_INT32_MESSAGE(lv_area_get_height(&group), height_of(f.group->button(i)),
                                      "a button does not fill the group's height");
    }
  }
}

// BEHAVIOR: PAGE-034
static void test_in_portrait_the_buttons_stack_one_per_row_top_to_bottom_filling_the_group(void) {
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
  run(50);
  TEST_ASSERT_EQUAL_INT32(280, lv_display_get_horizontal_resolution(g_display));
  for (size_t n = 1; n <= 4; ++n) {
    Fixture f(260, 217);
    SelectableOptions opts;
    for (size_t i = 0; i < n; ++i) {
      char name[16];
      std::snprintf(name, sizeof(name), "Opt %u", static_cast<unsigned>(i));
      opts.add(name);
    }
    f.group->show(model_for(opts));
    TEST_ASSERT_TRUE(f.group->vertical());
    const lv_area_t group = coords_of(f.group->group());
    const lv_area_t first = coords_of(f.group->button(0));
    const lv_area_t last = coords_of(f.group->button(n - 1));
    TEST_ASSERT_INT32_WITHIN(1, group.y1, first.y1);
    TEST_ASSERT_INT32_WITHIN(1, group.y2, last.y2);
    int32_t last_y = -1;
    const int32_t first_h = height_of(f.group->button(0));
    for (size_t i = 0; i < n; ++i) {
      const lv_area_t a = coords_of(f.group->button(i));
      TEST_ASSERT_TRUE_MESSAGE(a.y1 > last_y, "buttons are not top to bottom in option order");
      last_y = a.y1;
      TEST_ASSERT_INT32_WITHIN_MESSAGE(1, first_h, height_of(f.group->button(i)),
                                       "unequal button heights");
      TEST_ASSERT_EQUAL_INT32_MESSAGE(lv_area_get_width(&group), width_of(f.group->button(i)),
                                      "a button does not span the group's width");
    }
  }
}

// BEHAVIOR: PAGE-034
static void test_a_rotation_re_flows_the_same_buttons_without_rebuilding_them(void) {
  Fixture f(260, 217);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 1));
  TEST_ASSERT_FALSE(f.group->vertical());  // 456x280 landscape display
  lv_obj_t *before[3] = {f.group->button(0), f.group->button(1), f.group->button(2)};
  lv_obj_t *root = f.group->object();
  lv_obj_t *key = f.group->key_label();

  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
  run(50);
  TEST_ASSERT_TRUE(f.group->vertical());
  TEST_ASSERT_EQUAL_PTR(root, f.group->object());
  TEST_ASSERT_EQUAL_PTR(key, f.group->key_label());
  for (size_t i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL_PTR_MESSAGE(before[i], f.group->button(i), "a rotation rebuilt the buttons");
  }
  const lv_area_t a0 = coords_of(f.group->button(0));
  const lv_area_t a1 = coords_of(f.group->button(1));
  TEST_ASSERT_TRUE(a1.y1 > a0.y1);
  TEST_ASSERT_EQUAL_INT32(a0.x1, a1.x1);

  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_270);  // the other portrait hold
  run(50);
  TEST_ASSERT_TRUE(f.group->vertical());

  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_180);  // the other landscape hold
  run(50);
  TEST_ASSERT_FALSE(f.group->vertical());
  const lv_area_t b0 = coords_of(f.group->button(0));
  const lv_area_t b1 = coords_of(f.group->button(1));
  TEST_ASSERT_TRUE(b1.x1 > b0.x1);
  TEST_ASSERT_EQUAL_INT32(b0.y1, b1.y1);
  // The selection survived the trips.
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(f.group->button(1), LV_PART_MAIN),
                            lv_theme_canary::accent_dark()));
}

// ============================================================================
// The key label
// ============================================================================

// BEHAVIOR: PAGE-034
static void test_a_one_row_group_puts_its_key_at_the_left_with_the_buttons_filling_the_rest(void) {
  Fixture f(436, 63);
  const SelectableOptions opts = make_options({"Floor", "Source"});
  f.group->show(model_for(opts));
  TEST_ASSERT_FALSE(f.group->key_above());
  TEST_ASSERT_EQUAL_STRING("Pass Selectable", lv_label_get_text(f.group->key_label()));
  const lv_area_t key = coords_of(f.group->key_label());
  const lv_area_t group = coords_of(f.group->group());
  const lv_area_t root = coords_of(f.group->object());
  TEST_ASSERT_TRUE_MESSAGE(key.x2 < group.x1, "the key is not left of the buttons");
  TEST_ASSERT_TRUE(key.y1 >= root.y1 && key.y2 <= root.y2);
  TEST_ASSERT_INT32_WITHIN(1, root.x2, group.x2);  // the buttons reach the right edge
  TEST_ASSERT_EQUAL_INT32(root.y1, group.y1);      // and the full height
  TEST_ASSERT_EQUAL_INT32(root.y2, group.y2);
  TEST_ASSERT_TRUE_MESSAGE(
      lv_area_get_width(&key) <= 436 * lv_button_group::kInlineKeyMaxPercent / 100 + 1,
      "the key takes more than its share of the row");
}

// BEHAVIOR: PAGE-034
static void test_a_group_two_rows_tall_has_a_key_strip_above_the_buttons(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Floor", "Source"});
  f.group->show(model_for(opts));
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_TRUE(f.group->key_above());
  const lv_area_t key = coords_of(f.group->key_label());
  const lv_area_t group = coords_of(f.group->group());
  const lv_area_t root = coords_of(f.group->object());
  TEST_ASSERT_TRUE_MESSAGE(key.y2 < group.y1, "the key strip is not above the buttons");
  TEST_ASSERT_EQUAL_INT32(root.x1, key.x1);
  TEST_ASSERT_EQUAL_INT32(root.y1, key.y1);
  TEST_ASSERT_TRUE_MESSAGE(lv_area_get_height(&key) <= 20, "the strip is not a small strip");
  TEST_ASSERT_EQUAL_INT32(root.x1, group.x1);
  TEST_ASSERT_INT32_WITHIN(1, root.y2, group.y2);
  // The strip's font is Montserrat 16 (14 or 16) in the secondary text color.
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_16,
                        lv_obj_get_style_text_font(f.group->key_label(), LV_PART_MAIN));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(f.group->key_label(), LV_PART_MAIN),
                            lv_theme_canary::text_secondary()));
}

// BEHAVIOR: PAGE-034
static void test_the_key_flips_between_inline_and_strip_when_the_widget_is_resized(void) {
  Fixture f(436, 63);
  const SelectableOptions opts = make_options({"A", "B", "C"});
  f.group->show(model_for(opts));
  TEST_ASSERT_FALSE(f.group->key_above());
  lv_obj_t *b0 = f.group->button(0);
  lv_obj_set_size(f.group->object(), 436, 129);
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_TRUE(f.group->key_above());
  lv_obj_set_size(f.group->object(), 436, 40);
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_FALSE(f.group->key_above());
  TEST_ASSERT_EQUAL_PTR_MESSAGE(b0, f.group->button(0), "a resize rebuilt the buttons");
}

// BEHAVIOR: PAGE-034
static void test_in_portrait_a_group_is_vertical_with_the_key_at_the_top_when_it_has_the_height(
    void) {
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
  run(50);
  Fixture f(260, 129);  // room to stack two buttons under the key
  const SelectableOptions opts = make_options({"Floor", "Source"});
  f.group->show(model_for(opts));
  TEST_ASSERT_TRUE(f.group->vertical());
  TEST_ASSERT_TRUE(f.group->key_above());
  const lv_area_t key = coords_of(f.group->key_label());
  const lv_area_t group = coords_of(f.group->group());
  TEST_ASSERT_TRUE(key.y2 < group.y1);
}

// BEHAVIOR: PAGE-034
static void test_in_portrait_a_short_group_runs_horizontally_rather_than_crushing_its_buttons(
    void) {
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
  run(50);
  Fixture f(260, 63);  // stacking two buttons here would leave them 18 px tall
  const SelectableOptions opts = make_options({"Floor", "Source"});
  f.group->show(model_for(opts));
  lv_obj_update_layout(lv_screen_active());  // the size takes effect, as on the next LVGL refresh
  TEST_ASSERT_FALSE(f.group->vertical());
  TEST_ASSERT_FALSE(f.group->too_small());
  const lv_area_t b0 = coords_of(f.group->button(0));
  const lv_area_t b1 = coords_of(f.group->button(1));
  TEST_ASSERT_TRUE(b1.x1 > b0.x1);
  TEST_ASSERT_TRUE_MESSAGE(b0.y2 - b0.y1 >= lv_button_group::kMinButtonHeightPx,
                           "the buttons are crushed");
}

// BEHAVIOR: PAGE-034
static void test_a_group_with_no_room_either_way_says_too_small_and_recovers(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right", "Far"});
  f.group->show(model_for(opts));
  TEST_ASSERT_FALSE(f.group->too_small());
  lv_obj_set_size(f.group->object(), 120,
                  40);  // four buttons cannot be 48 px wide in 120 px, or 22 px tall stacked
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_TRUE(f.group->too_small());
  TEST_ASSERT_FALSE(shown(f.group->group()));
  TEST_ASSERT_EQUAL_STRING("Too small", lv_label_get_text(f.group->message_label()));
  lv_obj_set_size(f.group->object(), 436, 129);  // back to a size with room: the buttons return
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_FALSE(f.group->too_small());
  TEST_ASSERT_TRUE(shown(f.group->group()));
  TEST_ASSERT_EQUAL_size_t(4, f.group->button_count());
}

// BEHAVIOR: PAGE-034
static void test_a_long_key_ends_in_dots_and_stays_inside_the_widget(void) {
  Fixture f(436, 63, "A Rather Long Tunable Name That Cannot Possibly Fit In A Third Of A Row");
  const SelectableOptions opts = make_options({"A", "B"});
  f.group->show(model_for(opts));
  TEST_ASSERT_EQUAL_INT(LV_LABEL_LONG_MODE_DOTS, lv_label_get_long_mode(f.group->key_label()));
  const lv_area_t key = coords_of(f.group->key_label());
  const lv_area_t root = coords_of(f.group->object());
  TEST_ASSERT_TRUE(key.x2 <= root.x2);
  TEST_ASSERT_TRUE(lv_area_get_width(&key) <=
                   436 * lv_button_group::kInlineKeyMaxPercent / 100 + 1);
}

// ============================================================================
// States
// ============================================================================

// BEHAVIOR: PAGE-034
static void test_the_selected_button_is_accent_dark_with_a_check_and_the_others_are_plain(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 1));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(f.group->button(1), LV_PART_MAIN),
                            lv_theme_canary::accent_dark()));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(f.group->button(1), LV_PART_MAIN),
                            lv_theme_canary::text_on_accent_dark()));
  TEST_ASSERT_NOT_NULL(f.group->mark(1));
  TEST_ASSERT_EQUAL_STRING(LV_SYMBOL_OK, lv_label_get_text(f.group->mark(1)));
  for (size_t i : {size_t{0}, size_t{2}}) {
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(f.group->button(i), LV_PART_MAIN),
                              lv_theme_canary::surface()));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_border_color(f.group->button(i), LV_PART_MAIN),
                              lv_theme_canary::divider()));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(f.group->button(i), LV_PART_MAIN),
                              lv_theme_canary::text_primary()));
    TEST_ASSERT_NULL(f.group->mark(i));
  }
}

// BEHAVIOR: PAGE-034
static void test_an_unconfirmed_choice_is_warning_text_with_a_hollow_ring_not_a_check(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 2, -1, /*unconfirmed=*/true));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(f.group->button(2), LV_PART_MAIN),
                            lv_theme_canary::warning()));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(f.group->button(2), LV_PART_MAIN),
                            lv_theme_canary::surface()));
  lv_obj_t *ring = f.group->mark(2);
  TEST_ASSERT_NOT_NULL(ring);
  TEST_ASSERT_FALSE(
      lv_obj_check_type(ring, &lv_label_class));  // a bordered circle, not the check glyph
  TEST_ASSERT_EQUAL_INT32(LV_RADIUS_CIRCLE, lv_obj_get_style_radius(ring, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(ring, LV_PART_MAIN));
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_border_color(ring, LV_PART_MAIN), lv_theme_canary::warning()));
  // The robot confirming moves it back to the check.
  f.group->show(model_for(opts, 2, -1, false));
  TEST_ASSERT_TRUE(lv_obj_check_type(f.group->mark(2), &lv_label_class));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(f.group->button(2), LV_PART_MAIN),
                            lv_theme_canary::accent_dark()));
}

// BEHAVIOR: PAGE-034
static void test_the_robots_default_gets_a_dot_unless_it_is_the_selected_button(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 2, 0));  // Right selected, Left is the default
  TEST_ASSERT_NOT_NULL(f.group->default_dot(0));
  TEST_ASSERT_NULL(f.group->default_dot(1));
  TEST_ASSERT_NULL(f.group->default_dot(2));
  f.group->show(
      model_for(opts, 0, 0));  // the default itself is selected: no dot, the check says it
  TEST_ASSERT_NULL(f.group->default_dot(0));
  TEST_ASSERT_NOT_NULL(f.group->mark(0));
  f.group->show(model_for(opts, -1, 1));  // nothing selected (value not in options): the dot stays
  TEST_ASSERT_NOT_NULL(f.group->default_dot(1));
  for (size_t i = 0; i < 3; ++i) {
    TEST_ASSERT_NULL(f.group->mark(i));
    TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(f.group->button(i), LV_PART_MAIN),
                              lv_theme_canary::surface()));
  }
}

// BEHAVIOR: PAGE-034
static void test_a_flashed_button_is_drawn_accent_for_a_moment_and_restyled_without_a_rebuild(
    void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 0));
  lv_obj_t *b1 = f.group->button(1);
  f.group->show(model_for(opts, 0, -1, false, /*flash=*/1));
  TEST_ASSERT_EQUAL_PTR(b1, f.group->button(1));
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_bg_color(b1, LV_PART_MAIN), lv_theme_canary::accent()));
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_text_color(b1, LV_PART_MAIN), lv_theme_canary::background()));
  f.group->show(model_for(opts, 1, -1, true, -1));
  TEST_ASSERT_TRUE(
      color_is(lv_obj_get_style_text_color(b1, LV_PART_MAIN), lv_theme_canary::warning()));
}

// BEHAVIOR: PAGE-034
static void test_a_dimmed_group_is_faded_and_asserts_nothing(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 1, 0, false, -1, /*dimmed=*/true));
  for (size_t i = 0; i < 3; ++i) {
    TEST_ASSERT_NULL_MESSAGE(f.group->mark(i), "a dimmed group still shows a glyph");
    TEST_ASSERT_NULL(f.group->default_dot(i));
    TEST_ASSERT_EQUAL_INT(LV_OPA_60, lv_obj_get_style_text_opa(f.group->button(i), LV_PART_MAIN));
  }
  TEST_ASSERT_EQUAL_INT(LV_OPA_60, lv_obj_get_style_text_opa(f.group->key_label(), LV_PART_MAIN));
  // Lit again: glyphs and full opacity come back.
  f.group->show(model_for(opts, 1, 0, false, -1, false));
  TEST_ASSERT_NOT_NULL(f.group->mark(1));
  TEST_ASSERT_NOT_NULL(f.group->default_dot(0));
  TEST_ASSERT_EQUAL_INT(LV_OPA_COVER, lv_obj_get_style_text_opa(f.group->button(1), LV_PART_MAIN));
}

// ============================================================================
// Messages instead of buttons
// ============================================================================

// BEHAVIOR: PAGE-034
static void test_a_message_replaces_the_buttons_and_nothing_is_tappable(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center"});
  f.group->show(model_for(opts, 0));
  TEST_ASSERT_EQUAL_size_t(2, f.group->button_count());
  TEST_ASSERT_TRUE(shown(f.group->group()));

  LVButtonGroupModel message;
  message.message = "Too many options (5)";
  message.message_is_warning = true;
  f.group->show(message);
  TEST_ASSERT_TRUE(f.group->message_mode());
  TEST_ASSERT_EQUAL_size_t(0, f.group->button_count());
  TEST_ASSERT_FALSE(shown(f.group->group()));
  TEST_ASSERT_TRUE(shown(f.group->message_label()));
  TEST_ASSERT_EQUAL_STRING("Too many options (5)", lv_label_get_text(f.group->message_label()));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(f.group->message_label(), LV_PART_MAIN),
                            lv_theme_canary::warning()));
  // Nothing at the old buttons' places reports a tap.
  tap(center_of(f.group->object()).x, center_of(f.group->object()).y);
  TEST_ASSERT_TRUE(f.rec.taps.empty());

  message.message = "no options";
  message.message_is_warning = false;
  f.group->show(message);
  TEST_ASSERT_EQUAL_STRING("no options", lv_label_get_text(f.group->message_label()));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_text_color(f.group->message_label(), LV_PART_MAIN),
                            lv_theme_canary::text_secondary()));
  // The message is the card look: a raised surface, the key above it.
  TEST_ASSERT_EQUAL_INT(LV_OPA_COVER, lv_obj_get_style_bg_opa(f.group->object(), LV_PART_MAIN));

  // Options arriving swap the buttons back in.
  f.group->show(model_for(opts, 1));
  TEST_ASSERT_FALSE(f.group->message_mode());
  TEST_ASSERT_FALSE(shown(f.group->message_label()));
  TEST_ASSERT_TRUE(shown(f.group->group()));
  TEST_ASSERT_EQUAL_size_t(2, f.group->button_count());
  TEST_ASSERT_EQUAL_INT(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(f.group->object(), LV_PART_MAIN));
}

// BEHAVIOR: PAGE-034
static void test_a_model_without_options_or_message_shows_dashes(void) {
  Fixture f(436, 63);
  LVButtonGroupModel nothing;
  f.group->show(nothing);
  TEST_ASSERT_TRUE(f.group->message_mode());
  TEST_ASSERT_EQUAL_STRING("--", lv_label_get_text(f.group->message_label()));
  TEST_ASSERT_EQUAL_size_t(0, f.group->button_count());
}

// BEHAVIOR: PAGE-034
static void test_a_message_fits_a_one_row_widget_and_a_portrait_one(void) {
  for (int rotated = 0; rotated < 2; ++rotated) {
    if (rotated != 0) {
      lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
      run(50);
    }
    Fixture f(rotated != 0 ? 260 : 436, 63);
    LVButtonGroupModel message;
    message.message = "Too many options (16+)";
    f.group->show(message);
    const lv_area_t root = coords_of(f.group->object());
    const lv_area_t key = coords_of(f.group->key_label());
    const lv_area_t text = coords_of(f.group->message_label());
    TEST_ASSERT_TRUE(key.y1 >= root.y1);
    TEST_ASSERT_TRUE(text.y2 <= root.y2);
    TEST_ASSERT_TRUE(text.x1 >= root.x1 && text.x2 <= root.x2);
    TEST_ASSERT_TRUE(key.y2 <= text.y1 + 1);
  }
}

// ============================================================================
// Tiny sizes, ellipsis, fonts
// ============================================================================

// BEHAVIOR: PAGE-034
static void test_tiny_sizes_never_crash_or_produce_negative_sizes(void) {
  const int32_t sizes[][2] = {{436, 20}, {436, 8}, {60, 63}, {30, 30},
                              {12, 12},  {4, 4},   {0, 0},   {260, 30}};
  for (int rotated = 0; rotated < 2; ++rotated) {
    if (rotated != 0) {
      lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
      run(50);
    }
    for (const auto &size : sizes) {
      Fixture f(size[0], size[1]);
      const SelectableOptions opts =
          make_options({"Three Piece Right", "B", "Center Of The Field", "D"});
      f.group->show(model_for(opts, 0, 1, true, 2));
      lv_obj_update_layout(lv_screen_active());
      lv_timer_handler();
      TEST_ASSERT_EQUAL_size_t(4, f.group->button_count());
      for (size_t i = 0; i < 4; ++i) {
        const lv_area_t a = coords_of(f.group->button(i));
        TEST_ASSERT_TRUE_MESSAGE(lv_area_get_width(&a) >= 0, "a button has a negative width");
        TEST_ASSERT_TRUE_MESSAGE(lv_area_get_height(&a) >= 0, "a button has a negative height");
      }
      lv_area_t key = coords_of(f.group->key_label());
      TEST_ASSERT_TRUE(lv_area_get_width(&key) >= 0 && lv_area_get_height(&key) >= 0);
      // Message mode at the same size.
      LVButtonGroupModel message;
      message.message = "Too many options (5)";
      f.group->show(message);
      lv_obj_update_layout(lv_screen_active());
      // And back, and a rotation on top.
      f.group->show(model_for(opts));
      lv_display_set_rotation(g_display,
                              rotated != 0 ? LV_DISPLAY_ROTATION_0 : LV_DISPLAY_ROTATION_90);
      run(30);
      lv_display_set_rotation(g_display,
                              rotated != 0 ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
      run(30);
    }
  }
}

// BEHAVIOR: PAGE-034
static void test_a_long_option_ends_in_dots_inside_its_button_and_the_group_stays_equal(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options(
      {"Steal Neutral Pieces And Return", "B", "Three Piece Right", "Defense Only Mode"});
  f.group->show(model_for(opts));
  for (size_t i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL_INT(LV_LABEL_LONG_MODE_DOTS, lv_label_get_long_mode(f.group->text_label(i)));
    const lv_area_t button = coords_of(f.group->button(i));
    const lv_area_t text = coords_of(f.group->text_label(i));
    TEST_ASSERT_TRUE_MESSAGE(text.x1 >= button.x1 && text.x2 <= button.x2,
                             "text leaves its button");
  }
  TEST_ASSERT_INT32_WITHIN(1, width_of(f.group->button(0)), width_of(f.group->button(1)));
  // The long text got cut for display only: the label is shorter than the option, which the model
  // (and the owner that writes it) keeps whole.
  TEST_ASSERT_EQUAL_STRING("Steal Neutral Pieces And Return", opts.at(0));
}

// BEHAVIOR: PAGE-034
static void test_the_option_font_is_24_when_it_fits_else_20_and_smaller_as_buttons_get_shorter(
    void) {
  using lv_button_group::option_font_for;
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_24, option_font_for(60, 200, 150));
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_24, option_font_for(40, 150, 150));
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&lv_font_montserrat_20, option_font_for(60, 100, 150),
                                "too wide for 24");
  TEST_ASSERT_EQUAL_PTR_MESSAGE(&lv_font_montserrat_20, option_font_for(39, 400, 10),
                                "too short for 24");
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_20, option_font_for(28, 400, 10));
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_16, option_font_for(27, 400, 10));
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_16, option_font_for(22, 400, 10));
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_14, option_font_for(21, 400, 10));
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_14, option_font_for(0, 0, 0));
  TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_14, option_font_for(-5, -5, 0));
}

// BEHAVIOR: PAGE-034
static void test_the_widget_uses_the_big_font_for_short_options_and_the_medium_one_for_long_ones(
    void) {
  {
    Fixture f(436, 129);
    const SelectableOptions opts = make_options({"A", "B"});
    f.group->show(model_for(opts));
    lv_obj_update_layout(lv_screen_active());
    TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_24, f.group->option_font());
    TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_24,
                          lv_obj_get_style_text_font(f.group->button(0), LV_PART_MAIN));
  }
  {
    Fixture f(436, 129);
    const SelectableOptions opts = make_options({"Steal Neutral Pieces", "B", "C", "D"});
    f.group->show(model_for(opts));
    lv_obj_update_layout(lv_screen_active());
    TEST_ASSERT_EQUAL_PTR(&lv_font_montserrat_20, f.group->option_font());
  }
}

// ============================================================================
// Rebuild only when the list changes
// ============================================================================

// BEHAVIOR: PAGE-034
static void test_buttons_are_rebuilt_only_when_the_option_list_changes(void) {
  Fixture f(436, 129);
  const SelectableOptions three = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(three));
  lv_obj_t *b0 = f.group->button(0);
  f.group->show(model_for(three, 1, 0));  // selection / default: restyle only
  f.group->show(model_for(three, 2, 0, true));
  TEST_ASSERT_EQUAL_PTR(b0, f.group->button(0));
  TEST_ASSERT_EQUAL_size_t(3, f.group->button_count());

  const SelectableOptions renamed = make_options({"Left", "Middle", "Right"});
  f.group->show(model_for(renamed));
  TEST_ASSERT_EQUAL_STRING("Middle", lv_label_get_text(f.group->text_label(1)));
  const SelectableOptions two = make_options({"Left", "Right"});
  f.group->show(model_for(two));
  TEST_ASSERT_EQUAL_size_t(2, f.group->button_count());
  const SelectableOptions four = make_options({"A", "B", "C", "D"});
  f.group->show(model_for(four, 3));
  TEST_ASSERT_EQUAL_size_t(4, f.group->button_count());
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(f.group->button(3), LV_PART_MAIN),
                            lv_theme_canary::accent_dark()));
}

// BEHAVIOR: PAGE-034
static void test_more_than_four_options_without_a_message_builds_four_buttons_and_never_crashes(
    void) {
  Fixture f(436, 129);
  const SelectableOptions six = make_options({"A", "B", "C", "D", "E", "F"});
  f.group->show(model_for(six, 5, 4));  // an index with no button: ignored
  TEST_ASSERT_EQUAL_size_t(4, f.group->button_count());
  TEST_ASSERT_NULL(f.group->button(4));
  // Indexes past the buttons in the model change nothing and never crash.
  f.group->show(model_for(six, 9, 9, true, 9));
  TEST_ASSERT_EQUAL_size_t(4, f.group->button_count());
}

// ============================================================================
// Taps
// ============================================================================

// BEHAVIOR: PAGE-034
static void test_a_tap_on_each_button_reports_its_index_in_both_orientations(void) {
  for (int rotated = 0; rotated < 2; ++rotated) {
    Fixture f(rotated != 0 ? 280 : 436, rotated != 0 ? 217 : 129);
    const SelectableOptions opts = make_options({"Left", "Center", "Right", "Far"});
    f.group->show(model_for(opts, 0));
    if (rotated != 0) {
      // The scripted pointer's coordinates are raw panel coordinates, which LVGL would rotate:
      // a synthetic click for the portrait hold, the same event a real tap ends in.
      lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
      run(50);
      for (size_t i = 0; i < 4; ++i) {
        lv_obj_send_event(f.group->button(i), LV_EVENT_CLICKED, nullptr);
      }
    } else {
      for (size_t i = 0; i < 4; ++i) {
        const lv_point_t c = center_of(f.group->button(i));
        tap(c.x, c.y);
      }
    }
    TEST_ASSERT_EQUAL_size_t(4, f.rec.taps.size());
    for (size_t i = 0; i < 4; ++i) {
      TEST_ASSERT_EQUAL_size_t(i, f.rec.taps[i]);
    }
    lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_0);
    run(50);
  }
}

// BEHAVIOR: PAGE-034
static void test_a_tap_on_the_already_selected_button_reports_again(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 1));
  const lv_point_t c = center_of(f.group->button(1));
  tap(c.x, c.y);
  tap(c.x, c.y);
  TEST_ASSERT_EQUAL_size_t(2, f.rec.taps.size());
  TEST_ASSERT_EQUAL_size_t(1, f.rec.taps[0]);
  TEST_ASSERT_EQUAL_size_t(1, f.rec.taps[1]);
}

// BEHAVIOR: PAGE-034
static void test_a_press_shows_feedback_while_the_finger_is_down(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 0));
  const lv_point_t c = center_of(f.group->button(1));
  touch_down(c.x, c.y);
  TEST_ASSERT_TRUE(lv_obj_has_state(f.group->button(1), LV_STATE_PRESSED));
  TEST_ASSERT_TRUE(color_is(lv_obj_get_style_bg_color(f.group->button(1), LV_PART_MAIN),
                            lv_theme_canary::divider()));
  touch_up();
  TEST_ASSERT_FALSE(lv_obj_has_state(f.group->button(1), LV_STATE_PRESSED));
}

// BEHAVIOR: PAGE-034
static void test_a_tap_on_the_key_or_a_gap_selects_nothing(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 0));
  const lv_point_t key = center_of(f.group->key_label());
  tap(key.x, key.y);
  const lv_area_t a = coords_of(f.group->button(0));
  const lv_area_t b = coords_of(f.group->button(1));
  tap((a.x2 + b.x1) / 2, (a.y1 + a.y2) / 2);  // the gap between two buttons
  TEST_ASSERT_TRUE(f.rec.taps.empty());
}

// BEHAVIOR: PAGE-034
static void test_the_group_root_is_a_hit_test_target_so_a_double_tap_on_it_is_exempt(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 0));
  // page_last_touch_is_on_long_press_owner() hit-tests the widget's root object.
  lv_point_t on_button = center_of(f.group->button(1));
  lv_point_t on_key = center_of(f.group->key_label());
  lv_point_t outside = {5, 5};
  TEST_ASSERT_TRUE(lv_obj_hit_test(f.group->object(), &on_button));
  TEST_ASSERT_TRUE(lv_obj_hit_test(f.group->object(), &on_key));
  TEST_ASSERT_FALSE(lv_obj_hit_test(f.group->object(), &outside));
}

// BEHAVIOR: PAGE-031
static void test_a_swipe_that_starts_on_a_button_never_selects(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right", "Far"});
  f.group->show(model_for(opts, 0));
  const lv_point_t c = center_of(f.group->button(1));
  // A plain tap selects; a finger roll under the tap limit still does.
  tap(c.x, c.y);
  TEST_ASSERT_EQUAL_size_t(1, f.rec.taps.size());
  touch_down(c.x, c.y);
  touch_move(c.x + 12, c.y + 8);
  touch_up();
  TEST_ASSERT_EQUAL_size_t(2, f.rec.taps.size());

  // Swipes that start on a button and end on it or beside it (LVGL would send CLICKED if the finger
  // lifts over the button it began on: the page does not scroll).
  drag(c.x - 30, c.y, c.x + 30, c.y);     // 60 px right, ends on the same button
  drag(c.x + 30, c.y, c.x - 30, c.y);     // left
  drag(c.x, c.y - 20, c.x, c.y + 20, 4);  // 40 px vertical
  drag(c.x - 30, c.y, c.x + 40, c.y, 5);  // 70 px, a slow slide
  drag(c.x, c.y, c.x + 150, c.y);         // the long horizontal page swipe
  TEST_ASSERT_EQUAL_size_t_MESSAGE(2, f.rec.taps.size(), "a swipe over a button selected it");

  // Back to a tap: not stuck.
  tap(c.x, c.y);
  TEST_ASSERT_EQUAL_size_t(3, f.rec.taps.size());
}

namespace {
bool g_dark = false;
bool dark_source() {
  return g_dark;
}
}  // namespace

// BEHAVIOR: PAGE-032
static void test_a_touch_that_only_woke_a_dark_screen_never_selects(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center", "Right"});
  f.group->show(model_for(opts, 0));
  const lv_point_t c = center_of(f.group->button(2));

  lv_click_guard_set_dark_touch_source(dark_source);
  g_dark = true;
  tap(c.x, c.y);
  TEST_ASSERT_TRUE_MESSAGE(f.rec.taps.empty(), "a dark-wake touch selected a button");
  g_dark = false;  // the screen is lit for the next touch
  tap(c.x, c.y);
  TEST_ASSERT_EQUAL_size_t(1, f.rec.taps.size());
  g_dark = true;
  tap(c.x, c.y);
  TEST_ASSERT_EQUAL_size_t(1, f.rec.taps.size());
  // Without a source registered (the LCD147, host builds), the screen is never dark.
  lv_click_guard_set_dark_touch_source(nullptr);
  tap(c.x, c.y);
  TEST_ASSERT_EQUAL_size_t(2, f.rec.taps.size());
  g_dark = false;
}

// BEHAVIOR: PAGE-031
static void test_a_synthetic_click_with_no_pointer_is_accepted(void) {
  Fixture f(436, 129);
  const SelectableOptions opts = make_options({"Left", "Center"});
  f.group->show(model_for(opts));
  const lv_point_t c = center_of(f.group->button(0));
  drag(c.x - 60, c.y, c.x + 60, c.y);  // leaves stale press state behind
  lv_obj_send_event(f.group->button(1), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_size_t(1, f.rec.taps.size());
  TEST_ASSERT_EQUAL_size_t(1, f.rec.taps[0]);
}

// ============================================================================
// Teardown
// ============================================================================

// BEHAVIOR: PAGE-034
static void test_destroying_the_group_leaves_nothing_behind_and_a_later_rotation_is_harmless(void) {
  lv_obj_t *host = make_host(436, 129);
  Recorder rec;
  {
    LVButtonGroup group(host, "Pass Selectable", on_button, &rec);
    lv_obj_set_size(group.object(), 436, 129);
    const SelectableOptions opts = make_options({"Left", "Center", "Right"});
    group.show(model_for(opts, 1, 0));
    TEST_ASSERT_TRUE(lv_obj_get_child_count(host) == 1);
  }
  TEST_ASSERT_EQUAL_UINT32(0, lv_obj_get_child_count(host));
  // The display's resolution listener is gone with it.
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
  run(30);
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_0);
  run(30);
  lv_obj_delete(host);
}

// BEHAVIOR: PAGE-034
static void test_a_group_whose_parent_was_deleted_first_is_safe_to_use_and_destroy(void) {
  lv_obj_t *host = make_host(436, 129);
  Recorder rec;
  auto *group = new LVButtonGroup(host, "Pass Selectable", on_button, &rec);
  const SelectableOptions opts = make_options({"Left", "Center"});
  group->show(model_for(opts));
  lv_obj_delete(host);              // the page container going away under the widget
  group->show(model_for(opts, 1));  // a no-op, not a crash
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_90);
  run(30);
  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_0);
  run(30);
  delete group;
}

// BEHAVIOR: PAGE-034
static void test_a_group_costs_little_of_the_lvgl_pool_and_returns_all_of_it(void) {
  lv_mem_monitor_t before;
  lv_mem_monitor(&before);
  {
    Fixture f(436, 129);
    const SelectableOptions opts =
        make_options({"Steal Neutral Pieces And Return", "Left", "Center", "Right"});
    f.group->show(model_for(opts, 1, 0, true));
    lv_mem_monitor_t during;
    lv_mem_monitor(&during);
    const size_t used = before.free_size - during.free_size;
    std::printf("[pool] a 4-button group uses %zu B of the host pool\n", used);
    TEST_ASSERT_TRUE_MESSAGE(used < 12 * 1024, "a button group takes more than 12 KB of the pool");
  }
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_TRUE_MESSAGE(after.free_size + 64 >= before.free_size,
                           "the group leaked pool memory");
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

  g_indicator = lv_obj_create(lv_layer_top());
  lv_obj_remove_flag(g_indicator, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(g_indicator, 40, 20);

  UNITY_BEGIN();
  RUN_TEST(test_one_button_per_option_in_the_robots_order_carrying_the_option_text);
  RUN_TEST(test_the_buttons_are_equal_and_fill_the_whole_group_in_landscape);
  RUN_TEST(test_in_portrait_the_buttons_stack_one_per_row_top_to_bottom_filling_the_group);
  RUN_TEST(test_a_rotation_re_flows_the_same_buttons_without_rebuilding_them);
  RUN_TEST(test_a_one_row_group_puts_its_key_at_the_left_with_the_buttons_filling_the_rest);
  RUN_TEST(test_a_group_two_rows_tall_has_a_key_strip_above_the_buttons);
  RUN_TEST(test_the_key_flips_between_inline_and_strip_when_the_widget_is_resized);
  RUN_TEST(test_in_portrait_a_group_is_vertical_with_the_key_at_the_top_when_it_has_the_height);
  RUN_TEST(test_in_portrait_a_short_group_runs_horizontally_rather_than_crushing_its_buttons);
  RUN_TEST(test_a_group_with_no_room_either_way_says_too_small_and_recovers);
  RUN_TEST(test_a_long_key_ends_in_dots_and_stays_inside_the_widget);
  RUN_TEST(test_the_selected_button_is_accent_dark_with_a_check_and_the_others_are_plain);
  RUN_TEST(test_an_unconfirmed_choice_is_warning_text_with_a_hollow_ring_not_a_check);
  RUN_TEST(test_the_robots_default_gets_a_dot_unless_it_is_the_selected_button);
  RUN_TEST(test_a_flashed_button_is_drawn_accent_for_a_moment_and_restyled_without_a_rebuild);
  RUN_TEST(test_a_dimmed_group_is_faded_and_asserts_nothing);
  RUN_TEST(test_a_message_replaces_the_buttons_and_nothing_is_tappable);
  RUN_TEST(test_a_model_without_options_or_message_shows_dashes);
  RUN_TEST(test_a_message_fits_a_one_row_widget_and_a_portrait_one);
  RUN_TEST(test_tiny_sizes_never_crash_or_produce_negative_sizes);
  RUN_TEST(test_a_long_option_ends_in_dots_inside_its_button_and_the_group_stays_equal);
  RUN_TEST(test_the_option_font_is_24_when_it_fits_else_20_and_smaller_as_buttons_get_shorter);
  RUN_TEST(test_the_widget_uses_the_big_font_for_short_options_and_the_medium_one_for_long_ones);
  RUN_TEST(test_buttons_are_rebuilt_only_when_the_option_list_changes);
  RUN_TEST(test_more_than_four_options_without_a_message_builds_four_buttons_and_never_crashes);
  RUN_TEST(test_a_tap_on_each_button_reports_its_index_in_both_orientations);
  RUN_TEST(test_a_tap_on_the_already_selected_button_reports_again);
  RUN_TEST(test_a_press_shows_feedback_while_the_finger_is_down);
  RUN_TEST(test_a_tap_on_the_key_or_a_gap_selects_nothing);
  RUN_TEST(test_the_group_root_is_a_hit_test_target_so_a_double_tap_on_it_is_exempt);
  RUN_TEST(test_a_swipe_that_starts_on_a_button_never_selects);
  RUN_TEST(test_a_touch_that_only_woke_a_dark_screen_never_selects);
  RUN_TEST(test_a_synthetic_click_with_no_pointer_is_accepted);
  RUN_TEST(test_destroying_the_group_leaves_nothing_behind_and_a_later_rotation_is_harmless);
  RUN_TEST(test_a_group_whose_parent_was_deleted_first_is_safe_to_use_and_destroy);
  RUN_TEST(test_a_group_costs_little_of_the_lvgl_pool_and_returns_all_of_it);
  return UNITY_END();
}
