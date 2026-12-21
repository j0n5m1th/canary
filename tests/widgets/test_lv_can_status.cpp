// LVCanStatus against a REAL LVGL display: what each bus shows for its health.
// A faulted bus must say so in text ("ERR") as well as color, and a bus that
// recovers must go back to a normal utilization readout.
//
// BEHAVIOR: SYSDIAG-003 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_can_status.h"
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
can_status_t g_status;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}
uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

bool provide(can_status_t *out) {
  *out = g_status;
  return true;
}

void set_bus(size_t index, uint8_t health, bool util_known, uint16_t util, bool fd_known, bool fd) {
  g_status.buses[index].health = health;
  g_status.buses[index].utilization_known = util_known;
  g_status.buses[index].utilization_hundredths_percent = util;
  g_status.buses[index].can_fd_known = fd_known;
  g_status.buses[index].can_fd = fd;
}

// Poll past the widget's rate limit so a changed status is picked up.
void refresh(LVCanStatus &widget) {
  g_tick_ms += 1000;
  widget.poll();
  lv_obj_update_layout(lv_screen_active());
  lv_refr_now(g_display);
}

// The card is: a header, then a body holding the bus numbers and the readings
// (two groups of five labels). The readings are the body's second child.
lv_obj_t *value_label(LVCanStatus &widget, size_t bus) {
  lv_obj_t *body = lv_obj_get_child(widget.object(), 1);
  lv_obj_t *values = lv_obj_get_child(body, 1);
  return lv_obj_get_child(values, static_cast<int32_t>(bus));
}

const char *text_of(LVCanStatus &widget, size_t bus) {
  return lv_label_get_text(value_label(widget, bus));
}

bool text_is_color(LVCanStatus &widget, size_t bus, lv_color_t color) {
  return lv_color_eq(lv_obj_get_style_text_color(value_label(widget, bus), LV_PART_MAIN), color);
}

void all_healthy() {
  g_status = {};
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    set_bus(i, CAN_BUS_HEALTHY, true, 314, true, false);
  }
}

}  // namespace

void setUp(void) {
  lv_obj_clean(lv_screen_active());
  all_healthy();
}

void tearDown(void) {}

static void test_a_healthy_bus_shows_its_utilization(void) {
  set_bus(2, CAN_BUS_HEALTHY, true, 1234, true, true);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("12.3%", text_of(widget, 2));
  TEST_ASSERT_TRUE(text_is_color(widget, 2, lv_theme_canary::accent()));  // in use: green
}

static void test_a_faulted_bus_says_ERR_in_the_danger_color(void) {
  set_bus(3, CAN_BUS_UNHEALTHY, false, 0, true, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("ERR", text_of(widget, 3));
  TEST_ASSERT_TRUE(text_is_color(widget, 3, lv_theme_canary::danger()));
}

static void test_a_fault_is_text_not_a_colored_block(void) {
  // The old indicator was a solid red square with no text: a fault conveyed by
  // color alone. The label must now be an ordinary transparent text label.
  set_bus(0, CAN_BUS_UNHEALTHY, false, 0, false, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  lv_obj_t *label = value_label(widget, 0);
  TEST_ASSERT_EQUAL_UINT8(LV_OPA_TRANSP, lv_obj_get_style_bg_opa(label, LV_PART_MAIN));
  TEST_ASSERT_TRUE(std::strlen(lv_label_get_text(label)) > 0);
}

static void test_only_the_faulted_bus_shows_ERR(void) {
  set_bus(1, CAN_BUS_UNHEALTHY, false, 0, true, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    if (i == 1) {
      TEST_ASSERT_EQUAL_STRING("ERR", text_of(widget, i));
    } else {
      TEST_ASSERT_EQUAL_STRING("3.1%", text_of(widget, i));
    }
  }
}

static void test_several_faulted_buses_each_say_ERR(void) {
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    set_bus(i, CAN_BUS_UNHEALTHY, false, 0, true, false);
  }
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    TEST_ASSERT_EQUAL_STRING("ERR", text_of(widget, i));
  }
}

static void test_a_bus_that_recovers_goes_back_to_a_normal_readout(void) {
  set_bus(4, CAN_BUS_UNHEALTHY, false, 0, true, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("ERR", text_of(widget, 4));

  set_bus(4, CAN_BUS_HEALTHY, true, 560, true, false);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("5.6%", text_of(widget, 4));
  TEST_ASSERT_TRUE(text_is_color(widget, 4, lv_theme_canary::accent()));
}

static void test_a_healthy_bus_can_fault_and_recover_repeatedly(void) {
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  for (int i = 0; i < 20; ++i) {
    set_bus(0, CAN_BUS_UNHEALTHY, false, 0, true, false);
    refresh(widget);
    TEST_ASSERT_EQUAL_STRING("ERR", text_of(widget, 0));
    set_bus(0, CAN_BUS_HEALTHY, true, 100, true, false);
    refresh(widget);
    TEST_ASSERT_EQUAL_STRING("1.0%", text_of(widget, 0));
  }
}

static void test_a_bus_with_unknown_health_is_not_called_an_error(void) {
  // Unknown is "no data yet", not a fault.
  set_bus(2, CAN_BUS_HEALTH_UNKNOWN, false, 0, false, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("--", text_of(widget, 2));
  TEST_ASSERT_TRUE(text_is_color(widget, 2, lv_theme_canary::pending()));
}

// --- Layout: nothing wraps or overflows, in either orientation ----------------------

namespace {

// The card as the real pages size it: Overview's CAN card spans 8 x 2 cells in
// landscape (about 436 x 127 px) and 4 x 4 cells in portrait (about 260 x 217).
constexpr int32_t kLandscapeCardW = 436;
constexpr int32_t kLandscapeCardH = 127;
constexpr int32_t kPortraitCardW = 260;
constexpr int32_t kPortraitCardH = 217;

void size_card(LVCanStatus &widget, int32_t w, int32_t h) {
  lv_obj_set_size(widget.object(), w, h);
  refresh(widget);
}

// Every reading the card can show, one per bus, plus the fault and no-data cases.
void show_awkward_readings() {
  set_bus(0, CAN_BUS_HEALTHY, true, 10000, true, true);        // saturated: "100%"
  set_bus(1, CAN_BUS_HEALTHY, true, 9999, true, false);        // widest two-decimal reading
  set_bus(2, CAN_BUS_UNHEALTHY, false, 0, true, false);        // "ERR"
  set_bus(3, CAN_BUS_HEALTHY, true, 1234, true, true);         // "12.3%"
  set_bus(4, CAN_BUS_HEALTH_UNKNOWN, false, 0, false, false);  // "--"
}

int32_t line_height_of(lv_obj_t *label) {
  return lv_font_get_line_height(lv_obj_get_style_text_font(label, LV_PART_MAIN));
}

lv_area_t coords_of(lv_obj_t *obj) {
  lv_area_t area;
  lv_obj_get_coords(obj, &area);
  return area;
}

lv_obj_t *number_label(LVCanStatus &widget, size_t bus) {
  lv_obj_t *labels = lv_obj_get_child(lv_obj_get_child(widget.object(), 1), 0);
  return lv_obj_get_child(labels, static_cast<int32_t>(bus));
}

// A reading is on one line if its box is no taller than a line, and its text is
// no wider than its box.
void assert_single_line(LVCanStatus &widget, size_t bus, const char *where) {
  lv_obj_t *label = value_label(widget, bus);
  lv_point_t size;
  lv_text_get_size(&size, lv_label_get_text(label), lv_obj_get_style_text_font(label, LV_PART_MAIN),
                   0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  char message[128];
  std::snprintf(
      message, sizeof(message), "%s: bus %u \"%s\" text %d px in a %d x %d px box (line %d)", where,
      static_cast<unsigned>(bus), lv_label_get_text(label), static_cast<int>(size.x),
      static_cast<int>(lv_obj_get_width(label)), static_cast<int>(lv_obj_get_height(label)),
      static_cast<int>(line_height_of(label)));
  TEST_ASSERT_TRUE_MESSAGE(size.x <= lv_obj_get_width(label), message);
  TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_height(label) <= line_height_of(label) + 4, message);
}

void assert_inside_card(LVCanStatus &widget, lv_obj_t *obj, const char *what) {
  const lv_area_t card = coords_of(widget.object());
  const lv_area_t box = coords_of(obj);
  char message[96];
  std::snprintf(message, sizeof(message),
                "%s leaves the card: %d..%d x %d..%d vs card %d..%d x %d..%d", what,
                static_cast<int>(box.x1), static_cast<int>(box.x2), static_cast<int>(box.y1),
                static_cast<int>(box.y2), static_cast<int>(card.x1), static_cast<int>(card.x2),
                static_cast<int>(card.y1), static_cast<int>(card.y2));
  TEST_ASSERT_TRUE_MESSAGE(
      box.x1 >= card.x1 && box.x2 <= card.x2 && box.y1 >= card.y1 && box.y2 <= card.y2, message);
}

}  // namespace

static void test_landscape_every_reading_fits_on_one_line(void) {
  show_awkward_readings();
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, kLandscapeCardW, kLandscapeCardH);
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    assert_single_line(widget, i, "landscape");
    assert_inside_card(widget, value_label(widget, i), "a reading");
    assert_inside_card(widget, number_label(widget, i), "a bus number");
  }
}

// A string longer than any real reading must be clipped, never wrapped onto a second line.
static void test_an_overlong_reading_is_clipped_not_wrapped(void) {
  show_awkward_readings();
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, kLandscapeCardW, kLandscapeCardH);
  lv_obj_t *label = value_label(widget, 0);
  TEST_ASSERT_EQUAL_INT(LV_LABEL_LONG_MODE_CLIP, lv_label_get_long_mode(label));
  lv_label_set_text(label, "1234.5678 percent");
  lv_obj_update_layout(label);
  TEST_ASSERT_TRUE(lv_obj_get_height(label) <= line_height_of(label) + 4);
}

static void test_landscape_buses_sit_side_by_side_in_two_rows(void) {
  show_awkward_readings();
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, kLandscapeCardW, kLandscapeCardH);
  for (size_t i = 1; i < CAN_STATUS_BUS_COUNT; ++i) {
    // Same row, each to the right of the one before.
    TEST_ASSERT_EQUAL_INT32(coords_of(value_label(widget, 0)).y1,
                            coords_of(value_label(widget, i)).y1);
    TEST_ASSERT_TRUE(coords_of(value_label(widget, i)).x1 >
                     coords_of(value_label(widget, i - 1)).x1);
  }
  // The numbers are one row, above the readings.
  TEST_ASSERT_TRUE(coords_of(number_label(widget, 0)).y2 <= coords_of(value_label(widget, 0)).y1);
}

static void test_portrait_every_reading_fits_on_one_line(void) {
  show_awkward_readings();
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, kPortraitCardW, kPortraitCardH);
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    assert_single_line(widget, i, "portrait");
    assert_inside_card(widget, value_label(widget, i), "a reading");
    assert_inside_card(widget, number_label(widget, i), "a bus number");
  }
}

static void test_portrait_has_one_bus_per_row_with_its_number_level_with_its_reading(void) {
  show_awkward_readings();
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, kPortraitCardW, kPortraitCardH);
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    const lv_area_t number = coords_of(number_label(widget, i));
    const lv_area_t value = coords_of(value_label(widget, i));
    // The reading is to the right of its number...
    TEST_ASSERT_TRUE(value.x1 >= number.x2);
    // ...and the two are the same row.
    TEST_ASSERT_INT32_WITHIN(1, number.y1, value.y1);
    TEST_ASSERT_INT32_WITHIN(1, number.y2, value.y2);
    // Rows run top to bottom in bus order without overlapping.
    if (i > 0) {
      TEST_ASSERT_TRUE(value.y1 >= coords_of(value_label(widget, i - 1)).y2);
    }
  }
}

static void test_portrait_readings_are_right_aligned_and_numbers_left_aligned(void) {
  show_awkward_readings();
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, kPortraitCardW, kPortraitCardH);
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    TEST_ASSERT_EQUAL_INT(LV_TEXT_ALIGN_RIGHT,
                          lv_obj_get_style_text_align(value_label(widget, i), LV_PART_MAIN));
    TEST_ASSERT_EQUAL_INT(LV_TEXT_ALIGN_LEFT,
                          lv_obj_get_style_text_align(number_label(widget, i), LV_PART_MAIN));
  }
}

static void test_portrait_shows_the_same_reading_as_landscape(void) {
  set_bus(1, CAN_BUS_HEALTHY, true, 1234, true, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, kPortraitCardW, kPortraitCardH);
  TEST_ASSERT_EQUAL_STRING("12.3%", text_of(widget, 1));
  size_card(widget, kLandscapeCardW, kLandscapeCardH);
  TEST_ASSERT_EQUAL_STRING("12.3%", text_of(widget, 1));
}

static void test_a_saturated_bus_reads_100_percent(void) {
  set_bus(0, CAN_BUS_HEALTHY, true, 10000, true, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  TEST_ASSERT_EQUAL_STRING("100%", text_of(widget, 0));
}

static void test_rotating_back_and_forth_keeps_the_same_objects_and_the_right_layout(void) {
  show_awkward_readings();
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  lv_obj_t *first_value = value_label(widget, 0);
  lv_obj_t *first_number = number_label(widget, 0);

  for (int turn = 0; turn < 6; ++turn) {
    size_card(widget, kPortraitCardW, kPortraitCardH);
    TEST_ASSERT_TRUE_MESSAGE(
        coords_of(value_label(widget, 4)).y1 > coords_of(value_label(widget, 0)).y1,
        "portrait should stack the buses");
    assert_single_line(widget, 0, "portrait (after rotation)");

    size_card(widget, kLandscapeCardW, kLandscapeCardH);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(coords_of(value_label(widget, 0)).y1,
                                    coords_of(value_label(widget, 4)).y1,
                                    "landscape should put the buses side by side");
    assert_single_line(widget, 0, "landscape (after rotation)");
  }
  // Rotation moved the existing objects; it did not rebuild them.
  TEST_ASSERT_TRUE(first_value == value_label(widget, 0));
  TEST_ASSERT_TRUE(first_number == number_label(widget, 0));
}

static void test_a_fault_reads_correctly_in_portrait_too(void) {
  set_bus(2, CAN_BUS_UNHEALTHY, false, 0, true, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, kPortraitCardW, kPortraitCardH);
  TEST_ASSERT_EQUAL_STRING("ERR", text_of(widget, 2));
  TEST_ASSERT_TRUE(text_is_color(widget, 2, lv_theme_canary::danger()));
  assert_single_line(widget, 2, "portrait fault");
}

static void test_the_card_boundary_between_layouts_is_between_the_two_real_sizes(void) {
  // Guards the threshold: it must sit between portrait's and landscape's widths.
  show_awkward_readings();
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  size_card(widget, 339, kPortraitCardH);  // just under: stacked
  TEST_ASSERT_TRUE(coords_of(value_label(widget, 4)).y1 > coords_of(value_label(widget, 0)).y1);
  size_card(widget, 341, kLandscapeCardH);  // just over: side by side
  TEST_ASSERT_EQUAL_INT32(coords_of(value_label(widget, 0)).y1,
                          coords_of(value_label(widget, 4)).y1);
}

// The same three colors in the text form and the LED form: red = unhealthy, green = healthy and in use,
// gray = not in use (healthy with no traffic, or not known yet).
static void test_the_text_form_colors_in_use_unused_and_faulted_buses(void) {
  set_bus(0, CAN_BUS_HEALTHY, true, 0, true, false);     // unused
  set_bus(1, CAN_BUS_HEALTHY, true, 1234, true, false);  // in use
  set_bus(2, CAN_BUS_UNHEALTHY, false, 0, true, false);  // fault
  set_bus(3, CAN_BUS_HEALTHY, false, 0, true, false);    // utilization not known
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  TEST_ASSERT_TRUE(text_is_color(widget, 0, lv_theme_canary::pending()));
  TEST_ASSERT_TRUE(text_is_color(widget, 1, lv_theme_canary::accent()));
  TEST_ASSERT_TRUE(text_is_color(widget, 2, lv_theme_canary::danger()));
  TEST_ASSERT_TRUE(text_is_color(widget, 3, lv_theme_canary::pending()));
}

static void test_a_bus_going_from_in_use_to_unused_to_faulted_never_sticks_on_the_old_color(void) {
  set_bus(0, CAN_BUS_HEALTHY, true, 500, true, false);
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  refresh(widget);
  TEST_ASSERT_TRUE(text_is_color(widget, 0, lv_theme_canary::accent()));
  set_bus(0, CAN_BUS_HEALTHY, true, 0, true, false);
  refresh(widget);
  TEST_ASSERT_TRUE(text_is_color(widget, 0, lv_theme_canary::pending()));
  set_bus(0, CAN_BUS_UNHEALTHY, false, 0, true, false);
  refresh(widget);
  TEST_ASSERT_TRUE(text_is_color(widget, 0, lv_theme_canary::danger()));
  set_bus(0, CAN_BUS_HEALTHY, true, 500, true, false);
  refresh(widget);
  TEST_ASSERT_TRUE(text_is_color(widget, 0, lv_theme_canary::accent()));
}

static void test_the_led_form_uses_the_same_colors(void) {
  set_bus(0, CAN_BUS_HEALTHY, true, 0, true, false);     // unused: gray
  set_bus(1, CAN_BUS_HEALTHY, true, 1234, true, false);  // in use: green
  set_bus(2, CAN_BUS_UNHEALTHY, false, 0, true, false);  // fault: red
  set_bus(3, CAN_BUS_HEALTHY, false, 0, true, false);    // not known: gray
  LVCanStatus widget(lv_screen_active(), "CAN", provide);
  lv_obj_set_size(widget.object(), 120, 40);  // too small for text: the LED form
  refresh(widget);
  lv_obj_t *leds = lv_obj_get_child(widget.object(), 2);
  const auto fill = [&](int32_t i) {
    return lv_obj_get_style_bg_color(lv_obj_get_child(leds, i), LV_PART_MAIN);
  };
  TEST_ASSERT_TRUE(lv_color_eq(fill(0), lv_theme_canary::divider()));
  TEST_ASSERT_TRUE(lv_color_eq(fill(1), lv_theme_canary::accent()));
  TEST_ASSERT_TRUE(lv_color_eq(fill(2), lv_theme_canary::danger()));
  TEST_ASSERT_TRUE(lv_color_eq(fill(3), lv_theme_canary::divider()));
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
  RUN_TEST(test_a_healthy_bus_shows_its_utilization);
  RUN_TEST(test_a_faulted_bus_says_ERR_in_the_danger_color);
  RUN_TEST(test_a_fault_is_text_not_a_colored_block);
  RUN_TEST(test_only_the_faulted_bus_shows_ERR);
  RUN_TEST(test_several_faulted_buses_each_say_ERR);
  RUN_TEST(test_a_bus_that_recovers_goes_back_to_a_normal_readout);
  RUN_TEST(test_a_healthy_bus_can_fault_and_recover_repeatedly);
  RUN_TEST(test_a_bus_with_unknown_health_is_not_called_an_error);
  RUN_TEST(test_landscape_every_reading_fits_on_one_line);
  RUN_TEST(test_an_overlong_reading_is_clipped_not_wrapped);
  RUN_TEST(test_landscape_buses_sit_side_by_side_in_two_rows);
  RUN_TEST(test_portrait_every_reading_fits_on_one_line);
  RUN_TEST(test_portrait_has_one_bus_per_row_with_its_number_level_with_its_reading);
  RUN_TEST(test_portrait_readings_are_right_aligned_and_numbers_left_aligned);
  RUN_TEST(test_portrait_shows_the_same_reading_as_landscape);
  RUN_TEST(test_a_saturated_bus_reads_100_percent);
  RUN_TEST(test_rotating_back_and_forth_keeps_the_same_objects_and_the_right_layout);
  RUN_TEST(test_a_fault_reads_correctly_in_portrait_too);
  RUN_TEST(test_the_card_boundary_between_layouts_is_between_the_two_real_sizes);
  RUN_TEST(test_the_text_form_colors_in_use_unused_and_faulted_buses);
  RUN_TEST(test_a_bus_going_from_in_use_to_unused_to_faulted_never_sticks_on_the_old_color);
  RUN_TEST(test_the_led_form_uses_the_same_colors);
  return UNITY_END();
}
