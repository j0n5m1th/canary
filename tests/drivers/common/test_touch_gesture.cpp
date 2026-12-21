// BEHAVIOR: DISP-003, TOUCH-001, TOUCH-002 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "drivers/common/touch_gesture.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_small_movement_is_a_tap(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kTap),
                        static_cast<int>(classify_touch_gesture(100, 100, 105, 98)));
}

static void test_no_movement_is_a_tap(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kTap),
                        static_cast<int>(classify_touch_gesture(50, 50, 50, 50)));
}

static void test_clean_swipe_right(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kSwipeRight),
                        static_cast<int>(classify_touch_gesture(50, 200, 250, 205)));
}

static void test_clean_swipe_left(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kSwipeLeft),
                        static_cast<int>(classify_touch_gesture(250, 200, 50, 198)));
}

static void test_clean_swipe_down(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kSwipeDown),
                        static_cast<int>(classify_touch_gesture(140, 50, 142, 300)));
}

static void test_clean_swipe_up(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kSwipeUp),
                        static_cast<int>(classify_touch_gesture(140, 300, 138, 50)));
}

static void test_ambiguous_diagonal_is_none(void) {
  // Equal horizontal/vertical displacement -- not a clean swipe in
  // either axis, and too big to be a tap.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kNone),
                        static_cast<int>(classify_touch_gesture(0, 0, 100, 100)));
}

static void test_mostly_horizontal_but_not_dominant_enough_is_none(void) {
  // dx=60, dy=50 -- dx > dy, but not by the required 3:2 margin.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kNone),
                        static_cast<int>(classify_touch_gesture(0, 0, 60, 50)));
}

static void test_exactly_at_swipe_threshold_is_swipe(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kSwipeRight),
                        static_cast<int>(classify_touch_gesture(0, 0, kSwipeMinDistancePx, 0)));
}

// --- Distance and flick rules (item: reduce accidental page changes) ---------

static int G(TouchGesture g) {
  return static_cast<int>(g);
}

static void test_the_old_forty_pixel_drag_no_longer_swipes(void) {
  // 40 px was the original swipe threshold. With no timing information a
  // short drag must not change page.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(classify_touch_gesture(0, 0, 40, 0)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(classify_touch_gesture(0, 0, 0, -60)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone),
                        G(classify_touch_gesture(0, 0, kSwipeMinDistancePx - 1, 0)));
}

static void test_slow_drags_need_the_full_distance(void) {
  // Slow = beyond the flick duration, however far under the full distance.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(classify_touch_gesture(0, 0, 70, 0, 600)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight), G(classify_touch_gesture(0, 0, 80, 0, 600)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeLeft),
                        G(classify_touch_gesture(200, 0, 100, 0, 1500)));
}

static void test_the_swipe_distance_is_physically_about_six_millimeters(void) {
  // 80 px at ~326 PPI. Guards against the constant being changed without
  // re-checking what it means in millimeters.
  constexpr double mm = static_cast<double>(kSwipeMinDistancePx) / 326.0 * 25.4;
  static_assert(mm > 5.5 && mm < 7.0,
                "swipe distance is no longer about 6 mm on the 326 PPI panel");
  // And an up/down swipe must fit well inside the panel's 280 px short side.
  static_assert(kSwipeMinDistancePx * 3 < 280,
                "an up/down swipe would not fit comfortably on the panel");
}

static void test_a_fast_short_flick_still_swipes(void) {
  // 50 px in 100 ms = 500 px/s.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeLeft),
                        G(classify_touch_gesture(100, 100, 50, 100, 100)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeDown),
                        G(classify_touch_gesture(100, 50, 100, 100, 100)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeUp),
                        G(classify_touch_gesture(100, 100, 100, 55, 90)));
}

static void test_a_slow_short_drag_is_not_a_flick(void) {
  // Same 50 px, but 250 ms = 200 px/s: too slow.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(classify_touch_gesture(100, 100, 50, 100, 250)));
  // And one that took longer than the flick window outright.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone),
                        G(classify_touch_gesture(100, 100, 50, 100, kFlickMaxDurationMs + 1)));
}

static void test_flick_speed_boundary_is_exact(void) {
  // 40 px at 300 px/s = 133.33 ms: 133 ms qualifies, 134 ms does not.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight), G(classify_touch_gesture(0, 0, 40, 0, 133)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(classify_touch_gesture(0, 0, 40, 0, 134)));
}

static void test_a_flick_still_needs_a_minimum_distance(void) {
  // Fast but only 30 px (above tap slop): too small to be deliberate.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone),
                        G(classify_touch_gesture(0, 0, kFlickMinDistancePx - 1, 0, 20)));
}

static void test_zero_duration_does_not_divide_by_zero(void) {
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight), G(classify_touch_gesture(0, 0, 50, 0, 0)));
}

static void test_a_fast_diagonal_is_still_ambiguous(void) {
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(classify_touch_gesture(0, 0, 60, 60, 80)));
}

static void test_tap_tolerance_is_touch_slop_not_swipe_distance(void) {
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap),
                        G(classify_touch_gesture(100, 100, 100 + kTapMaxMovementPx - 1, 100, 80)));
  // Just past the slop, slow and short: neither a tap nor a swipe.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone),
                        G(classify_touch_gesture(100, 100, 100 + kTapMaxMovementPx, 100, 80)));
  // A press held to the long-press threshold with barely any movement is a
  // long press, not a tap.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kLongPress),
                        G(classify_touch_gesture(100, 100, 103, 99, kLongPressMs)));
  // Just under the threshold with the same small movement is still a tap.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap),
                        G(classify_touch_gesture(100, 100, 103, 99, kLongPressMs - 1)));
}

// --- The tracker: whole press / move / release sequences ---------------------

// Feeds samples the way FT3168Touch does: one per indev read (~30 ms apart),
// a finger-up sample ends the press. Returns the gesture it completed.
static TouchGesture run_drag(int32_t sx, int32_t sy, int32_t ex, int32_t ey, uint32_t total_ms,
                             uint32_t start_ms = 1000) {
  TouchGestureTracker tracker;
  const uint32_t steps = total_ms / 30 > 1 ? total_ms / 30 : 1;
  for (uint32_t i = 0; i <= steps; ++i) {
    const int32_t x = sx + static_cast<int32_t>((static_cast<int64_t>(ex - sx) * i) / steps);
    const int32_t y = sy + static_cast<int32_t>((static_cast<int64_t>(ey - sy) * i) / steps);
    tracker.update(x, y, true, start_ms + static_cast<uint32_t>((total_ms * i) / steps));
  }
  tracker.update(ex, ey, false, start_ms + total_ms + 30);
  return tracker.take();
}

static void test_tracker_recognises_a_deliberate_swipe(void) {
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeLeft), G(run_drag(300, 140, 150, 142, 400)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeUp), G(run_drag(200, 240, 198, 100, 500)));
}

static void test_tracker_accepts_a_quick_flick_and_rejects_a_slow_short_drag(void) {
  // 60 px in ~120 ms (the sampler adds one 30 ms release tick) is a flick.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight), G(run_drag(100, 140, 160, 140, 90)));
  // The same 60 px over 800 ms is a slow slide: no page change.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(run_drag(100, 140, 160, 140, 800)));
}

static void test_tracker_reports_a_tap_with_jitter(void) {
  TouchGestureTracker tracker;
  tracker.update(200, 100, true, 100);
  tracker.update(203, 98, true, 130);
  tracker.update(201, 101, true, 160);
  tracker.update(201, 101, false, 190);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap), G(tracker.take()));
}

static void test_tracker_take_clears_the_gesture(void) {
  TouchGestureTracker tracker;
  tracker.update(10, 10, true, 0);
  tracker.update(10, 10, false, 30);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap), G(tracker.take()));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
}

static void test_tracker_reports_nothing_until_release(void) {
  TouchGestureTracker tracker;
  tracker.update(0, 140, true, 0);
  tracker.update(100, 140, true, 60);
  tracker.update(200, 140, true, 120);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
  tracker.update(200, 140, false, 150);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight), G(tracker.take()));
}

static void test_tracker_reports_whether_a_finger_is_down(void) {
  TouchGestureTracker tracker;
  TEST_ASSERT_FALSE(tracker.pressed());
  tracker.update(10, 10, true, 0);
  TEST_ASSERT_TRUE(tracker.pressed());  // down before any gesture completes
  tracker.update(12, 10, true, 30);
  TEST_ASSERT_TRUE(tracker.pressed());
  tracker.update(12, 10, false, 60);
  TEST_ASSERT_FALSE(tracker.pressed());
}

static void test_tracker_ignores_a_release_with_no_press(void) {
  TouchGestureTracker tracker;
  tracker.update(0, 0, false, 10);
  tracker.update(0, 0, false, 40);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
}

static void test_tracker_does_not_reuse_the_previous_gestures_position(void) {
  TouchGestureTracker tracker;
  tracker.update(10, 10, true, 0);
  tracker.update(300, 10, true, 100);
  tracker.update(300, 10, false, 130);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight), G(tracker.take()));
  // A fresh tap far from where the swipe ended must read as a tap, not as a
  // drag from the old position.
  tracker.update(100, 200, true, 1000);
  tracker.update(100, 200, false, 1030);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap), G(tracker.take()));
}

static void test_tracker_duration_survives_the_millisecond_counter_wrapping(void) {
  // A 60 px flick that starts 40 ms before the counter wraps: measured
  // across the wrap it is ~100 ms (a flick), not ~4 billion ms (slow).
  TouchGestureTracker tracker;
  tracker.update(100, 140, true, 0xFFFFFFD8u);
  tracker.update(130, 140, true, 0xFFFFFFF8u);
  tracker.update(160, 140, true, 0x00000018u);
  tracker.update(160, 140, false, 0x00000040u);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight), G(tracker.take()));
}

static void test_tracker_a_dropped_sample_mid_swipe_still_resolves(void) {
  // The FT3168 occasionally NACKs one read, which looks like a release. A
  // fast flick still has enough travel by then to be recognized.
  TouchGestureTracker tracker;
  tracker.update(300, 140, true, 0);
  tracker.update(250, 140, true, 30);
  tracker.update(250, 140, false, 60);  // spurious "release"
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeLeft), G(tracker.take()));
}

// One tap at (x, y): finger down at `down_ms`, up `press_ms` later. Returns the
// gesture the release produced.
static TouchGesture tap(TouchGestureTracker &tracker, int32_t x, int32_t y, uint32_t down_ms,
                        uint32_t press_ms = 80) {
  tracker.update(x, y, true, down_ms);
  tracker.update(x, y, false, down_ms + press_ms);
  return tracker.take();
}

// Holds a still finger at (x, y) from `down_ms` for `held_ms`, sampled every 10 ms the way the
// board reads the controller (kTouchReadPeriodMs).
static void hold_still(TouchGestureTracker &tracker, int32_t x, int32_t y, uint32_t down_ms,
                       uint32_t held_ms) {
  for (uint32_t t = 0; t <= held_ms; t += kTouchReadPeriodMs) {
    tracker.update(x, y, true, down_ms + t);
  }
}

// ---- there is no double tap ------------------------------------------------

// BEHAVIOR: TOUCH-001
static void test_two_quick_taps_are_two_plain_taps(void) {
  // The double tap is retired: every tap is reported at once as a tap, however close together.
  TouchGestureTracker tracker;
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap), G(tap(tracker, 200, 140, 1000)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap), G(tap(tracker, 204, 138, 1150)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap), G(tap(tracker, 204, 138, 1300)));
}

// ---- long press (opens the System menu) -------------------------------------

// BEHAVIOR: TOUCH-001
static void test_a_seven_hundred_ms_hold_is_a_long_press(void) {
  TEST_ASSERT_EQUAL_UINT32(700, kLongPressMs);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kLongPress),
                        G(classify_touch_gesture(100, 100, 100, 100, kLongPressMs)));
}

// BEHAVIOR: TOUCH-001
static void test_a_long_press_with_travel_is_a_swipe_not_a_long_press(void) {
  // A long press requires no movement. A long drag that travels is a deliberate slow swipe.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight),
                        G(classify_touch_gesture(100, 100, 300, 100, kLongPressMs)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeDown),
                        G(classify_touch_gesture(100, 100, 100, 300, kLongPressMs + 500)));
}

// BEHAVIOR: TOUCH-001
static void test_just_under_the_threshold_is_not_a_long_press(void) {
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap),
                        G(classify_touch_gesture(100, 100, 100, 100, kLongPressMs - 1)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight),
                        G(classify_touch_gesture(0, 0, 80, 0, kLongPressMs - 1)));
}

static void test_the_distance_only_overload_never_reports_a_long_press(void) {
  // The 4-arg overload passes kUnknownGestureDurationMs, so it must keep
  // classifying by distance and never return kLongPress.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap), G(classify_touch_gesture(100, 100, 103, 99)));
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kSwipeRight), G(classify_touch_gesture(0, 0, 80, 0)));
}

// BEHAVIOR: TOUCH-001
static void test_a_long_press_arms_while_the_finger_is_still_down(void) {
  // Hold a still finger to the mark: the tracker arms a long press mid-hold and take() reports it
  // before the finger lifts (the menu opens at the mark, not on release).
  TouchGestureTracker tracker;
  hold_still(tracker, 200, 140, 1000, kLongPressMs - kTouchReadPeriodMs);
  TEST_ASSERT_FALSE_MESSAGE(tracker.long_press_armed(), "armed before the mark");
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
  tracker.update(200, 140, true, 1000 + kLongPressMs);
  TEST_ASSERT_TRUE(tracker.long_press_armed());
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kLongPress), G(tracker.take()));
}

// BEHAVIOR: TOUCH-001
static void test_a_moving_finger_does_not_arm_a_long_press(void) {
  // A finger that travels while held is a swipe in progress, not a resting hold.
  TouchGestureTracker tracker;
  tracker.update(100, 140, true, 1000);
  for (uint32_t t = 1010; t <= 1000 + kLongPressMs + 100; t += 10) {
    tracker.update(100 + static_cast<int32_t>((t - 1000) / 10), 140, true, t);  // drifts right
  }
  TEST_ASSERT_FALSE(tracker.long_press_armed());
}

// BEHAVIOR: TOUCH-001
static void test_a_finger_that_wandered_and_came_back_is_not_a_long_press(void) {
  // Out of the tap-slop square and back: a wandering finger, not a resting one.
  TouchGestureTracker tracker;
  tracker.update(200, 140, true, 1000);
  tracker.update(260, 140, true, 1100);  // 60 px away
  for (uint32_t t = 1110; t <= 1000 + kLongPressMs + 200; t += 10) {
    tracker.update(200, 140, true, t);  // back where it started, still down
  }
  TEST_ASSERT_FALSE(tracker.long_press_armed());
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
}

// BEHAVIOR: TOUCH-001
static void test_the_release_of_an_armed_long_press_reports_nothing_more(void) {
  // The long press was reported at the mark; lifting must not report it (or a tap) a second time.
  TouchGestureTracker tracker;
  hold_still(tracker, 200, 140, 1000, kLongPressMs + 50);
  TEST_ASSERT_TRUE(tracker.long_press_armed());
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kLongPress), G(tracker.take()));
  tracker.update(200, 140, false, 1000 + kLongPressMs + 100);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
  TEST_ASSERT_FALSE(tracker.long_press_armed());
  // The arm is spent: a fresh short tap is a plain tap.
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kTap), G(tap(tracker, 200, 140, 5000)));
}

// BEHAVIOR: TOUCH-001
static void test_a_drag_after_an_armed_long_press_does_not_navigate(void) {
  // The menu is already open: a finger that then moves must not also swipe a page.
  TouchGestureTracker tracker;
  hold_still(tracker, 200, 140, 1000, kLongPressMs + 50);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kLongPress), G(tracker.take()));
  tracker.update(300, 140, true, 1000 + kLongPressMs + 80);
  tracker.update(300, 140, false, 1000 + kLongPressMs + 110);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
}

// BEHAVIOR: TOUCH-001
static void test_a_long_press_is_reported_only_once_while_held(void) {
  // Regression for the main-loop stall: reported once at the mark, NOT on every main-loop pass
  // while the finger stays down.
  TouchGestureTracker tracker;
  hold_still(tracker, 200, 140, 1000, kLongPressMs + 30);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kLongPress), G(tracker.take()));
  tracker.update(200, 140, true, 1000 + kLongPressMs + 60);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
  tracker.update(200, 140, true, 1000 + kLongPressMs + 90);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kNone), G(tracker.take()));
}

// BEHAVIOR: TOUCH-001
static void test_a_hold_with_no_sample_at_the_mark_still_reports_on_release(void) {
  // Two samples only (a dropped read mid-hold): the release classifies it by its duration.
  TouchGestureTracker tracker;
  tracker.update(200, 140, true, 1000);
  tracker.update(200, 140, false, 1000 + kLongPressMs + 10);
  TEST_ASSERT_EQUAL_INT(G(TouchGesture::kLongPress), G(tracker.take()));
}

// ---- the feedback ring while a finger is resting ----------------------------

// BEHAVIOR: TOUCH-002
static void test_the_hold_feedback_follows_a_resting_finger(void) {
  TEST_ASSERT_TRUE(kHoldFeedbackStartMs < kLongPressMs);
  TouchGestureTracker tracker;
  TEST_ASSERT_FALSE(tracker.hold_in_progress());
  TEST_ASSERT_EQUAL_UINT32(0, tracker.held_ms(5000));

  tracker.update(123, 77, true, 1000);
  TEST_ASSERT_TRUE(tracker.hold_in_progress());
  TEST_ASSERT_EQUAL_INT(123, tracker.press_x());
  TEST_ASSERT_EQUAL_INT(77, tracker.press_y());
  tracker.update(125, 78, true, 1400);  // within the slop: still resting
  TEST_ASSERT_TRUE(tracker.hold_in_progress());
  TEST_ASSERT_EQUAL_UINT32(400, tracker.held_ms(1400));
  TEST_ASSERT_EQUAL_INT_MESSAGE(123, tracker.press_x(),
                                "the ring stays where the finger came down");

  tracker.update(125, 78, false, 1450);
  TEST_ASSERT_FALSE(tracker.hold_in_progress());
  TEST_ASSERT_EQUAL_UINT32(0, tracker.held_ms(1500));
}

// BEHAVIOR: TOUCH-002
static void test_the_hold_feedback_stops_when_the_finger_moves_or_the_press_arms(void) {
  TouchGestureTracker moved;
  moved.update(100, 100, true, 1000);
  moved.update(100 + kTapMaxMovementPx, 100, true, 1100);
  TEST_ASSERT_FALSE_MESSAGE(moved.hold_in_progress(), "a drag is not a hold");
  moved.update(100, 100, true, 1200);
  TEST_ASSERT_FALSE_MESSAGE(moved.hold_in_progress(), "and does not become one by coming back");

  TouchGestureTracker armed;
  hold_still(armed, 100, 100, 1000, kLongPressMs);
  TEST_ASSERT_TRUE(armed.long_press_armed());
  TEST_ASSERT_FALSE_MESSAGE(armed.hold_in_progress(), "the ring ends where the menu opens");
}

// BEHAVIOR: TOUCH-002
static void test_the_touch_read_period_resolves_the_hold_feedback(void) {
  // The ring fills over kLongPressMs - kHoldFeedbackStartMs; the controller is read often enough
  // for that to be many steps, not a jump.
  TEST_ASSERT_TRUE(kTouchReadPeriodMs <= 15);
  TEST_ASSERT_TRUE(kTouchReadPeriodMs * 10 < kLongPressMs - kHoldFeedbackStartMs);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_small_movement_is_a_tap);
  RUN_TEST(test_no_movement_is_a_tap);
  RUN_TEST(test_clean_swipe_right);
  RUN_TEST(test_clean_swipe_left);
  RUN_TEST(test_clean_swipe_down);
  RUN_TEST(test_clean_swipe_up);
  RUN_TEST(test_ambiguous_diagonal_is_none);
  RUN_TEST(test_mostly_horizontal_but_not_dominant_enough_is_none);
  RUN_TEST(test_exactly_at_swipe_threshold_is_swipe);
  RUN_TEST(test_the_old_forty_pixel_drag_no_longer_swipes);
  RUN_TEST(test_slow_drags_need_the_full_distance);
  RUN_TEST(test_the_swipe_distance_is_physically_about_six_millimeters);
  RUN_TEST(test_a_fast_short_flick_still_swipes);
  RUN_TEST(test_a_slow_short_drag_is_not_a_flick);
  RUN_TEST(test_flick_speed_boundary_is_exact);
  RUN_TEST(test_a_flick_still_needs_a_minimum_distance);
  RUN_TEST(test_zero_duration_does_not_divide_by_zero);
  RUN_TEST(test_a_fast_diagonal_is_still_ambiguous);
  RUN_TEST(test_tap_tolerance_is_touch_slop_not_swipe_distance);
  RUN_TEST(test_tracker_recognises_a_deliberate_swipe);
  RUN_TEST(test_tracker_accepts_a_quick_flick_and_rejects_a_slow_short_drag);
  RUN_TEST(test_tracker_reports_a_tap_with_jitter);
  RUN_TEST(test_tracker_take_clears_the_gesture);
  RUN_TEST(test_tracker_reports_nothing_until_release);
  RUN_TEST(test_tracker_reports_whether_a_finger_is_down);
  RUN_TEST(test_tracker_ignores_a_release_with_no_press);
  RUN_TEST(test_tracker_does_not_reuse_the_previous_gestures_position);
  RUN_TEST(test_tracker_duration_survives_the_millisecond_counter_wrapping);
  RUN_TEST(test_tracker_a_dropped_sample_mid_swipe_still_resolves);
  RUN_TEST(test_two_quick_taps_are_two_plain_taps);
  RUN_TEST(test_a_seven_hundred_ms_hold_is_a_long_press);
  RUN_TEST(test_a_long_press_with_travel_is_a_swipe_not_a_long_press);
  RUN_TEST(test_just_under_the_threshold_is_not_a_long_press);
  RUN_TEST(test_the_distance_only_overload_never_reports_a_long_press);
  RUN_TEST(test_a_long_press_arms_while_the_finger_is_still_down);
  RUN_TEST(test_a_moving_finger_does_not_arm_a_long_press);
  RUN_TEST(test_a_finger_that_wandered_and_came_back_is_not_a_long_press);
  RUN_TEST(test_the_release_of_an_armed_long_press_reports_nothing_more);
  RUN_TEST(test_a_drag_after_an_armed_long_press_does_not_navigate);
  RUN_TEST(test_a_long_press_is_reported_only_once_while_held);
  RUN_TEST(test_a_hold_with_no_sample_at_the_mark_still_reports_on_release);
  RUN_TEST(test_the_hold_feedback_follows_a_resting_finger);
  RUN_TEST(test_the_hold_feedback_stops_when_the_finger_moves_or_the_press_arms);
  RUN_TEST(test_the_touch_read_period_resolves_the_hold_feedback);
  return UNITY_END();
}
