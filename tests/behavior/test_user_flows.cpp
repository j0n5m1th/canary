// BEHAVIOR: FLOW-001, FLOW-002, FLOW-003, FLOW-004, FLOW-005, FLOW-006, FLOW-007, FLOW-008, FLOW-009
// BEHAVIOR: FLOW-010
//
// Behavioral tests: whole user workflows on the simulated board (tests/behavior/sim_board.h). Each
// case does what a person at the drive station does -- puts a finger on the glass, drags it, holds it
// -- and asserts what they would then see: which page is up, what the screen says. They sit above
// the unit tests: the pieces (gesture classification, page navigation, the menu's state machine, the
// widgets) each have their own, and these prove the pieces are still wired into one product, so a
// swipe still reaches a page, a tap on the alert count still opens the Alerts page, and the System
// menu still gets out of the way of a swipe.
//
// How to read a case:
//  - The finger helpers (sim::swipe, sim::tap, sim::press_and_hold) feed the REAL FT3168 driver, so
//    gestures are classified by the firmware's own tracker, and arrive in gesture_router_dispatch()
//    exactly as src/main.cpp passes them.
//  - Time is simulated and moves only inside sim::run_ms()/run_until(). Waits are bounded
//    run_until() on what the user can see ("the page is Field"), never a guess at a delay. A case
//    asserts an exact time only where the time IS the requirement (the long press at 700 ms).
//  - Each case runs in its own process (the page manager and the menu keep file-scope state, as in
//    the firmware): tests/behavior/run_cases.cmake runs them one by one, `test_user_flows <case>` runs
//    one, `test_user_flows --list` lists them.
//
// Adding one: write `FLOW_CASE(flow_what_the_user_does) { ... }`; CMake finds it by that macro.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#define LV_USE_PRIVATE_API 1
#include "lvgl.h"

#include "robot_contact/robot_contact_lock.h"
#include "input/robot_contact_touch.h"
#include "drivers/common/touch_gesture.h"
#include "page_keys.h"
#include "pages/page_manager.h"
#include "widgets/page_modal.h"
#include "pages/page_registry.h"
#include "sim_board.h"
#include "sim_touch.h"
#include "system_menu/system_menu.h"
#include "widgets/selectable_state.h"

extern "C" {
#include "unity.h"
}

void setUp(void) {}
void tearDown(void) {}

namespace {

struct FlowCase {
  const char *name;
  void (*run)();
};

std::vector<FlowCase> &registry() {
  static std::vector<FlowCase> cases;
  return cases;
}

struct Registrar {
  Registrar(const char *name, void (*run)()) {
    registry().push_back({name, run});
  }
};

}  // namespace

#define FLOW_CASE(name)                           \
  static void name();                             \
  static Registrar registrar_##name(#name, name); \
  static void name()

namespace {

using sim::Swipe;

// ---- helpers ----------------------------------------------------------------------------------

// Boots, connects, and lets the robot's default page come up: the state a drive team starts from.
void boot_and_connect() {
  sim::boot();
  sim::connect();
  TEST_ASSERT_TRUE_MESSAGE(
      sim::run_until([] { return strcmp(sim::active_page(), "Pre-Match") == 0; }, 500),
      "connecting should land on the default page");
  TEST_ASSERT_TRUE(sim::settle());
  // The board ignores touch while it cannot tell whether the robot is enabled, which is the first
  // kUnknownGraceMs after a connection to a robot that publishes no ControlWord (as here).
  sim::run_ms(robot_contact::kUnknownGraceMs + 200);
}

// What each page looked like the first time this case drew it: coming back to a page must draw the
// same picture, and a page change must change the picture.
std::map<std::string, uint32_t> g_seen_pages;

// Swipes and waits for the page change to land and its slide to finish; asserts the page, and that the
// panel actually shows something new (a page the manager reports but LVGL never drew would pass a key
// check and fail here).
void swipe_to(Swipe dir, const char *expected_page) {
  sim::render();
  const uint32_t before = sim::screen_hash();
  sim::swipe(dir);
  const bool landed =
      sim::run_until([&] { return strcmp(sim::active_page(), expected_page) == 0; }, 500);
  char message[160];
  std::snprintf(message, sizeof(message), "after the swipe the page should be '%s' but it is '%s'",
                expected_page, sim::active_page());
  TEST_ASSERT_TRUE_MESSAGE(landed, message);
  TEST_ASSERT_TRUE(sim::settle());
  sim::render();
  const uint32_t after = sim::screen_hash();
  std::snprintf(message, sizeof(message),
                "the panel should show '%s' after the swipe, but it looks unchanged",
                expected_page);
  TEST_ASSERT_TRUE_MESSAGE(after != before, message);
  auto seen = g_seen_pages.find(expected_page);
  if (seen == g_seen_pages.end()) {
    g_seen_pages[expected_page] = after;
  } else {
    std::snprintf(message, sizeof(message), "'%s' should look the same every time it is shown",
                  expected_page);
    TEST_ASSERT_TRUE_MESSAGE(seen->second == after, message);
  }
}

// A swipe that must NOT change the page: waits long enough for one to land if it were going to, and
// the picture stays exactly as it was (but for the splash, whose spinner never stops).
void swipe_stays_on(Swipe dir, const char *page) {
  sim::render();
  const uint32_t before = sim::screen_hash();
  sim::swipe(dir);
  sim::run_ms(300);
  TEST_ASSERT_EQUAL_STRING(page, sim::active_page());
  if (strcmp(page, "Connecting") != 0) {
    TEST_ASSERT_TRUE_MESSAGE(sim::screen_hash() == before,
                             "a swipe that goes nowhere must not redraw anything");
  }
}

void tap_label(const char *text) {
  lv_obj_t *label = sim::find_label(text);
  char message[120];
  std::snprintf(message, sizeof(message), "'%s' should be on screen to tap", text);
  TEST_ASSERT_NOT_NULL_MESSAGE(label, message);
  int32_t x = 0;
  int32_t y = 0;
  sim::center_of(label, &x, &y);
  sim::tap(x, y);
}

void open_system_menu() {
  sim::press_and_hold(sim::kWidth / 2, sim::kHeight / 2, kLongPressMs + 50);
  sim::lift();
  TEST_ASSERT_TRUE(system_menu_is_open());
}

// Each page carries its own name as its label, so every page looks different from the others.
std::string custom_page_json(int order, const char *label) {
  char json[1024];
  std::snprintf(json, sizeof(json),
                "{\"version\":1,\"order\":%d,\"landscape\":{\"grid\":[8,4]},"
                "\"portrait\":{\"grid\":[4,8]},\"widgets\":["
                "{\"type\":\"numeric\",\"topic\":\"/Robot/Speed\",\"label\":\"%s\",\"decimals\":2,"
                "\"unit\":\" m/s\",\"landscape\":{\"at\":[0,0],\"size\":[4,1]},"
                "\"portrait\":{\"at\":[0,1],\"size\":[4,2]}}]}",
                order, label);
  return json;
}

// The swipe order of the built-in tier: every page that is not hidden, in kBuiltinPages order.
const char *const kBuiltinOrder[] = {"Pre-Match", "FMS",      "Swerve", "Field",  "Alerts",
                                     "Radio",     "Overview", "System", "Factory"};
constexpr size_t kBuiltinOrderCount = sizeof(kBuiltinOrder) / sizeof(kBuiltinOrder[0]);

}  // namespace

// =================================================================================================
// FLOW-001: boot, connect, drop
// =================================================================================================

FLOW_CASE(flow_boot_connect_and_drop) {
  sim::boot();
  // Powered on, no server yet: the Connecting splash, and nothing else to swipe to.
  TEST_ASSERT_EQUAL_STRING("Connecting", sim::active_page());

  sim::connect();
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "Pre-Match") == 0; }, 500));

  // The link drops: back to the splash at once, whatever page the robot last asked for.
  sim::disconnect();
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "Connecting") == 0; }, 500));

  // The robot comes back: the board returns to what the robot has asked for (the default here).
  sim::connect();
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "Pre-Match") == 0; }, 500));
}

// =================================================================================================
// FLOW-009: touch is off while the robot is enabled (or cannot be told apart from enabled)
// =================================================================================================

FLOW_CASE(flow_touch_is_ignored_until_the_robot_is_known_not_to_be_enabled) {
  sim::boot();
  sim::connect();
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "Pre-Match") == 0; }, 500));
  TEST_ASSERT_TRUE(sim::settle());

  sim::run_ms(300);  // the lock is evaluated every 250 ms: let it see the new connection
  // Just connected, no ControlWord yet: the board treats the robot as enabled. A swipe, and a long
  // press, do nothing.
  sim::swipe(Swipe::kLeft);
  sim::run_ms(300);
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());
  TEST_ASSERT_TRUE(robot_contact_touch_blocked());
  // Touch is off, but the robot is not known to be enabled: no border.
  TEST_ASSERT_FALSE(robot_contact_touch_border_shown());
  sim::press_and_hold(sim::kWidth / 2, sim::kHeight / 2, kLongPressMs + 100);
  sim::lift();
  TEST_ASSERT_FALSE(system_menu_is_open());

  // The robot can still move the page over NT4: that is not touch.
  sim::robot_selects_page("FMS");
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "FMS") == 0; }, 500));

  // Once the grace is over the board knows nothing can be enabled that it could tell about, and
  // touch works again.
  sim::run_ms(robot_contact::kUnknownGraceMs + 200);
  swipe_to(Swipe::kLeft, "Swerve");
  open_system_menu();
}

// robot_state's bits: enabled (1 << 58) with a Driver Station attached (1 << 61).
constexpr uint64_t kEnabledWithDs = (1ull << 58) | (1ull << 61);

FLOW_CASE(flow_an_enabled_robot_turns_touch_off_and_a_disabled_one_turns_it_back_on) {
  boot_and_connect();
  sim::robot_publishes_control_word(0);  // disabled, no Driver Station: touch works
  sim::run_ms(600);
  swipe_to(Swipe::kLeft, "FMS");

  // The robot enables. A swipe and a long press do nothing; the robot can still move the page.
  sim::robot_publishes_control_word(kEnabledWithDs);
  sim::run_ms(600);
  TEST_ASSERT_TRUE(robot_contact_touch_border_shown());
  sim::swipe(Swipe::kLeft);
  sim::run_ms(400);
  TEST_ASSERT_EQUAL_STRING("FMS", sim::active_page());
  sim::press_and_hold(sim::kWidth / 2, sim::kHeight / 2, kLongPressMs + 100);
  sim::lift();
  TEST_ASSERT_FALSE(system_menu_is_open());
  sim::robot_selects_page("Swerve");
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "Swerve") == 0; }, 500));

  // The link drops under the enabled robot: touch stays off for a while (a drop is not a disabled
  // robot), but the splash does not wear the border: nothing is connected to be enabled.
  sim::disconnect();
  sim::run_ms(600);
  TEST_ASSERT_TRUE(robot_contact_touch_blocked());
  TEST_ASSERT_FALSE(robot_contact_touch_border_shown());
  sim::connect();
  sim::robot_publishes_control_word(kEnabledWithDs);
  sim::run_ms(600);
  TEST_ASSERT_TRUE(robot_contact_touch_border_shown());

  // It disables: touch works at once, and the border is gone.
  sim::robot_publishes_control_word(0);
  sim::run_ms(600);
  TEST_ASSERT_FALSE(robot_contact_touch_border_shown());
  TEST_ASSERT_FALSE(robot_contact_touch_blocked());
  swipe_to(Swipe::kLeft, "Field");
}

FLOW_CASE(flow_the_robot_enabling_closes_the_menu_and_leaves_diagnostics) {
  boot_and_connect();
  sim::robot_publishes_control_word(0);
  sim::run_ms(600);
  open_system_menu();
  sim::run_ms(500);

  // The robot enables with the menu open: nothing on it could be used now, so it closes.
  sim::robot_publishes_control_word(kEnabledWithDs);
  TEST_ASSERT_TRUE(sim::run_until([] { return !system_menu_is_open(); }, 1000));

  // The same for the diagnostics page, whose exit is touch.
  sim::robot_publishes_control_word(0);
  sim::run_ms(600);
  open_system_menu();
  sim::run_ms(500);
  tap_label("Diagnostics");
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "diagnostics") == 0; }, 500));
  sim::robot_publishes_control_word(kEnabledWithDs);
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "Pre-Match") == 0; }, 1000));
}

FLOW_CASE(flow_swipes_do_nothing_without_a_server) {
  sim::boot();
  swipe_stays_on(Swipe::kLeft, "Connecting");
  swipe_stays_on(Swipe::kRight, "Connecting");
  swipe_stays_on(Swipe::kUp, "Connecting");
  swipe_stays_on(Swipe::kDown, "Connecting");
}

FLOW_CASE(flow_reconnect_returns_to_the_page_the_robot_asked_for) {
  boot_and_connect();
  swipe_to(Swipe::kLeft, "FMS");
  swipe_to(Swipe::kLeft, "Swerve");

  sim::disconnect();
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "Connecting") == 0; }, 500));
  sim::connect();
  // The request is still Swerve: the board lands on it, not on the default.
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "Swerve") == 0; }, 500));
}

// =================================================================================================
// FLOW-002: swiping through the pages of a tier
// =================================================================================================

FLOW_CASE(flow_swipe_left_walks_every_page_and_wraps) {
  boot_and_connect();
  for (size_t i = 1; i < kBuiltinOrderCount; ++i) {
    swipe_to(Swipe::kLeft, kBuiltinOrder[i]);
    // Every page change goes through the request, like any other client's.
    TEST_ASSERT_EQUAL_STRING(kBuiltinOrder[i], sim::requested_page().c_str());
  }
  // Past the last page, round to the first. Hidden pages (diagnostics, SafeAreaCalib, Connecting)
  // are never on the way.
  swipe_to(Swipe::kLeft, "Pre-Match");
}

FLOW_CASE(flow_swipe_right_walks_back_and_wraps) {
  boot_and_connect();
  // From the first page, back goes to the last.
  swipe_to(Swipe::kRight, kBuiltinOrder[kBuiltinOrderCount - 1]);
  for (size_t i = kBuiltinOrderCount - 1; i-- > 0;) {
    swipe_to(Swipe::kRight, kBuiltinOrder[i]);
  }
}

FLOW_CASE(flow_swipes_back_and_forth_return_to_the_same_page) {
  boot_and_connect();
  swipe_to(Swipe::kLeft, "FMS");
  swipe_to(Swipe::kLeft, "Swerve");
  swipe_to(Swipe::kRight, "FMS");
  swipe_to(Swipe::kRight, "Pre-Match");
}

FLOW_CASE(flow_the_page_slides_in_and_the_old_one_is_gone) {
  boot_and_connect();
  sim::swipe(Swipe::kLeft);
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "FMS") == 0; }, 500));
  // The slide is a real animation on the simulated clock: it runs, and it ends.
  TEST_ASSERT_TRUE(sim::settle(1000));
  TEST_ASSERT_FALSE(sim::animating());
  TEST_ASSERT_EQUAL_STRING("FMS", sim::active_page());
}

FLOW_CASE(flow_two_quick_swipes_each_move_one_page) {
  boot_and_connect();
  // The second swipe starts before the first page change has been confirmed by the page manager:
  // it must continue from the page the first one asked for, not from the stale one on screen.
  sim::swipe(Swipe::kLeft, 140, 60);
  sim::swipe(Swipe::kLeft, 140, 60);
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "Swerve") == 0; }, 800));
}

// =================================================================================================
// FLOW-003: swiping between tiers
// =================================================================================================

FLOW_CASE(flow_up_and_down_with_only_the_builtin_tier_stay_put) {
  boot_and_connect();
  swipe_to(Swipe::kLeft, "FMS");
  // No custom pages and no cameras: there is nowhere to go.
  swipe_stays_on(Swipe::kUp, "FMS");
  swipe_stays_on(Swipe::kDown, "FMS");
}

FLOW_CASE(flow_tier_swipes_resume_where_each_tier_was_left) {
  boot_and_connect();
  // The robot publishes two custom pages (order 1 and 2), as a robot program would at startup.
  sim::robot_publishes_page("Alpha", custom_page_json(1, "Alpha"));
  sim::robot_publishes_page("Beta", custom_page_json(2, "Beta"));
  sim::run_ms(1500);  // the loader batches and settles a page set before registering it

  swipe_to(Swipe::kLeft, "FMS");
  swipe_to(Swipe::kLeft, "Swerve");

  // Up: into the custom tier, at its first page.
  swipe_to(Swipe::kUp, "Alpha");
  // Within the tier left/right steps through the custom pages, wrapping.
  swipe_to(Swipe::kLeft, "Beta");
  swipe_to(Swipe::kLeft, "Alpha");
  swipe_to(Swipe::kLeft, "Beta");

  // Down: back to the built-in tier, to the page it was left on, not its first.
  swipe_to(Swipe::kDown, "Swerve");
  // And up again resumes Beta.
  swipe_to(Swipe::kUp, "Beta");
}

FLOW_CASE(flow_all_three_tiers_cycle_with_up_and_a_camera_page_appears_and_goes) {
  boot_and_connect();
  sim::robot_publishes_page("Alpha", custom_page_json(1, "Alpha"));
  sim::robot_publishes_camera("Front");
  sim::run_ms(1500);

  // Built-in -> custom -> cameras -> built-in, one tier per swipe up.
  swipe_to(Swipe::kUp, "Alpha");
  swipe_to(Swipe::kUp, "Cam:Front");
  swipe_to(Swipe::kUp, "Pre-Match");
  // Down goes the other way round.
  swipe_to(Swipe::kDown, "Cam:Front");
  swipe_to(Swipe::kDown, "Alpha");
  swipe_to(Swipe::kDown, "Pre-Match");
}

// =================================================================================================
// FLOW-004: the alert count opens the Alerts page
// =================================================================================================

FLOW_CASE(flow_tapping_the_alert_count_opens_alerts_then_swiping_continues_from_there) {
  boot_and_connect();
  sim::set_active_alerts(3);
  sim::run_ms(600);  // the card re-reads the alert table at its own poll rate
  TEST_ASSERT_TRUE(sim::on_screen("Alert Count"));
  TEST_ASSERT_TRUE_MESSAGE(sim::on_screen("3"), "the card shows how many alerts are active");

  tap_label("Alert Count");
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "Alerts") == 0; }, 500));
  TEST_ASSERT_EQUAL_STRING("Alerts", sim::requested_page().c_str());
  TEST_ASSERT_TRUE(sim::settle());

  // The tap took the same route as a swipe, so swiping carries on from the Alerts page.
  swipe_to(Swipe::kLeft, "Radio");
  swipe_to(Swipe::kRight, "Alerts");
  swipe_to(Swipe::kRight, "Field");
}

FLOW_CASE(flow_a_swipe_that_starts_on_the_alert_count_swipes_instead_of_tapping) {
  boot_and_connect();
  sim::set_active_alerts(1);
  sim::run_ms(600);
  lv_obj_t *card = sim::find_label("Alert Count");
  TEST_ASSERT_NOT_NULL(card);
  int32_t x = 0;
  int32_t y = 0;
  sim::center_of(card, &x, &y);

  sim::swipe_from(x + 60, y, Swipe::kLeft);
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "FMS") == 0; }, 500));
  // Never took a detour through the Alerts page.
  TEST_ASSERT_EQUAL_STRING("FMS", sim::requested_page().c_str());
}

// =================================================================================================
// FLOW-005: touches that are not gestures
// =================================================================================================

FLOW_CASE(flow_a_tap_on_empty_glass_changes_nothing) {
  boot_and_connect();
  sim::tap(sim::kWidth / 2, sim::kHeight - 30);
  sim::run_ms(300);
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());
  TEST_ASSERT_FALSE(system_menu_is_open());
}

FLOW_CASE(flow_a_short_slow_brush_does_not_change_page) {
  boot_and_connect();
  // 50 px over a full second: too short for a swipe and too slow for a flick.
  sim::swipe(Swipe::kLeft, 50, 1000);
  sim::run_ms(300);
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());
  TEST_ASSERT_FALSE(system_menu_is_open());
}

FLOW_CASE(flow_a_quick_short_flick_does_change_page) {
  boot_and_connect();
  // 60 px in 100 ms: shorter than a full swipe but fast enough to be deliberate.
  sim::swipe(Swipe::kLeft, 60, 100);
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "FMS") == 0; }, 500));
}

FLOW_CASE(flow_a_diagonal_drag_is_not_a_swipe) {
  boot_and_connect();
  sim::press_and_hold(sim::kWidth / 2, sim::kHeight / 2, 10);
  // Equal travel in both axes: ambiguous, so ignored rather than guessed.
  for (int step = 1; step <= 10; ++step) {
    sim_touch::set_finger(true, sim::kWidth / 2 - step * 12, sim::kHeight / 2 - step * 12);
    sim::run_ms(10);
  }
  sim::lift();
  sim::run_ms(300);
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());
}

// =================================================================================================
// FLOW-006: the robot moves the page too
// =================================================================================================

FLOW_CASE(flow_swiping_continues_from_a_page_the_robot_selected) {
  boot_and_connect();
  swipe_to(Swipe::kLeft, "FMS");

  // Robot code switches to the Field page (say, on auto start).
  sim::robot_selects_page("Field");
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "Field") == 0; }, 500));
  TEST_ASSERT_TRUE(sim::settle());

  // The next swipe is relative to Field, not to the FMS the person last swiped to.
  swipe_to(Swipe::kLeft, "Alerts");
  swipe_to(Swipe::kRight, "Field");
}

FLOW_CASE(flow_an_unknown_page_request_leaves_the_screen_alone) {
  boot_and_connect();
  sim::robot_selects_page("NoSuchPage");
  sim::run_ms(300);
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());
  // And swiping still works afterwards.
  swipe_to(Swipe::kLeft, "FMS");
}

// =================================================================================================
// FLOW-007: the System menu
// =================================================================================================

FLOW_CASE(flow_a_long_press_opens_the_menu_at_700_ms_and_not_before) {
  boot_and_connect();
  const int32_t x = sim::kWidth / 2;
  const int32_t y = sim::kHeight / 2;

  // A finger resting for a while but lifted early is nothing: no menu, and no page change.
  sim::press_and_hold(x, y, kLongPressMs - 150);
  TEST_ASSERT_FALSE(system_menu_is_open());
  sim::lift();
  sim::run_ms(300);
  TEST_ASSERT_FALSE(system_menu_is_open());
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());

  // Held to the mark, the menu opens while the finger is still down (not on release).
  const uint32_t start = sim::now_ms();
  sim::press_and_hold(x, y, 1);
  TEST_ASSERT_TRUE(sim::run_until([] { return system_menu_is_open(); }, kLongPressMs + 100));
  const uint32_t opened_after = sim::now_ms() - start;
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32(kLongPressMs, opened_after);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(kLongPressMs + 60, opened_after);
  sim::lift();
  TEST_ASSERT_TRUE(system_menu_is_open());
  TEST_ASSERT_TRUE(sim::on_screen("Diagnostics"));
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());
}

FLOW_CASE(flow_a_touch_controller_nack_while_holding_does_not_cancel_the_long_press) {
  boot_and_connect();
  sim::press_and_hold(sim::kWidth / 2, sim::kHeight / 2, 400);
  // The controller NACKs a few reads in a row mid-hold (the driver holds the finger through up to
  // three), as it does now and then on the real board: the hold must survive it.
  sim_touch::fail_next_reads(3);
  sim::run_ms(kLongPressMs);
  TEST_ASSERT_TRUE(system_menu_is_open());
  sim::lift();
}

FLOW_CASE(flow_swipe_right_closes_the_menu_and_leaves_the_page_where_it_was) {
  boot_and_connect();
  swipe_to(Swipe::kLeft, "FMS");
  sim::render();
  const uint32_t page_alone = sim::screen_hash();
  open_system_menu();
  sim::run_ms(500);  // past the touch that opened it
  TEST_ASSERT_TRUE_MESSAGE(sim::screen_hash() != page_alone,
                           "the menu should be drawn over the page");

  sim::swipe(Swipe::kRight);
  TEST_ASSERT_TRUE(sim::run_until([] { return !system_menu_is_open(); }, 500));
  sim::render();
  TEST_ASSERT_TRUE_MESSAGE(sim::screen_hash() == page_alone,
                           "closing the menu must restore the page exactly as it was");
  // The swipe that closed the menu was the menu's: the page did not also step back.
  sim::run_ms(300);
  TEST_ASSERT_EQUAL_STRING("FMS", sim::active_page());
}

FLOW_CASE(flow_swipes_do_not_navigate_behind_an_open_menu_or_just_after_it_closes) {
  boot_and_connect();
  open_system_menu();
  sim::run_ms(500);

  // Behind the menu: swiping left or up must not turn pages underneath it.
  sim::swipe(Swipe::kLeft);
  sim::run_ms(300);
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());
  TEST_ASSERT_TRUE_MESSAGE(sim::requested_page() != "FMS",
                           "no page request went out behind the menu");

  system_menu_close();
  // The hold-off after a modal closes: a swipe made at once is a leftover of the touch that closed it.
  sim::swipe(Swipe::kLeft, 140, 60);
  sim::run_ms(200);
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());

  // Once it is over, swiping works again.
  sim::run_ms(SelectableLimits::kNavigationHoldoffMs + 200);
  swipe_to(Swipe::kLeft, "FMS");
}

FLOW_CASE(flow_a_long_press_on_the_alert_count_belongs_to_the_card_not_the_menu) {
  boot_and_connect();
  sim::set_active_alerts(2);
  sim::run_ms(600);
  lv_obj_t *card = sim::find_label("Alert Count");
  TEST_ASSERT_NOT_NULL(card);
  int32_t x = 0;
  int32_t y = 0;
  sim::center_of(card, &x, &y);
  sim::press_and_hold(x, y, kLongPressMs + 200);
  sim::lift();
  sim::run_ms(100);
  TEST_ASSERT_FALSE_MESSAGE(system_menu_is_open(),
                            "a hold on a widget that acts on a touch must not open the menu");
}

FLOW_CASE(flow_a_long_press_on_a_camera_page_does_not_open_the_menu) {
  boot_and_connect();
  sim::robot_publishes_camera("Front");
  sim::run_ms(1500);
  swipe_to(Swipe::kUp, "Cam:Front");
  sim::press_and_hold(sim::kWidth / 2, sim::kHeight / 2, kLongPressMs + 200);
  sim::lift();
  sim::run_ms(100);
  TEST_ASSERT_FALSE_MESSAGE(system_menu_is_open(),
                            "the camera's frames would paint over the menu: swipe away first");
}

// =================================================================================================
// FLOW-008: Diagnostics from the menu, and back
// =================================================================================================

FLOW_CASE(flow_menu_to_diagnostics_and_back_with_a_swipe) {
  boot_and_connect();
  swipe_to(Swipe::kLeft, "FMS");
  open_system_menu();
  sim::run_ms(500);

  tap_label("Diagnostics");
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "diagnostics") == 0; }, 500));
  TEST_ASSERT_FALSE(system_menu_is_open());
  // Opening it is local: the robot's request is untouched.
  TEST_ASSERT_EQUAL_STRING("FMS", sim::requested_page().c_str());
  TEST_ASSERT_TRUE(sim::settle());
  sim::run_ms(SelectableLimits::kNavigationHoldoffMs + 200);

  // Left/right swipes do not page away from it (it is a modal); a swipe right leaves it.
  swipe_stays_on(Swipe::kLeft, "diagnostics");
  sim::run_ms(SelectableLimits::kNavigationHoldoffMs + 200);
  sim::swipe(Swipe::kRight);
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "FMS") == 0; }, 500));
}

FLOW_CASE(flow_diagnostics_stays_up_through_a_connection_drop_and_return) {
  boot_and_connect();
  open_system_menu();
  sim::run_ms(500);
  tap_label("Diagnostics");
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "diagnostics") == 0; }, 500));

  // The link drops while the person is reading the diagnostics: it is the page for exactly that,
  // so it stays; and it stays when the link comes back.
  sim::disconnect();
  sim::run_ms(500);
  TEST_ASSERT_EQUAL_STRING("diagnostics", sim::active_page());
  sim::connect();
  sim::run_ms(500);
  TEST_ASSERT_EQUAL_STRING("diagnostics", sim::active_page());

  // Leaving returns to the page it opened over, still current. The reconnect started the unknown
  // robot grace, which keeps touch off for a few seconds.
  sim::run_ms(robot_contact::kUnknownGraceMs + SelectableLimits::kNavigationHoldoffMs + 200);
  sim::swipe(Swipe::kRight);
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "Pre-Match") == 0; }, 500));
}

FLOW_CASE(flow_diagnostics_exit_button_leaves_it) {
  boot_and_connect();
  swipe_to(Swipe::kLeft, "FMS");
  open_system_menu();
  sim::run_ms(500);
  tap_label("Diagnostics");
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "diagnostics") == 0; }, 500));
  sim::run_ms(SelectableLimits::kNavigationHoldoffMs + 200);

  // The X in the corner of the page.
  lv_obj_t *exit_label = sim::find_label(LV_SYMBOL_CLOSE);
  TEST_ASSERT_NOT_NULL_MESSAGE(exit_label, "the diagnostics page shows an X to leave by");
  int32_t x = 0;
  int32_t y = 0;
  sim::center_of(exit_label, &x, &y);
  sim::tap(x, y);
  TEST_ASSERT_TRUE(sim::run_until([] { return strcmp(sim::active_page(), "FMS") == 0; }, 500));
}

// =================================================================================================
// The runner
// =================================================================================================

int main(int argc, char **argv) {
  if (argc == 2 && std::strcmp(argv[1], "--list") == 0) {
    for (const FlowCase &flow : registry()) {
      std::printf("%s\n", flow.name);
    }
    return 0;
  }
  if (argc != 2) {
    std::fprintf(stderr, "usage: %s --list | <case>\n", argv[0]);
    return 2;
  }
  for (const FlowCase &flow : registry()) {
    if (std::strcmp(flow.name, argv[1]) == 0) {
      UNITY_BEGIN();
      UnityDefaultTestRun(flow.run, flow.name, 0);
      // How much board time the case really simulated: fast on the wall clock, not in board time.
      std::printf("[sim] %s: %lu ms of board time, %lu frames rendered\n", flow.name,
                  static_cast<unsigned long>(sim::now_ms()),
                  static_cast<unsigned long>(sim::frames_flushed()));
      return UNITY_END();
    }
  }
  std::fprintf(stderr, "no such case: %s\n", argv[1]);
  return 2;
}

// =================================================================================================
// FLOW-010: the robot excludes built-in pages
// =================================================================================================

FLOW_CASE(flow_swipes_skip_excluded_pages) {
  boot_and_connect();
  sim::robot_excludes_pages({"FMS", "Swerve", "Field", "Alerts", "Radio", "Overview"});
  sim::run_ms(100);
  TEST_ASSERT_EQUAL_STRING("Pre-Match", sim::active_page());

  // Left from Pre-Match lands on the next page still allowed, and the ends wrap over the gap.
  swipe_to(Swipe::kLeft, "System");
  swipe_to(Swipe::kLeft, "Factory");
  swipe_to(Swipe::kLeft, "Pre-Match");
  swipe_to(Swipe::kRight, "Factory");

  // Excluding the page being looked at moves off it without a touch.
  sim::robot_excludes_pages({"Factory"});
  TEST_ASSERT_TRUE(
      sim::run_until([] { return strcmp(sim::active_page(), "Pre-Match") == 0; }, 500));
}
