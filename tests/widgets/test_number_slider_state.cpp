// The number slider's position-to-value mapping and when a drag publishes (the pure logic behind
// NT4NumberSlider).
//
// BEHAVIOR: PAGE-044, PAGE-045 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "number_slider_state.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

using number_slider::value_from_position;

// ---- position -> value ---------------------------------------------------------------------------------

static void test_the_ends_of_the_slider_are_the_ends_of_the_range(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, value_from_position(0, 0.0, 100.0, 0));
  TEST_ASSERT_EQUAL_DOUBLE(100.0, value_from_position(lv_bar_gauge::kBarResolution, 0.0, 100.0, 0));
  TEST_ASSERT_EQUAL_DOUBLE(-1.0, value_from_position(0, -1.0, 1.0, 2));
  TEST_ASSERT_EQUAL_DOUBLE(1.0, value_from_position(lv_bar_gauge::kBarResolution, -1.0, 1.0, 2));
}

static void test_a_position_off_the_scale_is_clamped(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, value_from_position(-50, 0.0, 10.0, 1));
  TEST_ASSERT_EQUAL_DOUBLE(10.0, value_from_position(5000, 0.0, 10.0, 1));
}

static void test_the_value_is_snapped_to_the_step_of_the_decimals(void) {
  // Whole numbers: 0.4 of a 0..100 slider is exactly 40; 0.4004 would still be 40.
  TEST_ASSERT_EQUAL_DOUBLE(40.0, value_from_position(400, 0.0, 100.0, 0));
  TEST_ASSERT_EQUAL_DOUBLE(33.0, value_from_position(333, 0.0, 100.0, 0));
  // Tenths on a 0..10 range: 3 steps of a tenth is exactly 0.3, not 0.30000000000000004, so what is
  // published is what is shown.
  TEST_ASSERT_EQUAL_DOUBLE(0.3, value_from_position(30, 0.0, 10.0, 1));
  TEST_ASSERT_EQUAL_DOUBLE(3.3, value_from_position(333, 0.0, 10.0, 1));
  TEST_ASSERT_EQUAL_DOUBLE(0.7, value_from_position(70, 0.0, 10.0, 1));
}

static void test_a_range_that_does_not_start_at_zero_is_stepped_from_its_minimum(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, value_from_position(500, -1.0, 1.0, 2));
  TEST_ASSERT_EQUAL_DOUBLE(-0.5, value_from_position(250, -1.0, 1.0, 2));
}

static void test_the_value_never_leaves_the_range(void) {
  // 0..10 in steps of 3: the top of the slider snaps to 9 or 10, never past 10.
  for (int32_t p = 0; p <= lv_bar_gauge::kBarResolution; ++p) {
    const double v = value_from_position(p, 0.0, 10.0, 0);
    TEST_ASSERT_TRUE(v >= 0.0 && v <= 10.0);
  }
}

static void test_a_degenerate_range_is_always_the_minimum(void) {
  TEST_ASSERT_EQUAL_DOUBLE(5.0, value_from_position(700, 5.0, 5.0, 1));
  TEST_ASSERT_EQUAL_DOUBLE(5.0, value_from_position(700, 5.0, 2.0, 1));
}

// ---- when a drag publishes -----------------------------------------------------------------------------

static void test_a_drag_publishes_its_first_change_at_once_and_then_at_most_every_100_ms(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.begin_drag();
  NumberSliderSend a = s.drag_to(100, 1000);  // 10
  TEST_ASSERT_TRUE(a.send);
  TEST_ASSERT_EQUAL_DOUBLE(10.0, a.value);
  TEST_ASSERT_FALSE(s.drag_to(200, 1050).send);  // 50 ms later: held back
  TEST_ASSERT_EQUAL_DOUBLE(20.0, s.value());     // ...but the display follows the finger
  NumberSliderSend b = s.drag_to(300, 1100);     // 100 ms after the last send
  TEST_ASSERT_TRUE(b.send);
  TEST_ASSERT_EQUAL_DOUBLE(30.0, b.value);
}

static void test_the_release_publishes_the_final_value_if_it_was_not_sent(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.begin_drag();
  s.drag_to(100, 1000);                          // sent: 10
  TEST_ASSERT_FALSE(s.drag_to(600, 1020).send);  // held back: 60
  const NumberSliderSend end = s.end_drag(1030);
  TEST_ASSERT_TRUE_MESSAGE(end.send, "the last value was lost");
  TEST_ASSERT_EQUAL_DOUBLE(60.0, end.value);
  TEST_ASSERT_FALSE(s.dragging());
}

static void test_the_release_does_not_repeat_a_value_that_was_just_sent(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.begin_drag();
  s.drag_to(400, 1000);  // sent: 40
  TEST_ASSERT_FALSE(s.end_drag(1010).send);
}

static void test_a_drag_that_wiggles_the_same_step_publishes_once(void) {
  NumberSliderState s(0.0, 10.0, 0);
  s.begin_drag();
  TEST_ASSERT_TRUE(s.drag_to(500, 1000).send);   // 5
  TEST_ASSERT_FALSE(s.drag_to(510, 1500).send);  // still 5 (a step is 100 positions wide)
  TEST_ASSERT_FALSE(s.drag_to(490, 2000).send);
  TEST_ASSERT_FALSE(s.end_drag(2100).send);
}

static void test_a_press_that_never_moves_the_value_publishes_nothing(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.on_robot_value(1, 40.0);
  s.begin_drag();
  TEST_ASSERT_FALSE(s.drag_to(400, 1000).send);  // right back where it was
  TEST_ASSERT_FALSE(s.end_drag(1010).send);
  TEST_ASSERT_EQUAL_DOUBLE(40.0, s.value());
}

static void test_a_press_on_an_unknown_value_publishes_what_it_lands_on(void) {
  NumberSliderState s(0.0, 100.0, 0);
  TEST_ASSERT_FALSE(s.known());
  s.begin_drag();
  const NumberSliderSend a = s.drag_to(0, 1000);  // lands on the minimum
  TEST_ASSERT_TRUE(a.send);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, a.value);
  TEST_ASSERT_TRUE(s.known());
}

static void test_a_drag_that_goes_out_and_back_still_sends_the_final_value(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.on_robot_value(1, 40.0);
  s.begin_drag();
  TEST_ASSERT_TRUE(s.drag_to(900, 1000).send);  // 90 sent
  s.drag_to(400, 1010);                         // back at 40 (the start), held back
  const NumberSliderSend end = s.end_drag(1020);
  TEST_ASSERT_TRUE_MESSAGE(end.send, "the robot would be left at 90");
  TEST_ASSERT_EQUAL_DOUBLE(40.0, end.value);
}

static void test_throttling_survives_the_clock_wrapping(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.begin_drag();
  TEST_ASSERT_TRUE(s.drag_to(100, 0xFFFFFFF0u).send);
  TEST_ASSERT_FALSE(s.drag_to(200, 0x00000010u).send);  // 32 ms later across the wrap
  TEST_ASSERT_TRUE(s.drag_to(300, 0x00000060u).send);   // 112 ms later
}

static void test_movement_outside_a_drag_does_nothing(void) {
  NumberSliderState s(0.0, 100.0, 0);
  TEST_ASSERT_FALSE(s.drag_to(500, 1000).send);
  TEST_ASSERT_FALSE(s.end_drag(1010).send);
  TEST_ASSERT_FALSE(s.known());
}

// ---- the robot's values --------------------------------------------------------------------------------

static void test_values_are_taken_only_when_the_generation_moves(void) {
  NumberSliderState s(0.0, 100.0, 0);
  TEST_ASSERT_FALSE_MESSAGE(s.has_new_value(0), "generation 0 means no value yet");
  TEST_ASSERT_TRUE(s.has_new_value(1));
  TEST_ASSERT_TRUE(s.on_robot_value(1, 25.0));
  TEST_ASSERT_FALSE(s.has_new_value(1));
  TEST_ASSERT_TRUE(s.has_new_value(2));
}

static void test_the_robots_value_is_shown_and_an_unchanged_one_reports_no_change(void) {
  NumberSliderState s(0.0, 100.0, 0);
  TEST_ASSERT_TRUE(s.on_robot_value(1, 25.0));
  TEST_ASSERT_TRUE(s.known());
  TEST_ASSERT_EQUAL_DOUBLE(25.0, s.value());
  TEST_ASSERT_FALSE(s.on_robot_value(2, 25.0));
  TEST_ASSERT_TRUE(s.on_robot_value(3, 30.0));
}

static void test_a_robot_value_outside_the_range_is_pinned_to_it(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.on_robot_value(1, 250.0);
  TEST_ASSERT_EQUAL_DOUBLE(100.0, s.value());
  s.on_robot_value(2, -5.0);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, s.value());
}

static void test_the_finger_wins_over_a_robot_value_that_arrives_mid_drag(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.on_robot_value(1, 10.0);
  s.begin_drag();
  s.drag_to(600, 1000);
  TEST_ASSERT_FALSE(s.on_robot_value(2, 15.0));  // not shown
  TEST_ASSERT_EQUAL_DOUBLE(60.0, s.value());
  TEST_ASSERT_FALSE_MESSAGE(s.has_new_value(2), "it must not be re-read after the release");
  s.end_drag(1010);
  TEST_ASSERT_EQUAL_DOUBLE(60.0, s.value());  // the echo of what was sent stays
}

static void test_the_value_a_drag_ends_on_stays_until_the_robot_delivers_a_newer_one(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.on_robot_value(5, 10.0);
  s.begin_drag();
  s.drag_to(800, 1000);
  s.end_drag(1010);
  // The cache still holds 10 at generation 5: not new, so it must not revert the drag.
  TEST_ASSERT_FALSE(s.has_new_value(5));
  TEST_ASSERT_EQUAL_DOUBLE(80.0, s.value());
  // The robot's answer wins.
  TEST_ASSERT_TRUE(s.on_robot_value(6, 75.0));
  TEST_ASSERT_EQUAL_DOUBLE(75.0, s.value());
}

static void test_a_value_that_is_not_a_number_is_skipped_once(void) {
  NumberSliderState s(0.0, 100.0, 0);
  s.skip_value(9);
  TEST_ASSERT_FALSE(s.has_new_value(9));
  TEST_ASSERT_FALSE(s.known());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_ends_of_the_slider_are_the_ends_of_the_range);
  RUN_TEST(test_a_position_off_the_scale_is_clamped);
  RUN_TEST(test_the_value_is_snapped_to_the_step_of_the_decimals);
  RUN_TEST(test_a_range_that_does_not_start_at_zero_is_stepped_from_its_minimum);
  RUN_TEST(test_the_value_never_leaves_the_range);
  RUN_TEST(test_a_degenerate_range_is_always_the_minimum);
  RUN_TEST(test_a_drag_publishes_its_first_change_at_once_and_then_at_most_every_100_ms);
  RUN_TEST(test_the_release_publishes_the_final_value_if_it_was_not_sent);
  RUN_TEST(test_the_release_does_not_repeat_a_value_that_was_just_sent);
  RUN_TEST(test_a_drag_that_wiggles_the_same_step_publishes_once);
  RUN_TEST(test_a_press_that_never_moves_the_value_publishes_nothing);
  RUN_TEST(test_a_press_on_an_unknown_value_publishes_what_it_lands_on);
  RUN_TEST(test_a_drag_that_goes_out_and_back_still_sends_the_final_value);
  RUN_TEST(test_throttling_survives_the_clock_wrapping);
  RUN_TEST(test_movement_outside_a_drag_does_nothing);
  RUN_TEST(test_values_are_taken_only_when_the_generation_moves);
  RUN_TEST(test_the_robots_value_is_shown_and_an_unchanged_one_reports_no_change);
  RUN_TEST(test_a_robot_value_outside_the_range_is_pinned_to_it);
  RUN_TEST(test_the_finger_wins_over_a_robot_value_that_arrives_mid_drag);
  RUN_TEST(test_the_value_a_drag_ends_on_stays_until_the_robot_delivers_a_newer_one);
  RUN_TEST(test_a_value_that_is_not_a_number_is_skipped_once);
  return UNITY_END();
}
