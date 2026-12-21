// BEHAVIOR: TOUCH-003 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)
//
// The touch trace: the tracker's per-release record and the one-line format the board prints so the
// gestures (tap, long press, swipe) can be tuned from real touches.

#include <cstring>
#include <string>

#include "drivers/common/touch_trace.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

// A tap: finger down at (x,y) at `down_ms`, up `press_ms` later.
static TouchRelease tap(TouchGestureTracker &t, int32_t x, int32_t y, uint32_t down_ms,
                        uint32_t press_ms) {
  t.update(x, y, true, down_ms);
  t.update(x, y, true, down_ms + press_ms / 2);
  t.update(x, y, false, down_ms + press_ms);
  t.take();
  TouchRelease r;
  TEST_ASSERT_TRUE(t.take_release(&r));
  return r;
}

static std::string line(const TouchRelease &r, bool woke = false) {
  char buf[200];
  format_touch_release(buf, sizeof(buf), r, woke);
  return buf;
}

static void test_a_release_is_reported_once(void) {
  TouchGestureTracker t;
  TouchRelease r;
  TEST_ASSERT_FALSE(t.take_release(&r));
  tap(t, 100, 100, 1000, 80);
  TEST_ASSERT_FALSE(t.take_release(&r));
}

static void test_a_tap_is_named_with_its_duration_and_travel(void) {
  TouchGestureTracker t;
  const TouchRelease r = tap(t, 100, 100, 1000, 80);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kTap), static_cast<int>(r.gesture));
  TEST_ASSERT_EQUAL_UINT32(80, r.duration_ms);
  TEST_ASSERT_EQUAL_STRING("[touch] tap dur=80ms travel=0px", line(r).c_str());
}

static void test_two_quick_taps_are_two_plain_taps(void) {
  TouchGestureTracker t;
  tap(t, 100, 100, 1000, 80);
  const TouchRelease r = tap(t, 104, 98, 1150, 70);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kTap), static_cast<int>(r.gesture));
  TEST_ASSERT_EQUAL_STRING("[touch] tap dur=70ms travel=0px", line(r).c_str());
}

static void test_a_long_press_says_it_opened_the_menu(void) {
  TouchGestureTracker t;
  // Held past the mark with a sample every 10 ms, then lifted.
  t.update(100, 100, true, 1000);
  for (uint32_t ms = 1010; ms <= 1910; ms += 10) {
    t.update(100, 100, true, ms);
  }
  t.update(100, 100, false, 1920);
  t.take();
  TouchRelease r;
  TEST_ASSERT_TRUE(t.take_release(&r));
  // The release of an armed long press reports nothing to the board (it was reported at the mark)...
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kNone), static_cast<int>(r.gesture));
  // ...but the trace still names what the press was.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(TouchGesture::kLongPress), static_cast<int>(r.classified));
  TEST_ASSERT_EQUAL_STRING(
      "[touch] LONG PRESS dur=920ms travel=0px (opened the System menu at 700 ms)",
      line(r).c_str());
}

static void test_a_swipe_is_named_with_its_travel(void) {
  TouchGestureTracker t;
  t.update(50, 100, true, 1000);
  t.update(100, 102, true, 1060);
  t.update(150, 104, true, 1100);
  t.update(150, 104, false, 1120);
  TouchRelease r;
  TEST_ASSERT_TRUE(t.take_release(&r));
  TEST_ASSERT_EQUAL_STRING("[touch] swipe right dur=120ms travel=100px", line(r).c_str());
}

static void test_an_ambiguous_drag_is_reported_as_ignored(void) {
  TouchGestureTracker t;
  t.update(0, 0, true, 1000);
  t.update(100, 100, true, 1400);
  t.update(100, 100, false, 1500);
  TouchRelease r;
  TEST_ASSERT_TRUE(t.take_release(&r));
  TEST_ASSERT_NOT_NULL(strstr(line(r).c_str(), "ignored drag"));
}

static void test_a_tap_that_woke_the_screen_says_so(void) {
  TouchGestureTracker t;
  const TouchRelease r = tap(t, 100, 100, 1000, 80);
  TEST_ASSERT_NOT_NULL(strstr(line(r, true).c_str(), "[woke the screen, dropped]"));
}

static void test_the_line_fits_the_boards_buffer_for_every_gesture(void) {
  TouchRelease r;
  r.duration_ms = 4294967295u;
  r.travel_px = 2000;
  const TouchGesture all[] = {TouchGesture::kNone,       TouchGesture::kTap,
                              TouchGesture::kLongPress,  TouchGesture::kSwipeLeft,
                              TouchGesture::kSwipeRight, TouchGesture::kSwipeUp,
                              TouchGesture::kSwipeDown};
  for (TouchGesture g : all) {
    r.classified = g;
    char buf[200];  // src/boards/amoled164/board_touch_trace.cpp's size
    const int n = format_touch_release(buf, sizeof(buf), r, true);
    TEST_ASSERT_TRUE(n > 0 && n < static_cast<int>(sizeof(buf)));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_release_is_reported_once);
  RUN_TEST(test_a_tap_is_named_with_its_duration_and_travel);
  RUN_TEST(test_two_quick_taps_are_two_plain_taps);
  RUN_TEST(test_a_long_press_says_it_opened_the_menu);
  RUN_TEST(test_a_swipe_is_named_with_its_travel);
  RUN_TEST(test_an_ambiguous_drag_is_reported_as_ignored);
  RUN_TEST(test_a_tap_that_woke_the_screen_says_so);
  RUN_TEST(test_the_line_fits_the_boards_buffer_for_every_gesture);
  return UNITY_END();
}
