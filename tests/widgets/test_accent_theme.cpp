// Theme accent color state and refresh functions: default initialization, customization,
// and the shared-style refresh paths for theme::accent(), theme::accent_dark(),
// theme::accent_light(). Tests set_accent() with custom colors, restoration to defaults,
// and the refresh functions applied to real Selectable/ButtonGroup widgets.
// BEHAVIOR: PAGE-038 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/accent_color.h"
#include "widgets/lv_bar_gauge.h"
#include "widgets/lv_boolean_box.h"
#include "widgets/lv_button_group.h"
#include "widgets/lv_can_status.h"
#include "widgets/lv_color_view.h"
#include "widgets/lv_command_button.h"
#include "widgets/lv_page_indicator.h"
#include "widgets/lv_safe_area_calibration.h"
#include "widgets/lv_selectable.h"
#include "widgets/lv_theme_canary.h"
#include "widgets/selectable_state.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"

// LVGL 9 colors have no .full member: compare the 24-bit RGB value.
#define COLOR_U32(c) (lv_color_to_u32(c) & 0x00ffffffU)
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

void setup_display() {
  g_framebuffer.resize(456 * 280);
  g_display = lv_display_create(456, 280);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr, 456 * 280 * 2,
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(g_display, flush_cb);
  lv_tick_set_cb(tick_cb);

  g_pointer = lv_indev_create();
  lv_indev_set_type(g_pointer, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(g_pointer, pointer_read);
}

void teardown_display() {
  if (g_display) {
    lv_display_delete(g_display);
    g_display = nullptr;
  }
  g_framebuffer.clear();
}

void reset_accent() {
  lv_theme_canary::apply_accent(accent_color::kDefaultBase);
}

// Make selectable options
SelectableOptions make_options(size_t count) {
  SelectableOptions o;
  for (size_t i = 0; i < count; ++i) {
    char name[40];
    std::snprintf(name, sizeof(name), "Option %u", static_cast<unsigned>(i));
    o.add(name);
  }
  return o;
}

}  // namespace

void setUp() {
  setup_display();
}

void tearDown() {
  reset_accent();
  teardown_display();
}

// ---------------------------------------------------------------------------
// Default accent state tests
// ---------------------------------------------------------------------------

static void test_defaults_are_correct() {
  using namespace lv_theme_canary;
  TEST_ASSERT_EQUAL_HEX32(0xffef00, accent_state().base);
  TEST_ASSERT_EQUAL_HEX32(0xccc000, accent_state().dark);
  TEST_ASSERT_EQUAL_HEX32(0xfff233, accent_state().light);

  TEST_ASSERT_TRUE(accent_is_default());
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xffef00)), COLOR_U32(accent()));
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xccc000)), COLOR_U32(accent_dark()));
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xfff233)), COLOR_U32(accent_light()));
}

// ---------------------------------------------------------------------------
// set_accent and derived colors
// ---------------------------------------------------------------------------

static void test_set_accent_custom_color() {
  using namespace lv_theme_canary;
  set_accent(0xff6600);

  TEST_ASSERT_EQUAL_HEX32(0xff6600, accent_state().base);
  TEST_ASSERT_EQUAL_HEX32(accent_color::darker(0xff6600), accent_state().dark);
  TEST_ASSERT_EQUAL_HEX32(accent_color::lighter(0xff6600), accent_state().light);
  TEST_ASSERT_FALSE(accent_is_default());

  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xff6600)), COLOR_U32(accent()));
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(accent_state().dark)), COLOR_U32(accent_dark()));
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(accent_state().light)), COLOR_U32(accent_light()));
}

static void test_set_accent_to_default_restores_exact_constants() {
  using namespace lv_theme_canary;
  set_accent(0xff6600);
  TEST_ASSERT_FALSE(accent_is_default());

  set_accent(accent_color::kDefaultBase);

  TEST_ASSERT_TRUE(accent_is_default());
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, accent_state().base);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultDark, accent_state().dark);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultLight, accent_state().light);
  // NOT the derived values
  TEST_ASSERT_EQUAL_HEX32(0xccc000, accent_state().dark);
  TEST_ASSERT_EQUAL_HEX32(0xfff233, accent_state().light);
}

// ---------------------------------------------------------------------------
// Shared style refresh: value_true_style
// ---------------------------------------------------------------------------

static void test_refresh_accent_styles_updates_value_true_style() {
  using namespace lv_theme_canary;

  // Get the value_true_style and apply it to a test label
  lv_obj_t *root = lv_obj_create(lv_screen_active());
  lv_obj_t *label = lv_label_create(root);
  lv_label_set_text(label, "test");
  lv_obj_add_style(label, &value_true_style(), 0);

  // Verify initial accent color
  lv_obj_update_layout(label);
  lv_color_t initial = lv_obj_get_style_text_color(label, LV_PART_MAIN);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xffef00)), COLOR_U32(initial));

  // Change accent and refresh
  set_accent(0x2255ff);
  refresh_accent_styles();
  lv_obj_report_style_change(&value_true_style());
  lv_refr_now(NULL);

  // Verify the style was updated
  lv_color_t updated = lv_obj_get_style_text_color(label, LV_PART_MAIN);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0x2255ff)), COLOR_U32(updated));

  // Cleanup
  lv_obj_delete(root);
}

// ---------------------------------------------------------------------------
// Shared style refresh: selectable picker (row_selected_style, row_flash_style)
// ---------------------------------------------------------------------------

static void test_selectable_refresh_accent_updates_selected_row() {
  using namespace lv_theme_canary;

  SelectableOptions options = make_options(3);
  LVSelectablePickerModel model;
  model.options = &options;
  model.highlight = 1;  // the second row is the selected one
  model.title = "Test Picker";
  model.inset_px = kInset;
  LVSelectablePickerListener listener;  // no callbacks needed: nothing is tapped
  LVSelectablePicker picker(listener, model);

  lv_obj_t *selected_row = picker.row(1);
  TEST_ASSERT_NOT_NULL(selected_row);
  lv_obj_update_layout(picker.overlay());
  TEST_ASSERT_EQUAL_HEX32(0xccc000,
                          COLOR_U32(lv_obj_get_style_bg_color(selected_row, LV_PART_MAIN)));

  apply_accent(0x2255ff);
  lv_refr_now(NULL);

  TEST_ASSERT_EQUAL_HEX32(accent_color::darker(0x2255ff),
                          COLOR_U32(lv_obj_get_style_bg_color(selected_row, LV_PART_MAIN)));
}

// ---------------------------------------------------------------------------
// Shared style refresh: button group (selected_style, flash_style)
// ---------------------------------------------------------------------------

static void on_button_noop(void *, size_t) {}

static void test_button_group_refresh_accent_updates_selected_button() {
  using namespace lv_theme_canary;

  SelectableOptions options = make_options(3);
  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_set_size(host, 300, 100);
  LVButtonGroup group(host, "Test Buttons", on_button_noop, nullptr);
  lv_obj_set_size(group.object(), 300, 100);

  LVButtonGroupModel model;
  model.options = &options;
  model.selected = 1;  // the second button is the selected one
  group.show(model);

  lv_obj_t *selected_btn = group.button(1);
  TEST_ASSERT_NOT_NULL(selected_btn);
  lv_obj_update_layout(group.object());
  TEST_ASSERT_EQUAL_HEX32(0xccc000,
                          COLOR_U32(lv_obj_get_style_bg_color(selected_btn, LV_PART_MAIN)));

  apply_accent(0x2255ff);
  lv_refr_now(NULL);

  TEST_ASSERT_EQUAL_HEX32(accent_color::darker(0x2255ff),
                          COLOR_U32(lv_obj_get_style_bg_color(selected_btn, LV_PART_MAIN)));
  lv_obj_delete(host);
}

// ---------------------------------------------------------------------------
// Flash style tests (selectable and button group)
// ---------------------------------------------------------------------------

static void test_selectable_flash_row_follows_accent() {
  using namespace lv_theme_canary;

  SelectableOptions options = make_options(3);
  LVSelectablePickerModel model;
  model.options = &options;
  model.flash = 1;  // the second row is flashing
  model.title = "Test Picker";
  model.inset_px = kInset;
  LVSelectablePickerListener listener;
  LVSelectablePicker picker(listener, model);

  lv_obj_t *flash_row = picker.row(1);
  TEST_ASSERT_NOT_NULL(flash_row);
  lv_obj_update_layout(picker.overlay());
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xffef00)),
                          COLOR_U32(lv_obj_get_style_bg_color(flash_row, LV_PART_MAIN)));

  apply_accent(0x2255ff);
  lv_refr_now(NULL);

  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0x2255ff)),
                          COLOR_U32(lv_obj_get_style_bg_color(flash_row, LV_PART_MAIN)));
}

static void test_button_group_flash_button_follows_accent() {
  using namespace lv_theme_canary;

  SelectableOptions options = make_options(3);
  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_set_size(host, 300, 100);
  LVButtonGroup group(host, "Test Buttons", on_button_noop, nullptr);
  lv_obj_set_size(group.object(), 300, 100);

  LVButtonGroupModel model;
  model.options = &options;
  model.flash = 1;  // the second button is flashing
  group.show(model);

  lv_obj_t *flash_btn = group.button(1);
  TEST_ASSERT_NOT_NULL(flash_btn);
  lv_obj_update_layout(group.object());
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xffef00)),
                          COLOR_U32(lv_obj_get_style_bg_color(flash_btn, LV_PART_MAIN)));

  apply_accent(0xff6600);
  lv_refr_now(NULL);

  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xff6600)),
                          COLOR_U32(lv_obj_get_style_bg_color(flash_btn, LV_PART_MAIN)));
  lv_obj_delete(host);
}

// ---------------------------------------------------------------------------
// Button group selected button border color
// ---------------------------------------------------------------------------

static void test_button_group_selected_button_border_follows_accent() {
  using namespace lv_theme_canary;

  SelectableOptions options = make_options(3);
  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_set_size(host, 300, 100);
  LVButtonGroup group(host, "Test Buttons", on_button_noop, nullptr);
  lv_obj_set_size(group.object(), 300, 100);

  LVButtonGroupModel model;
  model.options = &options;
  model.selected = 1;  // the second button is the selected one
  group.show(model);

  lv_obj_t *selected_btn = group.button(1);
  TEST_ASSERT_NOT_NULL(selected_btn);
  lv_obj_update_layout(group.object());
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xccc000)),
                          COLOR_U32(lv_obj_get_style_border_color(selected_btn, LV_PART_MAIN)));

  apply_accent(0x2255ff);
  lv_refr_now(NULL);

  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(accent_color::darker(0x2255ff))),
                          COLOR_U32(lv_obj_get_style_border_color(selected_btn, LV_PART_MAIN)));
  lv_obj_delete(host);
}

// ---------------------------------------------------------------------------
// Command button running state
// ---------------------------------------------------------------------------

static void test_command_button_running_state_follows_accent() {
  using namespace lv_theme_canary;

  lv_obj_t *host = lv_obj_create(lv_screen_active());
  LVCommandButton btn(host, "Test Cmd", nullptr, nullptr);

  // Initially not running (surface color)
  lv_obj_update_layout(btn.object());
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(surface()),
                          COLOR_U32(lv_obj_get_style_bg_color(btn.object(), LV_PART_MAIN)));

  // Set running (accent_dark color)
  btn.set_running(true);
  lv_refr_now(NULL);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xccc000)),
                          COLOR_U32(lv_obj_get_style_bg_color(btn.object(), LV_PART_MAIN)));

  // Change accent and verify the running color follows
  apply_accent(0xff6600);
  lv_refr_now(NULL);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(accent_color::darker(0xff6600))),
                          COLOR_U32(lv_obj_get_style_bg_color(btn.object(), LV_PART_MAIN)));

  // Set not running (back to surface)
  btn.set_running(false);
  lv_refr_now(NULL);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(surface()),
                          COLOR_U32(lv_obj_get_style_bg_color(btn.object(), LV_PART_MAIN)));

  lv_obj_delete(host);
}

// ---------------------------------------------------------------------------
// Complete lifecycle: multiple color changes and restores
// ---------------------------------------------------------------------------

static void test_complete_lifecycle_with_multiple_changes() {
  using namespace lv_theme_canary;

  // Start at default
  TEST_ASSERT_TRUE(accent_is_default());

  // Change to custom 1
  set_accent(0xff0000);
  TEST_ASSERT_FALSE(accent_is_default());
  TEST_ASSERT_EQUAL_HEX32(0xff0000, accent_state().base);

  // Change to custom 2
  set_accent(0x00ff00);
  TEST_ASSERT_EQUAL_HEX32(0x00ff00, accent_state().base);

  // Restore to default
  set_accent(accent_color::kDefaultBase);
  TEST_ASSERT_TRUE(accent_is_default());
  TEST_ASSERT_EQUAL_HEX32(0xffef00, accent_state().base);
  TEST_ASSERT_EQUAL_HEX32(0xccc000, accent_state().dark);
  TEST_ASSERT_EQUAL_HEX32(0xfff233, accent_state().light);
}

// ---------------------------------------------------------------------------
// Generation counter
// ---------------------------------------------------------------------------

static void test_generation_increments_on_set_accent() {
  using namespace lv_theme_canary;

  uint32_t initial = generation();
  set_accent(0xff6600);
  TEST_ASSERT_EQUAL_UINT32(initial + 1, generation());

  set_accent(0x2255ff);
  TEST_ASSERT_EQUAL_UINT32(initial + 2, generation());

  set_accent(accent_color::kDefaultBase);
  TEST_ASSERT_EQUAL_UINT32(initial + 3, generation());
}

// ---------------------------------------------------------------------------
// Bar gauge accent-dependent styles
// ---------------------------------------------------------------------------

static void test_bar_gauge_accent_fill_style_follows_accent() {
  using namespace lv_theme_canary;

  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_set_size(host, 200, 100);
  LVBarGauge gauge(host, "Test Gauge", 0.0, 100.0);

  // Get the bar and verify initial accent color
  lv_obj_t *bar = gauge.bar();
  TEST_ASSERT_NOT_NULL(bar);
  lv_obj_update_layout(bar);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xffef00)),
                          COLOR_U32(lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR)));

  // Change accent and verify the bar color follows
  apply_accent(0x2255ff);
  lv_refr_now(NULL);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0x2255ff)),
                          COLOR_U32(lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR)));

  lv_obj_delete(host);
}

static void test_bar_gauge_warning_fill_style_on_warning_band() {
  using namespace lv_theme_canary;

  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_set_size(host, 200, 100);
  LVBarGauge gauge(host, "Test Gauge", 0.0, 100.0);
  gauge.set_thresholds(80.0, 20.0);  // warn_below=80, danger_below=20
                                     // So: value >= 80 is good, [20,80) is warning, < 20 is danger

  lv_obj_t *bar = gauge.bar();
  gauge.set_value(90.0);  // good range (>= 80)
  lv_obj_update_layout(bar);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_theme_canary::accent()),
                          COLOR_U32(lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR)));

  gauge.set_value(50.0);  // warning range ([20, 80))
  lv_refr_now(NULL);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_theme_canary::warning()),
                          COLOR_U32(lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR)));

  gauge.set_value(10.0);  // danger range (< 20)
  lv_refr_now(NULL);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_theme_canary::danger()),
                          COLOR_U32(lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR)));

  lv_obj_delete(host);
}

// ---------------------------------------------------------------------------
// Page indicator accent-dependent styles
// ---------------------------------------------------------------------------

static void test_page_indicator_accent_fill_style_on_lit_dots() {
  using namespace lv_theme_canary;

  LVPageIndicator indicator(lv_layer_top(), kInset);

  // Show with page 1 lit
  const bool tier_present[] = {true};
  indicator.show("Test", 1, 3, 0, tier_present, 1, g_tick_ms);

  // The lit dot should have accent color, unlit should have divider color
  lv_obj_update_layout(indicator.pill());

  // Dots are children of the dot_row, which is a child of the pill
  lv_obj_t *dot_row = NULL;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(indicator.pill()); ++i) {
    lv_obj_t *child = lv_obj_get_child(indicator.pill(), i);
    if (lv_obj_get_child_cnt(child) > 0) {
      dot_row = child;
      break;
    }
  }
  TEST_ASSERT_NOT_NULL(dot_row);

  // Verify accent color on lit dot (index 1)
  lv_obj_t *lit_dot = lv_obj_get_child(dot_row, 1);
  TEST_ASSERT_NOT_NULL(lit_dot);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xffef00)),
                          COLOR_U32(lv_obj_get_style_bg_color(lit_dot, LV_PART_MAIN)));

  // Change accent and verify lit dot follows
  apply_accent(0xff6600);
  lv_refr_now(NULL);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xff6600)),
                          COLOR_U32(lv_obj_get_style_bg_color(lit_dot, LV_PART_MAIN)));
}

// ---------------------------------------------------------------------------
// LED-based widgets that re-resolve colors from the theme generation counter
// ---------------------------------------------------------------------------

static void test_lv_boolean_box_true_is_green_and_ignores_accent() {
  using namespace lv_theme_canary;

  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_set_size(host, 200, 100);

  LVBooleanBox box(host, "Test", false);
  box.set_value(true);

  lv_obj_update_layout(host);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(success()), COLOR_U32(lv_led_get_color(box.led())));
  TEST_ASSERT_NOT_EQUAL(COLOR_U32(accent()), COLOR_U32(lv_led_get_color(box.led())));
  TEST_ASSERT_FALSE(box.theme_changed());  // built at the current theme generation

  apply_accent(0x2255ff);
  TEST_ASSERT_TRUE(box.theme_changed());
  box.refresh_theme();

  TEST_ASSERT_FALSE(box.theme_changed());
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0x22c55e)),
                          COLOR_U32(lv_led_get_color(box.led())));
}

static void test_lv_boolean_box_with_explicit_color_does_not_follow_accent() {
  using namespace lv_theme_canary;

  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_set_size(host, 200, 100);

  LVBooleanBox box(host, "Test", false);
  const lv_color_t custom_color = lv_color_hex(0xff00ff);
  box.set_true_color(custom_color);
  box.set_value(true);

  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(custom_color), COLOR_U32(lv_led_get_color(box.led())));

  apply_accent(0x2255ff);
  box.refresh_theme();

  // Should still have the custom color, not the new accent
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(custom_color), COLOR_U32(lv_led_get_color(box.led())));
}

static void test_lv_color_view_slot_color_follows_accent() {
  using namespace lv_theme_canary;

  lv_obj_t *host = lv_obj_create(lv_screen_active());
  lv_obj_set_size(host, 200, 100);

  LVColorView view(host, "Status");
  view.set_color(accent());  // Set to the "good" slot color

  lv_obj_update_layout(host);
  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0xffef00)),
                          COLOR_U32(lv_led_get_color(view.led())));

  apply_accent(0x2255ff);

  // Manually re-resolve the color by setting it again (simulating what NT4ColorView does)
  view.set_color(accent());

  TEST_ASSERT_EQUAL_HEX32(COLOR_U32(lv_color_hex(0x2255ff)),
                          COLOR_U32(lv_led_get_color(view.led())));
}

// Note: Skipping detailed CAN status test due to provider callback limitations.
// The CAN status widget's style-based approach is covered by test_lv_can_status.cpp,
// and this accent theme test suite focuses on widgets with LED colors (boolean box,
// color view) that use the generation counter.

int main(void) {
  lv_init();
  setup_display();

  UNITY_BEGIN();
  RUN_TEST(test_defaults_are_correct);
  RUN_TEST(test_set_accent_custom_color);
  RUN_TEST(test_set_accent_to_default_restores_exact_constants);
  RUN_TEST(test_refresh_accent_styles_updates_value_true_style);
  RUN_TEST(test_selectable_refresh_accent_updates_selected_row);
  RUN_TEST(test_button_group_refresh_accent_updates_selected_button);
  RUN_TEST(test_selectable_flash_row_follows_accent);
  RUN_TEST(test_button_group_flash_button_follows_accent);
  RUN_TEST(test_button_group_selected_button_border_follows_accent);
  RUN_TEST(test_command_button_running_state_follows_accent);
  RUN_TEST(test_complete_lifecycle_with_multiple_changes);
  RUN_TEST(test_generation_increments_on_set_accent);
  RUN_TEST(test_bar_gauge_accent_fill_style_follows_accent);
  RUN_TEST(test_bar_gauge_warning_fill_style_on_warning_band);
  RUN_TEST(test_page_indicator_accent_fill_style_on_lit_dots);
  RUN_TEST(test_lv_boolean_box_true_is_green_and_ignores_accent);
  RUN_TEST(test_lv_boolean_box_with_explicit_color_does_not_follow_accent);
  RUN_TEST(test_lv_color_view_slot_color_follows_accent);
  const int result = UNITY_END();

  teardown_display();
  return result;
}
