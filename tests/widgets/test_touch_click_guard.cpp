// touch_click_guard.h: the pure rule behind "may this LVGL click act?" -- a click that is the end of
// a swipe, or of a touch that only woke a dark screen, must not open a selectable or fire a command.
//
// BEHAVIOR: PAGE-031 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/touch_click_guard.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

namespace {

bool click(int32_t x0, int32_t y0, int32_t x1, int32_t y1, bool dark = false) {
  return touch_click::click_may_act(true, x0, y0, x1, y1, dark);
}

}  // namespace

static void test_a_stationary_press_is_a_click(void) {
  TEST_ASSERT_TRUE(click(100, 100, 100, 100));
}

static void test_finger_jitter_under_the_tap_threshold_is_still_a_click(void) {
  const int32_t jitter = kTapMaxMovementPx - 1;
  TEST_ASSERT_TRUE(click(100, 100, 100 + jitter, 100));
  TEST_ASSERT_TRUE(click(100, 100, 100 - jitter, 100 + jitter));
  TEST_ASSERT_TRUE(click(100, 100, 100, 100 - jitter));
}

static void test_movement_at_the_tap_threshold_is_not_a_click(void) {
  // The same limit the swipe classifier uses: at kTapMaxMovementPx in either axis it is no tap.
  TEST_ASSERT_FALSE(click(100, 100, 100 + kTapMaxMovementPx, 100));
  TEST_ASSERT_FALSE(click(100, 100, 100, 100 - kTapMaxMovementPx));
  TEST_ASSERT_FALSE(click(100, 100, 100 + kTapMaxMovementPx, 100 + kTapMaxMovementPx));
}

static void test_every_swipe_the_tracker_would_classify_is_not_a_click(void) {
  // Whatever the tracker calls a swipe, in any direction, never clicks.
  const int32_t d = kSwipeMinDistancePx;
  TEST_ASSERT_FALSE(click(200, 100, 200 - d, 100));  // left
  TEST_ASSERT_FALSE(click(200, 100, 200 + d, 100));  // right
  TEST_ASSERT_FALSE(click(200, 100, 200, 100 - d));  // up
  TEST_ASSERT_FALSE(click(200, 100, 200, 100 + d));  // down
  TEST_ASSERT_FALSE(click(200, 100, 200 - 3 * d, 100 + 10));
}

static void test_a_short_slow_slide_that_is_neither_tap_nor_swipe_is_not_a_click(void) {
  // Between the tap limit and the swipe distance the tracker says "none"; no click either.
  const int32_t d = (kTapMaxMovementPx + kSwipeMinDistancePx) / 2;
  TEST_ASSERT_EQUAL_INT((int)TouchGesture::kNone, (int)classify_touch_gesture(0, 0, d, 0));
  TEST_ASSERT_FALSE(click(0, 0, d, 0));
}

static void test_the_click_agrees_with_the_trackers_own_classification(void) {
  // Exhaustive over a grid of movements: the guard allows a click exactly when the tracker's
  // classifier (the function the board uses) calls the press a tap.
  for (int32_t dx = -120; dx <= 120; dx += 4) {
    for (int32_t dy = -120; dy <= 120; dy += 4) {
      const bool is_tap =
          classify_touch_gesture(300, 150, 300 + dx, 150 + dy) == TouchGesture::kTap;
      TEST_ASSERT_EQUAL_INT_MESSAGE(is_tap ? 1 : 0, click(300, 150, 300 + dx, 150 + dy) ? 1 : 0,
                                    "the click rule diverged from classify_touch_gesture()");
    }
  }
}

static void test_a_touch_that_woke_a_dark_screen_never_clicks(void) {
  TEST_ASSERT_FALSE(click(100, 100, 100, 100, /*dark=*/true));
  TEST_ASSERT_FALSE(click(100, 100, 102, 99, /*dark=*/true));
  // ...nor with no press recorded.
  TEST_ASSERT_FALSE(touch_click::click_may_act(false, 0, 0, 0, 0, /*began_dark=*/true));
}

static void test_a_click_with_no_recorded_press_is_accepted_when_the_screen_was_lit(void) {
  // A synthetic click has no movement to judge.
  TEST_ASSERT_TRUE(touch_click::click_may_act(false, 0, 0, 500, 500, /*began_dark=*/false));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_stationary_press_is_a_click);
  RUN_TEST(test_finger_jitter_under_the_tap_threshold_is_still_a_click);
  RUN_TEST(test_movement_at_the_tap_threshold_is_not_a_click);
  RUN_TEST(test_every_swipe_the_tracker_would_classify_is_not_a_click);
  RUN_TEST(test_a_short_slow_slide_that_is_neither_tap_nor_swipe_is_not_a_click);
  RUN_TEST(test_the_click_agrees_with_the_trackers_own_classification);
  RUN_TEST(test_a_touch_that_woke_a_dark_screen_never_clicks);
  RUN_TEST(test_a_click_with_no_recorded_press_is_accepted_when_the_screen_was_lit);
  return UNITY_END();
}
