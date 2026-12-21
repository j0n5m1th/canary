// LVSystemMenu (the System menu's view) against a REAL LVGL display and a scripted touch pointer:
// the rows and how they sit in both holds, the touch that opened the menu being ignored, the staged
// hold-to-confirm feedback (highlight at touch-down, fill after 250 ms, commit at 1.5 s, cancel on lift
// or move), a tap on a hold row showing its hint, disabled rows, the X, the idle time, and no LVGL pool
// leak.
//
// BEHAVIOR: SYSMENU-006, SYSMENU-007, SYSMENU-008, SYSMENU-009 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "system_menu/lv_system_menu.h"

#include <cstdint>
#include <cstring>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"
}

using system_menu::Item;

void setUp() {}
void tearDown() {}

namespace {

constexpr int32_t kInset = 10;  // PAGE_MANAGER_SAFE_AREA_INSET_PX: 8 bezel + 2 shift

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;
uint32_t g_tick_ms = 100000;
uint32_t tick_cb() {
  return g_tick_ms;
}
void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

// The scripted finger.
bool g_down = false;
lv_point_t g_point = {0, 0};
void pointer_read(lv_indev_t *, lv_indev_data_t *data) {
  data->state = g_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->point = g_point;
}
lv_indev_t *g_pointer = nullptr;

// What the listener saw.
struct Heard {
  int items = 0;
  Item last_item = Item::kDiagnostics;
  int closes = 0;
};
Heard g_heard;
void on_item(void *, Item item) {
  ++g_heard.items;
  g_heard.last_item = item;
}
void on_close(void *) {
  ++g_heard.closes;
}

// Runs `ms` of time in 10 ms steps: the pointer read, LVGL's events and the menu's own timer.
void advance(uint32_t ms) {
  for (uint32_t done = 0; done < ms; done += 10) {
    g_tick_ms += 10;
    lv_timer_handler();
  }
}

void set_size(int32_t w, int32_t h) {
  g_framebuffer.assign(static_cast<size_t>(w) * static_cast<size_t>(h), 0);
  lv_display_set_resolution(g_display, w, h);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
}

LVSystemMenuModel all_usable() {
  LVSystemMenuModel model;
  model.firmware = "Running firmware v0.3.2 (a1b2c3d)";
  model.inset_px = kInset;
  return model;
}

LVSystemMenuListener listener() {
  return {on_item, on_close, nullptr};
}

lv_point_t center_of(lv_obj_t *obj) {
  lv_obj_update_layout(lv_screen_active());
  lv_area_t area;
  lv_obj_get_coords(obj, &area);
  return {(area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2};
}

void finger_on(lv_obj_t *obj) {
  g_point = center_of(obj);
  g_down = true;
}

void finger_off() {
  g_down = false;
}

// A menu that is open and listening: the opening touch is long gone.
LVSystemMenu *open_menu(const LVSystemMenuModel &model) {
  g_heard = Heard();
  finger_off();
  auto *menu = new LVSystemMenu(listener(), model);
  advance(system_menu::kSettleMs + 50);
  TEST_ASSERT_TRUE(menu->listening());
  return menu;
}

}  // namespace

// BEHAVIOR: SYSMENU-006
static void test_the_menu_lists_the_rows_in_order_with_their_hints(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  TEST_ASSERT_NOT_NULL(menu->overlay());
  TEST_ASSERT_EQUAL_STRING("", menu->row_status_text(Item::kDiagnostics));
  TEST_ASSERT_EQUAL_STRING("Hold to restart", menu->row_status_text(Item::kRestartRobotCode));
  TEST_ASSERT_EQUAL_STRING("Hold to reboot", menu->row_status_text(Item::kRebootSystemcore));
  TEST_ASSERT_TRUE(std::strlen(menu->row_status_text(Item::kUpdateFirmware)) > 0);

  // Top to bottom: Diagnostics, Restart, Reboot, Update firmware.
  lv_area_t previous = {};
  lv_obj_get_coords(menu->row(Item::kDiagnostics), &previous);
  for (Item item : {Item::kRestartRobotCode, Item::kRebootSystemcore, Item::kUpdateFirmware}) {
    lv_area_t area;
    lv_obj_get_coords(menu->row(item), &area);
    TEST_ASSERT_TRUE_MESSAGE(area.y1 > previous.y1, "rows out of order");
    previous = area;
  }
  delete menu;
}

// BEHAVIOR: SYSMENU-006
static void test_the_menu_fits_inside_the_safe_area_in_both_holds(void) {
  const int32_t sizes[2][2] = {{456, 280}, {280, 456}};
  for (const auto &size : sizes) {
    set_size(size[0], size[1]);
    LVSystemMenu *menu = open_menu(all_usable());
    lv_obj_update_layout(lv_screen_active());
    for (size_t i = 0; i < system_menu::kItemCount; ++i) {
      lv_area_t area;
      lv_obj_get_coords(menu->row(static_cast<Item>(i)), &area);
      TEST_ASSERT_TRUE_MESSAGE(area.x1 >= kInset && area.x2 <= size[0] - 1 - kInset + 1,
                               "a row runs past the safe area sideways");
      TEST_ASSERT_TRUE_MESSAGE(area.y1 >= kInset, "a row starts above the safe area");
    }
    // The first three rows can be reached without scrolling in either hold.
    for (Item item : {Item::kDiagnostics, Item::kRestartRobotCode, Item::kRebootSystemcore}) {
      lv_area_t area;
      lv_obj_get_coords(menu->row(item), &area);
      TEST_ASSERT_TRUE_MESSAGE(area.y2 <= size[1] - kInset,
                               "a row is off the bottom of the screen");
    }
    lv_area_t x;
    lv_obj_get_coords(menu->close_button(), &x);
    TEST_ASSERT_TRUE(x.x1 >= kInset && x.y1 >= kInset);
    delete menu;
  }
}

// BEHAVIOR: SYSMENU-006
static void test_a_disabled_row_says_why_and_does_nothing(void) {
  set_size(456, 280);
  LVSystemMenuModel model = all_usable();
  model.rows[static_cast<size_t>(Item::kRestartRobotCode)].enabled = false;
  model.rows[static_cast<size_t>(Item::kRestartRobotCode)].status = "Robot is enabled";
  LVSystemMenu *menu = open_menu(model);
  TEST_ASSERT_EQUAL_STRING("Robot is enabled", menu->row_status_text(Item::kRestartRobotCode));
  TEST_ASSERT_FALSE_MESSAGE(
      lv_obj_has_flag(menu->row(Item::kRestartRobotCode), LV_OBJ_FLAG_CLICKABLE),
      "a disabled row must not even highlight");

  finger_on(menu->row(Item::kRestartRobotCode));
  advance(system_menu::kConfirmMs + 200);
  finger_off();
  advance(50);
  TEST_ASSERT_EQUAL_INT(0, g_heard.items);
  TEST_ASSERT_EQUAL_INT(0, menu->row_fill_width(Item::kRestartRobotCode));

  // The robot disables, the row comes back: an update re-enables it.
  model.rows[static_cast<size_t>(Item::kRestartRobotCode)] = LVSystemMenuRow();
  menu->update(model);
  TEST_ASSERT_EQUAL_STRING("Hold to restart", menu->row_status_text(Item::kRestartRobotCode));
  TEST_ASSERT_TRUE(lv_obj_has_flag(menu->row(Item::kRestartRobotCode), LV_OBJ_FLAG_CLICKABLE));
  delete menu;
}

// BEHAVIOR: SYSMENU-006, DEVST-003
static void test_the_firmware_line_names_what_is_running(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  lv_obj_t *footer = lv_obj_get_child(menu->list(), static_cast<int32_t>(system_menu::kItemCount));
  TEST_ASSERT_NOT_NULL(footer);
  TEST_ASSERT_EQUAL_STRING("Running firmware v0.3.2 (a1b2c3d)", lv_label_get_text(footer));
  delete menu;
}

// BEHAVIOR: SYSMENU-007
static void test_the_finger_that_opened_the_menu_is_ignored_until_it_lifts(void) {
  set_size(456, 280);
  g_heard = Heard();
  // The finger is already down (the long press) when the menu appears, right where Restart will be.
  LVSystemMenuModel model = all_usable();
  // Build a throwaway to learn where the row lands, then do it for real.
  LVSystemMenu *probe = open_menu(model);
  const lv_point_t where = center_of(probe->row(Item::kRestartRobotCode));
  delete probe;

  g_point = where;
  g_down = true;
  advance(30);  // LVGL has read the finger (a real long press has been down for 700 ms)
  auto *menu = new LVSystemMenu(listener(), model);
  advance(system_menu::kSettleMs + 3000);  // held for seconds
  TEST_ASSERT_FALSE(menu->listening());
  TEST_ASSERT_FALSE(lv_obj_has_flag(menu->row(Item::kRestartRobotCode), LV_OBJ_FLAG_CLICKABLE));
  TEST_ASSERT_EQUAL_INT(0, menu->row_fill_width(Item::kRestartRobotCode));
  TEST_ASSERT_EQUAL_INT(0, g_heard.items);

  finger_off();
  advance(20);
  advance(system_menu::kSettleMs);
  TEST_ASSERT_TRUE(menu->listening());
  TEST_ASSERT_TRUE(lv_obj_has_flag(menu->row(Item::kRestartRobotCode), LV_OBJ_FLAG_CLICKABLE));
  delete menu;
}

// BEHAVIOR: SYSMENU-007
static void test_a_quick_lift_still_waits_out_the_settle_time(void) {
  set_size(456, 280);
  g_heard = Heard();
  finger_off();
  auto *menu = new LVSystemMenu(listener(), all_usable());
  advance(system_menu::kSettleMs - 60);
  TEST_ASSERT_FALSE(menu->listening());
  advance(120);
  TEST_ASSERT_TRUE(menu->listening());
  delete menu;
}

// BEHAVIOR: SYSMENU-008
static void test_a_hold_highlights_at_once_then_fills_and_commits_at_the_end(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  lv_obj_t *row = menu->row(Item::kRebootSystemcore);

  finger_on(row);
  advance(20);
  TEST_ASSERT_TRUE_MESSAGE(lv_obj_has_state(row, LV_STATE_PRESSED),
                           "not highlighted at touch-down");
  TEST_ASSERT_EQUAL_INT(0, menu->row_fill_width(Item::kRebootSystemcore));
  TEST_ASSERT_EQUAL_STRING("Hold to reboot", menu->row_status_text(Item::kRebootSystemcore));

  advance(system_menu::kFillStartMs - 20 + 60);  // 60 ms into the fill
  const int32_t early = menu->row_fill_width(Item::kRebootSystemcore);
  TEST_ASSERT_TRUE_MESSAGE(early > 0, "the fill did not start after 250 ms");
  TEST_ASSERT_EQUAL_STRING("Keep holding to reboot",
                           menu->row_status_text(Item::kRebootSystemcore));

  advance(500);
  const int32_t later = menu->row_fill_width(Item::kRebootSystemcore);
  TEST_ASSERT_TRUE_MESSAGE(later > early, "the fill did not grow");
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_heard.items, "committed before the end");

  advance(system_menu::kConfirmMs);  // well past the end
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_heard.items, "the hold did not commit");
  TEST_ASSERT_EQUAL(Item::kRebootSystemcore, g_heard.last_item);
  advance(2000);  // still held: not again
  TEST_ASSERT_EQUAL_INT(1, g_heard.items);
  finger_off();
  advance(100);
  TEST_ASSERT_EQUAL_INT(1, g_heard.items);
  delete menu;
}

// BEHAVIOR: SYSMENU-008
static void test_lifting_early_cancels_and_the_fill_goes_back(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  finger_on(menu->row(Item::kRestartRobotCode));
  advance(system_menu::kConfirmMs - 200);
  TEST_ASSERT_TRUE(menu->row_fill_width(Item::kRestartRobotCode) > 0);
  finger_off();
  advance(100);
  TEST_ASSERT_EQUAL_INT(0, menu->row_fill_width(Item::kRestartRobotCode));
  TEST_ASSERT_EQUAL_STRING("Hold to restart", menu->row_status_text(Item::kRestartRobotCode));
  advance(5000);
  TEST_ASSERT_EQUAL_INT(0, g_heard.items);
  delete menu;
}

// BEHAVIOR: SYSMENU-008
static void test_moving_the_finger_cancels_the_hold(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  finger_on(menu->row(Item::kRestartRobotCode));
  advance(system_menu::kFillStartMs + 200);
  TEST_ASSERT_TRUE(menu->row_fill_width(Item::kRestartRobotCode) > 0);
  g_point.y += system_menu::kHoldSlopPx + 10;  // the start of a scroll
  advance(40);
  TEST_ASSERT_EQUAL_INT(0, menu->row_fill_width(Item::kRestartRobotCode));
  advance(system_menu::kConfirmMs + 500);  // still down, however long
  TEST_ASSERT_EQUAL_INT(0, g_heard.items);
  finger_off();
  advance(50);
  delete menu;
}

// BEHAVIOR: SYSMENU-008
static void test_a_tap_on_a_hold_row_flashes_its_hint_and_does_nothing(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  lv_obj_t *sub_label = nullptr;
  finger_on(menu->row(Item::kRestartRobotCode));
  advance(80);
  finger_off();
  advance(30);
  TEST_ASSERT_EQUAL_INT(0, g_heard.items);
  TEST_ASSERT_EQUAL_INT(0, menu->row_fill_width(Item::kRestartRobotCode));
  TEST_ASSERT_EQUAL_STRING("Hold to restart", menu->row_status_text(Item::kRestartRobotCode));
  // The hint is shown in the warning color for a moment, then goes quiet again.
  lv_obj_t *column = lv_obj_get_child(menu->row(Item::kRestartRobotCode), 1);
  sub_label = lv_obj_get_child(column, 1);
  TEST_ASSERT_TRUE(
      lv_color_eq(lv_obj_get_style_text_color(sub_label, LV_PART_MAIN), lv_color_hex(0xffba00)));
  advance(system_menu::kHintFlashMs + 50);
  TEST_ASSERT_FALSE(
      lv_color_eq(lv_obj_get_style_text_color(sub_label, LV_PART_MAIN), lv_color_hex(0xffba00)));
  delete menu;
}

// BEHAVIOR: SYSMENU-008
static void test_one_action_at_a_time_and_the_busy_row_stays_full(void) {
  set_size(456, 280);
  LVSystemMenuModel model = all_usable();
  LVSystemMenu *menu = open_menu(model);
  finger_on(menu->row(Item::kRestartRobotCode));
  advance(system_menu::kConfirmMs + 100);
  TEST_ASSERT_EQUAL_INT(1, g_heard.items);
  finger_off();
  advance(50);

  // The owner marks it in progress; its fill stays full and says so.
  const size_t restart = static_cast<size_t>(Item::kRestartRobotCode);
  const size_t reboot = static_cast<size_t>(Item::kRebootSystemcore);
  model.rows[restart].busy = true;
  model.rows[restart].status = "Sending...";
  model.rows[reboot].enabled = false;
  menu->update(model);
  advance(40);
  TEST_ASSERT_EQUAL_STRING("Sending...", menu->row_status_text(Item::kRestartRobotCode));
  TEST_ASSERT_TRUE(menu->row_fill_width(Item::kRestartRobotCode) >=
                   lv_obj_get_width(menu->row(Item::kRestartRobotCode)) - 1);

  // Another row cannot start meanwhile.
  finger_on(menu->row(Item::kRebootSystemcore));
  advance(system_menu::kConfirmMs + 200);
  finger_off();
  advance(50);
  TEST_ASSERT_EQUAL_INT(1, g_heard.items);

  // The request ended without success: not busy any more, the row is ready for another hold.
  model.rows[restart].busy = false;
  model.rows[restart].status = "Couldn't reach the Systemcore";
  model.rows[reboot].enabled = true;
  menu->update(model);
  advance(40);
  TEST_ASSERT_EQUAL_INT(0, menu->row_fill_width(Item::kRestartRobotCode));
  finger_on(menu->row(Item::kRestartRobotCode));
  advance(system_menu::kConfirmMs + 100);
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, g_heard.items, "the row did not take another hold");
  finger_off();
  advance(50);
  delete menu;
}

// BEHAVIOR: SYSMENU-009
static void test_a_tap_on_diagnostics_opens_it_and_a_tap_on_the_x_closes_the_menu(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  finger_on(menu->row(Item::kDiagnostics));
  advance(60);
  finger_off();
  advance(60);
  TEST_ASSERT_EQUAL_INT(1, g_heard.items);
  TEST_ASSERT_EQUAL(Item::kDiagnostics, g_heard.last_item);

  finger_on(menu->close_button());
  advance(60);
  finger_off();
  advance(60);
  TEST_ASSERT_EQUAL_INT(1, g_heard.closes);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_heard.items, "closing must not act");
  delete menu;
}

// BEHAVIOR: SYSMENU-009
static void test_a_touch_just_beside_the_x_still_hits_it(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  lv_obj_update_layout(lv_screen_active());
  lv_area_t a;
  lv_obj_get_coords(menu->close_button(), &a);
  // Left and above the X (and to its right, over the title) count; a point beyond the margin does not.
  const lv_point_t near[] = {{a.x1 - 8, a.y1 + 10}, {a.x1 + 10, a.y1 - 8}, {a.x2 + 8, a.y1 + 10}};
  for (const lv_point_t &p : near) {
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_hit_test(menu->close_button(), &p),
                             "a touch beside the X missed");
  }
  const lv_point_t far[] = {{a.x2 + 40, a.y1 + 10}};
  for (const lv_point_t &p : far) {
    TEST_ASSERT_FALSE(lv_obj_hit_test(menu->close_button(), &p));
  }
  delete menu;
}

// BEHAVIOR: SYSMENU-009
static void test_the_x_and_diagnostics_ignore_a_touch_before_the_menu_listens(void) {
  set_size(456, 280);
  g_heard = Heard();
  finger_off();
  auto *menu = new LVSystemMenu(listener(), all_usable());
  // Synthetic clicks (the host tests' way of tapping) inside the settle time are refused.
  lv_obj_send_event(menu->close_button(), LV_EVENT_CLICKED, nullptr);
  lv_obj_send_event(menu->row(Item::kDiagnostics), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_INT(0, g_heard.closes);
  TEST_ASSERT_EQUAL_INT(0, g_heard.items);
  advance(system_menu::kSettleMs + 50);
  lv_obj_send_event(menu->close_button(), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_INT(1, g_heard.closes);
  delete menu;
}

// BEHAVIOR: SYSMENU-009
static void test_the_menu_reports_idle_after_twenty_seconds_and_a_touch_restarts_it(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  advance(system_menu::kIdleCloseMs - system_menu::kSettleMs - 500);
  TEST_ASSERT_FALSE(menu->idle_expired());
  finger_on(menu->list());  // a touch anywhere restarts the time
  advance(50);
  finger_off();
  advance(system_menu::kIdleCloseMs - 500);
  TEST_ASSERT_FALSE(menu->idle_expired());
  advance(600);
  TEST_ASSERT_TRUE(menu->idle_expired());
  delete menu;
}

// BEHAVIOR: SYSMENU-009
static void test_opening_and_closing_the_menu_leaks_nothing_from_the_lvgl_pool(void) {
  set_size(456, 280);
  lv_mem_monitor_t before;
  lv_mem_monitor(&before);
  for (int i = 0; i < 20; ++i) {
    LVSystemMenu *menu = open_menu(all_usable());
    finger_on(menu->row(Item::kRestartRobotCode));
    advance(400);
    finger_off();
    advance(50);
    delete menu;
  }
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(before.free_size, after.free_size,
                                   "the System menu leaked LVGL pool memory");
  TEST_ASSERT_EQUAL_UINT32(0, lv_obj_get_child_count(lv_layer_top()));
}

// BEHAVIOR: SYSMENU-009
static void test_the_menu_survives_its_overlay_being_deleted_under_it(void) {
  set_size(456, 280);
  LVSystemMenu *menu = open_menu(all_usable());
  lv_obj_delete(menu->overlay());  // anyone cleaning the top layer
  TEST_ASSERT_NULL(menu->overlay());
  advance(100);  // its timer ticks on a menu with nothing left: no crash
  menu->update(all_usable());
  TEST_ASSERT_EQUAL_UINT32(0, lv_obj_get_child_count(lv_layer_top()));
  delete menu;
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(456, 280);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  g_framebuffer.assign(static_cast<size_t>(456) * 280, 0);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(g_display, flush_cb);
  g_pointer = lv_indev_create();
  lv_indev_set_type(g_pointer, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(g_pointer, pointer_read);
  lv_timer_set_period(lv_indev_get_read_timer(g_pointer), 10);

  UNITY_BEGIN();
  RUN_TEST(test_the_menu_lists_the_rows_in_order_with_their_hints);
  RUN_TEST(test_the_menu_fits_inside_the_safe_area_in_both_holds);
  RUN_TEST(test_a_disabled_row_says_why_and_does_nothing);
  RUN_TEST(test_the_firmware_line_names_what_is_running);
  RUN_TEST(test_the_finger_that_opened_the_menu_is_ignored_until_it_lifts);
  RUN_TEST(test_a_quick_lift_still_waits_out_the_settle_time);
  RUN_TEST(test_a_hold_highlights_at_once_then_fills_and_commits_at_the_end);
  RUN_TEST(test_lifting_early_cancels_and_the_fill_goes_back);
  RUN_TEST(test_moving_the_finger_cancels_the_hold);
  RUN_TEST(test_a_tap_on_a_hold_row_flashes_its_hint_and_does_nothing);
  RUN_TEST(test_one_action_at_a_time_and_the_busy_row_stays_full);
  RUN_TEST(test_a_tap_on_diagnostics_opens_it_and_a_tap_on_the_x_closes_the_menu);
  RUN_TEST(test_a_touch_just_beside_the_x_still_hits_it);
  RUN_TEST(test_the_x_and_diagnostics_ignore_a_touch_before_the_menu_listens);
  RUN_TEST(test_the_menu_reports_idle_after_twenty_seconds_and_a_touch_restarts_it);
  RUN_TEST(test_opening_and_closing_the_menu_leaks_nothing_from_the_lvgl_pool);
  RUN_TEST(test_the_menu_survives_its_overlay_being_deleted_under_it);
  return UNITY_END();
}
