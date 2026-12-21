#pragma once

#include <cstdint>

// Pure, hardware-free touch gesture classification -- no I2C/LVGL
// dependency, so host-testable on its own (see
// tests/drivers/common/test_touch_gesture.cpp). Used by FT3168Touch to turn
// a press/release into a tap, a long press or a swipe.
//
// This is deliberately NOT the FT3168's own hardware gesture-ID register
// (REG_GESTURE_ID, see the vendor reference's FT3168.h) -- that mode is
// unconfirmed on this hardware: the vendor's own working LVGL demo
// (reference/RP2350-Touch-AMOLED-1.64-LVGL) initializes the controller in
// plain FT3168_Point_Mode and only ever reads finger count/X/Y, never
// REG_GESTURE_ID. Deriving swipe direction from the same point samples
// already needed for the LVGL pointer indev avoids depending on an
// unverified device mode, matching the project's own history of
// unconfirmed-hardware-behavior surprises during this board's bring-up.

enum class TouchGesture {
  kNone,
  kTap,
  kLongPress,
  kSwipeLeft,
  kSwipeRight,
  kSwipeUp,
  kSwipeDown,
};

// The panel is about 326 PPI, so 80 px is ~6.2 mm: roughly the travel of a
// fingertip making a deliberate swipe, and under a third of the panel's
// short side (280 px), so an up/down swipe still fits comfortably. The old
// 40 px (3 mm, 9% of the long edge) was short enough to trigger on a brush or
// a slightly sliding tap and change page by accident.
constexpr int32_t kSwipeMinDistancePx = 80;

// A press/release that moves less than this in both axes is a tap. ~1.9 mm:
// the usual touch-slop allowance for a finger that rolls slightly while
// pressing.
constexpr int32_t kTapMaxMovementPx = 24;

// A fast flick may be shorter than kSwipeMinDistancePx: it still counts as a
// swipe when it moves at least kFlickMinDistancePx, finishes within
// kFlickMaxDurationMs, and averages at least kFlickMinSpeedPxPerSec. A flick
// is deliberate by nature (a drag that merely brushes the screen is slow), so
// this keeps quick, short swipes easy while the slow-and-short case, which is
// the accidental one, is rejected.
constexpr int32_t kFlickMinDistancePx = 40;
constexpr uint32_t kFlickMaxDurationMs = 300;
constexpr int32_t kFlickMinSpeedPxPerSec = 300;

// How much more the dominant axis must move than the other axis for a
// swipe to be unambiguous -- prevents a diagonal drag from being classed
// as a clean horizontal/vertical swipe.
constexpr int32_t kSwipeDominanceRatioNumerator = 3;
constexpr int32_t kSwipeDominanceRatioDenominator = 2;

// A press held this long with the finger barely moved (within the tap-slop
// threshold, for the whole press) is a long press: a deliberate, resting
// finger, never a swipe or a tap. It opens the System menu (see the gesture
// dispatch in src/input/gesture_router.cpp). A finger that moved, even if it
// came back, is a swipe in progress, so a slow drag is a swipe, not a long
// press.
constexpr uint32_t kLongPressMs = 700;

// A resting finger shows no feedback for its first kHoldFeedbackStartMs, so a
// brief touch or the start of a drag never flashes anything; after that a ring
// fills until kLongPressMs (see TouchGestureTracker::hold_in_progress()).
constexpr uint32_t kHoldFeedbackStartMs = 300;

// How often the touch controller is read (the touch input's LVGL read period). The tracker only sees
// the finger at these reads, so this is the finest timing it can resolve; the hold feedback and the
// hold-to-confirm rows run off it. LVGL's default is 33 ms; 10 ms costs about three times the I2C
// reads (a few bytes each at 100 kHz, on the main loop) and keeps a hold's fill smooth.
constexpr uint32_t kTouchReadPeriodMs = 10;

// "Press lasted an unknown time": classify purely on distance.
constexpr uint32_t kUnknownGestureDurationMs = 0xFFFFFFFFu;

// Classifies a completed press-then-release as a tap, a long press or a swipe
// in one of four directions, from the position at press and at release (same
// pixel coordinate space LVGL uses for the touch indev) and how long it lasted.
//
//   - Movement under kTapMaxMovementPx in both axes: a tap.
//   - Otherwise a swipe needs a long enough drag (kSwipeMinDistancePx) or a
//     fast enough flick (kFlick*). A drag that is too short and too slow, or
//     too short and too late, is neither a tap nor a swipe: kNone, so a
//     sliding finger never turns into an unintended page change.
//   - A qualifying movement whose dominant axis doesn't sufficiently exceed
//     the other axis is ambiguous and reported as kNone rather than guessed
//     at.
inline TouchGesture classify_touch_gesture(int32_t start_x, int32_t start_y, int32_t end_x,
                                           int32_t end_y, uint32_t duration_ms) {
  const int32_t dx = end_x - start_x;
  const int32_t dy = end_y - start_y;
  const int32_t abs_dx = dx < 0 ? -dx : dx;
  const int32_t abs_dy = dy < 0 ? -dy : dy;

  // A long press: held long enough AND the finger barely moved (within the
  // tap-slop threshold in both axes). A moving finger is a swipe in progress,
  // never a long press. The guard keeps the distance-only overload (which
  // passes kUnknownGestureDurationMs) classifying by distance as before.
  if (duration_ms != kUnknownGestureDurationMs && duration_ms >= kLongPressMs &&
      abs_dx < kTapMaxMovementPx && abs_dy < kTapMaxMovementPx) {
    return TouchGesture::kLongPress;
  }

  if (abs_dx < kTapMaxMovementPx && abs_dy < kTapMaxMovementPx) {
    return TouchGesture::kTap;
  }

  const int32_t dominant = abs_dx >= abs_dy ? abs_dx : abs_dy;
  bool long_enough = dominant >= kSwipeMinDistancePx;
  if (!long_enough && dominant >= kFlickMinDistancePx && duration_ms <= kFlickMaxDurationMs) {
    // Average speed >= kFlickMinSpeedPxPerSec, in integers: dominant px over
    // max(duration, 1) ms. A zero-length press (both samples in one tick) is
    // treated as 1 ms rather than dividing by zero.
    const int64_t duration = duration_ms == 0 ? 1 : static_cast<int64_t>(duration_ms);
    long_enough = static_cast<int64_t>(dominant) * 1000 >=
                  static_cast<int64_t>(kFlickMinSpeedPxPerSec) * duration;
  }
  if (!long_enough) {
    return TouchGesture::kNone;
  }

  if (abs_dx >= abs_dy) {
    if (abs_dx * kSwipeDominanceRatioDenominator < abs_dy * kSwipeDominanceRatioNumerator) {
      return TouchGesture::kNone;
    }
    return dx > 0 ? TouchGesture::kSwipeRight : TouchGesture::kSwipeLeft;
  }

  if (abs_dy * kSwipeDominanceRatioDenominator < abs_dx * kSwipeDominanceRatioNumerator) {
    return TouchGesture::kNone;
  }
  return dy > 0 ? TouchGesture::kSwipeDown : TouchGesture::kSwipeUp;
}

// Distance-only classification, for a caller that doesn't know how long the
// press lasted: only a full-length drag counts as a swipe.
inline TouchGesture classify_touch_gesture(int32_t start_x, int32_t start_y, int32_t end_x,
                                           int32_t end_y) {
  return classify_touch_gesture(start_x, start_y, end_x, end_y, kUnknownGestureDurationMs);
}

// What one finger-lift looked like, for the tuning trace (see TouchGestureTracker::take_release()).
// Distances are the larger of the two axes.
struct TouchRelease {
  TouchGesture gesture = TouchGesture::kNone;  // what the board is told (kNone after a long press)
  TouchGesture classified =
      TouchGesture::kNone;   // the press on its own (kTap, kLongPress, a swipe, kNone)
  uint32_t duration_ms = 0;  // finger down to finger up
  int32_t travel_px = 0;     // press point to release point
};

// Turns a stream of touch samples (finger down/up, position, time) into one
// completed gesture per press/release, plus the long press the moment it is
// held long enough. Pure and clock-free -- the caller supplies the time -- so
// the whole press/move/release path, including its timing, is host-tested
// (tests/drivers/common/test_touch_gesture.cpp). FT3168Touch feeds it one
// sample per LVGL indev read.
class TouchGestureTracker {
public:
  void update(int32_t x, int32_t y, bool pressed, uint32_t now_ms) {
    if (pressed && !was_pressed_) {
      // Press start: seed press and last from this same sample, so a tap that
      // ends before a second sample arrives compares against itself (zero
      // delta) instead of a position left over from an unrelated gesture.
      press_x_ = x;
      press_y_ = y;
      last_x_ = x;
      last_y_ = y;
      press_ms_ = now_ms;
      moved_ = false;
      long_press_armed_ = false;
    } else if (pressed) {
      last_x_ = x;
      last_y_ = y;
      // Once the finger has left the tap-slop square the press is a drag for
      // good, even if it comes back: a wandering finger is not a resting hold.
      if (!moved_ && (abs_diff(last_x_, press_x_) >= kTapMaxMovementPx ||
                      abs_diff(last_y_, press_y_) >= kTapMaxMovementPx)) {
        moved_ = true;
      }
      // A press held long enough arms a long press while the finger is still
      // down (the System menu opens at the mark, not on release). Once armed,
      // the press is a long press no matter how it ends.
      if (!long_press_armed_ && !moved_ && now_ms - press_ms_ >= kLongPressMs) {
        long_press_armed_ = true;
        pending_ = TouchGesture::kLongPress;
      }
    } else if (was_pressed_) {
      // Release: classify the completed press. The finger is already up, so
      // `last` is where it left the glass. Unsigned subtraction keeps the
      // duration right across a millisecond-counter wrap.
      const uint32_t press_duration_ms = now_ms - press_ms_;
      const TouchGesture classified =
          long_press_armed_
              ? TouchGesture::kLongPress
              : classify_touch_gesture(press_x_, press_y_, last_x_, last_y_, press_duration_ms);
      release_ = TouchRelease();
      release_.classified = classified;
      release_.duration_ms = press_duration_ms;
      const int32_t atx = abs_diff(last_x_, press_x_);
      const int32_t aty = abs_diff(last_y_, press_y_);
      release_.travel_px = atx >= aty ? atx : aty;
      // The long press was reported when it armed; its release reports nothing more.
      pending_ = long_press_armed_ ? TouchGesture::kNone : classified;
      release_.gesture = pending_;
      have_release_ = true;
      long_press_armed_ = false;
    }
    was_pressed_ = pressed;
  }

  // True while a finger is down (as of the last update).
  bool pressed() const {
    return was_pressed_;
  }

  // True once a press has been held long enough to arm a long press (the
  // finger is still down).
  bool long_press_armed() const {
    return long_press_armed_;
  }

  // A finger resting still, on its way to a long press but not there yet: the feedback ring shows
  // while this is true and held_ms() is past kHoldFeedbackStartMs. False once it armed, moved or lifted.
  bool hold_in_progress() const {
    return was_pressed_ && !moved_ && !long_press_armed_;
  }
  uint32_t held_ms(uint32_t now_ms) const {
    return was_pressed_ ? now_ms - press_ms_ : 0;
  }
  // Where the finger came down (the logical, rotated space the gestures use), for the ring.
  int32_t press_x() const {
    return press_x_;
  }
  int32_t press_y() const {
    return press_y_;
  }

  // The details of the most recent finger-lift, once (false if none since the last call). Feeds the
  // tuning trace (touch_trace.h); independent of take(), and never acted on.
  bool release_ready() const {
    return have_release_;
  }
  bool take_release(TouchRelease *out) {
    if (!have_release_) {
      return false;
    }
    have_release_ = false;
    *out = release_;
    return true;
  }

  // Returns the most recently completed gesture and clears it.
  TouchGesture take() {
    const TouchGesture gesture = pending_;
    pending_ = TouchGesture::kNone;
    return gesture;
  }

private:
  static int32_t abs_diff(int32_t a, int32_t b) {
    const int32_t d = a - b;
    return d < 0 ? -d : d;
  }

  bool was_pressed_ = false;
  bool long_press_armed_ = false;
  bool moved_ = false;
  int32_t press_x_ = 0;
  int32_t press_y_ = 0;
  int32_t last_x_ = 0;
  int32_t last_y_ = 0;
  uint32_t press_ms_ = 0;
  TouchGesture pending_ = TouchGesture::kNone;
  TouchRelease release_;
  bool have_release_ = false;
};
