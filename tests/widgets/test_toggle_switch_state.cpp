// What a toggle switch shows and what a tap publishes, from what it knows about the boolean it is
// bound to (the pure logic behind NT4ToggleSwitch).
//
// BEHAVIOR: PAGE-043 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "toggle_switch_state.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_nothing_is_known_until_a_value_arrives(void) {
  ToggleSwitchState s;
  TEST_ASSERT_FALSE(s.known());
  TEST_ASSERT_FALSE(s.on());
}

static void test_a_tap_on_an_unknown_switch_sends_true_and_shows_on(void) {
  ToggleSwitchState s;
  TEST_ASSERT_TRUE(s.tap());
  TEST_ASSERT_TRUE(s.known());
  TEST_ASSERT_TRUE(s.on());
}

static void test_taps_alternate(void) {
  ToggleSwitchState s;
  TEST_ASSERT_TRUE(s.tap());
  TEST_ASSERT_FALSE(s.tap());
  TEST_ASSERT_TRUE(s.tap());
  TEST_ASSERT_TRUE(s.on());
}

static void test_a_tap_sends_the_opposite_of_what_the_robot_last_said(void) {
  ToggleSwitchState s;
  s.on_robot_value(3, true);
  TEST_ASSERT_TRUE(s.known());
  TEST_ASSERT_TRUE(s.on());
  TEST_ASSERT_FALSE(s.tap());  // on -> off
  s.on_robot_value(4, false);
  TEST_ASSERT_TRUE(s.tap());  // off -> on
}

static void test_a_stale_cached_value_never_reverts_a_tap(void) {
  ToggleSwitchState s;
  // The cache holds true at generation 5, taken before the tap.
  s.on_robot_value(5, true);
  TEST_ASSERT_FALSE(s.tap());  // the board wrote false; the server will not echo it back
  // The generation has not moved, so the stale true is not read again.
  TEST_ASSERT_FALSE(s.has_new_value(5));
  TEST_ASSERT_FALSE(s.on());
}

static void test_a_later_robot_value_wins_over_the_echo(void) {
  ToggleSwitchState s;
  s.tap();  // echo: on
  TEST_ASSERT_TRUE(s.has_new_value(7));
  s.on_robot_value(7, false);  // the robot answered with something else
  TEST_ASSERT_FALSE(s.on());
  TEST_ASSERT_TRUE(s.known());
}

static void test_values_are_taken_only_when_the_generation_moves(void) {
  ToggleSwitchState s;
  TEST_ASSERT_FALSE_MESSAGE(s.has_new_value(0), "generation 0 means no value yet");
  TEST_ASSERT_TRUE(s.has_new_value(1));
  s.on_robot_value(1, true);
  TEST_ASSERT_FALSE(s.has_new_value(1));
  TEST_ASSERT_TRUE(s.has_new_value(2));
}

static void test_a_value_that_is_not_a_boolean_is_skipped_once(void) {
  ToggleSwitchState s;
  TEST_ASSERT_TRUE(s.has_new_value(4));
  s.skip_value(4);
  TEST_ASSERT_FALSE(s.has_new_value(4));
  TEST_ASSERT_FALSE(s.known());  // still unknown: the switch stays dimmed
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_known_until_a_value_arrives);
  RUN_TEST(test_a_tap_on_an_unknown_switch_sends_true_and_shows_on);
  RUN_TEST(test_taps_alternate);
  RUN_TEST(test_a_tap_sends_the_opposite_of_what_the_robot_last_said);
  RUN_TEST(test_a_stale_cached_value_never_reverts_a_tap);
  RUN_TEST(test_a_later_robot_value_wins_over_the_echo);
  RUN_TEST(test_values_are_taken_only_when_the_generation_moves);
  RUN_TEST(test_a_value_that_is_not_a_boolean_is_skipped_once);
  return UNITY_END();
}
