#pragma once

#include <cstdint>
#include <cstdio>

#include "drivers/common/touch_gesture.h"

// One log line per finger-lift, for tuning the touch gestures by feel (docs/internals/gesture-tuning.md "Tuning the touch
// gestures"). Pure formatting, host-tested (tests/drivers/common/test_touch_trace.cpp); the board
// prints the line on the UDP trace channel from a flash-resident TU
// (src/boards/amoled164/board_touch_trace.cpp), so it costs nothing per poll and nothing in SRAM.
//
//   [touch] tap dur=80ms travel=3px
//   [touch] LONG PRESS dur=910ms travel=1px (opened the System menu at 700 ms)
//   [touch] swipe left dur=120ms travel=95px
//   [touch] ignored drag dur=400ms travel=50px
inline const char *touch_gesture_name(TouchGesture gesture) {
  switch (gesture) {
    case TouchGesture::kNone:
      return "ignored drag";
    case TouchGesture::kTap:
      return "tap";
    case TouchGesture::kLongPress:
      return "LONG PRESS";
    case TouchGesture::kSwipeLeft:
      return "swipe left";
    case TouchGesture::kSwipeRight:
      return "swipe right";
    case TouchGesture::kSwipeUp:
      return "swipe up";
    case TouchGesture::kSwipeDown:
      return "swipe down";
  }
  return "?";
}

// Writes the line (no newline) into out and returns its length (snprintf semantics).
// woke_screen: the touch only woke a dark screen, so the board dropped it.
inline int format_touch_release(char *out, size_t out_size, const TouchRelease &r,
                                bool woke_screen) {
  const unsigned long dur = r.duration_ms;
  const int travel = static_cast<int>(r.travel_px);
  const char *wake = woke_screen ? " [woke the screen, dropped]" : "";
  if (r.classified == TouchGesture::kLongPress) {
    return snprintf(out, out_size,
                    "[touch] LONG PRESS dur=%lums travel=%dpx (opened the System menu at %lu ms)%s",
                    dur, travel, static_cast<unsigned long>(kLongPressMs), wake);
  }
  return snprintf(out, out_size, "[touch] %s dur=%lums travel=%dpx%s",
                  touch_gesture_name(r.classified), dur, travel, wake);
}
