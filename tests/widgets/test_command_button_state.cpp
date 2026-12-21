// BEHAVIOR: PAGE-024

#include "command_button_state.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_a_tap_on_an_idle_command_starts_it_and_shows_pressed(void) {
  CommandButtonState s;
  TEST_ASSERT_FALSE(s.displayed_running(1000));
  TEST_ASSERT_TRUE(s.tap(1000));
  TEST_ASSERT_TRUE(s.known_running());
  TEST_ASSERT_TRUE(s.displayed_running(1000));
}

static void test_a_stale_cached_value_never_reverts_a_tap(void) {
  CommandButtonState s;
  // The cache holds false at generation 5, which was already taken before the tap.
  s.on_robot_value(5, false);
  s.tap(1000);
  // The generation has not moved, so the stale false is not read again.
  TEST_ASSERT_FALSE(s.has_new_value(5));
  TEST_ASSERT_TRUE(s.displayed_running(5000));  // long past the hold: still running
}

static void test_a_tap_while_running_cancels_and_shows_inactive_at_once(void) {
  CommandButtonState s;
  TEST_ASSERT_TRUE(s.tap(1000));
  TEST_ASSERT_FALSE(s.tap(1010));  // cancel, mid-hold
  TEST_ASSERT_FALSE(s.known_running());
  TEST_ASSERT_FALSE(s.displayed_running(1010));
  TEST_ASSERT_FALSE(s.holding());
}

static void test_the_robot_ending_the_command_releases_after_the_hold(void) {
  CommandButtonState s;
  s.tap(1000);
  s.on_robot_value(7, false);  // an instant command ends within ~10 ms
  TEST_ASSERT_TRUE(s.displayed_running(1000 + CommandButtonState::kPressedHoldMs - 1));
  TEST_ASSERT_FALSE(s.displayed_running(1000 + CommandButtonState::kPressedHoldMs));
  TEST_ASSERT_FALSE(s.holding());
}

static void test_a_long_command_stays_pressed_until_the_robot_says_it_ended(void) {
  CommandButtonState s;
  s.tap(1000);
  s.on_robot_value(7, true);
  TEST_ASSERT_TRUE(s.displayed_running(3000));
  s.on_robot_value(8, false);
  TEST_ASSERT_FALSE(s.displayed_running(3001));
}

static void test_a_tap_during_the_hold_after_the_command_ended_starts_it_again(void) {
  CommandButtonState s;
  s.tap(1000);
  s.on_robot_value(7, false);
  TEST_ASSERT_TRUE(s.displayed_running(1050));  // the hold still paints pressed
  TEST_ASSERT_TRUE(s.tap(1050));                // but the command is over: start, not cancel
  s.on_robot_value(8, false);                   // the second instant command ends too
  TEST_ASSERT_TRUE(s.displayed_running(1050 + CommandButtonState::kPressedHoldMs - 1));
  TEST_ASSERT_FALSE(s.displayed_running(1050 + CommandButtonState::kPressedHoldMs));
}

static void test_a_tap_during_the_hold_while_the_command_is_running_cancels(void) {
  CommandButtonState s;
  s.tap(1000);
  s.on_robot_value(7, true);
  TEST_ASSERT_FALSE(s.tap(1100));
}

static void test_a_later_robot_value_wins_over_the_echo(void) {
  CommandButtonState s;
  TEST_ASSERT_TRUE(s.tap(1000));
  s.on_robot_value(9, false);  // rejected start: the robot republishes false
  TEST_ASSERT_FALSE(s.known_running());
  s.on_robot_value(10, true);  // started elsewhere (a trigger, auto)
  TEST_ASSERT_TRUE(s.known_running());
  TEST_ASSERT_TRUE(s.displayed_running(900000));
  s.on_robot_value(11, false);
  TEST_ASSERT_FALSE(s.displayed_running(900001));
}

static void test_values_are_taken_only_when_the_generation_moves(void) {
  CommandButtonState s;
  TEST_ASSERT_FALSE(s.has_new_value(0));  // no value yet
  TEST_ASSERT_TRUE(s.has_new_value(3));
  s.on_robot_value(3, true);
  TEST_ASSERT_FALSE(s.has_new_value(3));
  TEST_ASSERT_TRUE(s.has_new_value(4));
  s.skip_value(4);
  TEST_ASSERT_FALSE(s.has_new_value(4));
}

static void test_the_hold_survives_the_clock_wrapping(void) {
  CommandButtonState s;
  const uint32_t start = 0xFFFFFFF0u;
  s.tap(start);
  s.on_robot_value(2, false);
  TEST_ASSERT_TRUE(s.displayed_running(start + 100));  // wrapped past zero, still inside the hold
  TEST_ASSERT_FALSE(s.displayed_running(start + CommandButtonState::kPressedHoldMs));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_tap_on_an_idle_command_starts_it_and_shows_pressed);
  RUN_TEST(test_a_stale_cached_value_never_reverts_a_tap);
  RUN_TEST(test_a_tap_while_running_cancels_and_shows_inactive_at_once);
  RUN_TEST(test_the_robot_ending_the_command_releases_after_the_hold);
  RUN_TEST(test_a_long_command_stays_pressed_until_the_robot_says_it_ended);
  RUN_TEST(test_a_tap_during_the_hold_after_the_command_ended_starts_it_again);
  RUN_TEST(test_a_tap_during_the_hold_while_the_command_is_running_cancels);
  RUN_TEST(test_a_later_robot_value_wins_over_the_echo);
  RUN_TEST(test_values_are_taken_only_when_the_generation_moves);
  RUN_TEST(test_the_hold_survives_the_clock_wrapping);
  return UNITY_END();
}
