// The screen policy's feed: the Robot state it hands the board (decoded by robot_contact, see
// test_robot_contact), and the page inputs the same poll hands the board (a page change as
// activity, the active page's held-on flag).
//
// BEHAVIOR: DISP-014 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "display_power/display_power_feed.h"

#include "robot_contact/robot_contact.h"

extern "C" {
#include "unity.h"
}

// What the main loop would have handed the board: the last state the feed set.
static robot_contact::RobotState g_board_state;
static int g_board_updates = 0;

// The real one is in board_amoled164.cpp / board_lcd147.cpp; the feed only needs
// this one call, so the test provides it.
void canary_board_set_robot_state(const robot_contact::RobotState &state) {
  g_board_state = state;
  ++g_board_updates;
}

// What else the feed hands the board: a page change as activity, and the active
// page's held-on flag.
static int g_activity_notes = 0;
static int g_held_on_sets = 0;
static bool g_last_held_on = true;  // poison: must be overwritten

void canary_board_note_activity() {
  ++g_activity_notes;
}

void canary_board_set_display_held_on(bool held_on) {
  g_last_held_on = held_on;
  ++g_held_on_sets;
}

// What the page manager would answer (the real page_manager.cpp would drag in LVGL, the page
// registry and a page actually on screen): C++ linkage, as pages/page_manager.h declares them.
static uint32_t g_page_changes = 0;
static bool g_page_keeps_display_awake = false;

uint32_t page_manager_page_change_count() {
  return g_page_changes;
}

bool page_manager_active_page_keeps_display_awake() {
  return g_page_keeps_display_awake;
}

void setUp() {
  robot_contact::detail::g_state = robot_contact::RobotState{};
  g_board_state = robot_contact::RobotState{true, true, true};  // poison: must be overwritten
  // Which page changes the feed has already seen is its own state, kept between cases: let it see
  // this case's count first, then clear what the cases assert on.
  g_page_changes = 0;
  g_page_keeps_display_awake = false;
  display_power_feed_poll();
  g_board_updates = 0;
  g_activity_notes = 0;
  g_held_on_sets = 0;
  g_last_held_on = true;  // poison: must be overwritten
}

void tearDown() {}

static void test_the_robot_state_reaches_the_board(void) {
  robot_contact::detail::g_state = robot_contact::RobotState{true, true, true, true};
  display_power_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_board_updates);
  TEST_ASSERT_TRUE(g_board_state.known);
  TEST_ASSERT_TRUE(g_board_state.enabled);
  TEST_ASSERT_TRUE(g_board_state.fms_attached);
  TEST_ASSERT_TRUE(g_board_state.ds_attached);
}

static void test_a_page_change_wakes_the_screen_once_per_change(void) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, g_activity_notes, "a page that stays up is not activity");
  for (int i = 0; i < 100; ++i) {
    display_power_feed_poll();
  }
  TEST_ASSERT_EQUAL_INT(0, g_activity_notes);

  ++g_page_changes;  // a swipe, a page request from robot code, a reconnect's fallback...
  display_power_feed_poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_activity_notes, "a page change must wake a dimmed screen");
  display_power_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_activity_notes);  // the same count is not a new change

  g_page_changes += 3;  // several pages came and went between two iterations
  display_power_feed_poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, g_activity_notes,
                                "one wake per detected change, not one per page");
}

static void test_the_pages_held_on_flag_reaches_the_board_every_poll(void) {
  // The page inputs do not depend on the Robot state.
  g_page_keeps_display_awake = true;
  display_power_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_held_on_sets);
  TEST_ASSERT_TRUE_MESSAGE(g_last_held_on, "a page meant to be watched holds the screen on");

  g_page_keeps_display_awake = false;
  display_power_feed_poll();
  TEST_ASSERT_EQUAL_INT(2, g_held_on_sets);
  TEST_ASSERT_FALSE_MESSAGE(g_last_held_on, "leaving it must release the hold");

  for (int i = 0; i < 100; ++i) {
    display_power_feed_poll();
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(102, g_held_on_sets,
                                "the flag goes out every iteration, not every 250 ms");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_robot_state_reaches_the_board);
  RUN_TEST(test_a_page_change_wakes_the_screen_once_per_change);
  RUN_TEST(test_the_pages_held_on_flag_reaches_the_board_every_poll);
  return UNITY_END();
}
