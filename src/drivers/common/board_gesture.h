#pragma once

#include <cstdint>

// A touch/IMU-derived input event, recognized by canary_board_poll().
// Boards with no touchscreen (e.g. the 1.47" LCD board) always report kNone.
enum class BoardGesture {
  kNone,
  kTap,
  kLongPress,
  kSwipeLeft,
  kSwipeRight,
  kSwipeUp,
  kSwipeDown,
};

// A finger resting on the glass on its way to a long press (see touch_gesture.h): the feedback ring
// shows at (x, y) once held_ms passes kHoldFeedbackStartMs. Coordinates are in the display's logical
// (rotated) space, the same space LVGL objects are placed in. Boards with no touchscreen never report
// one.
struct BoardHold {
  bool active = false;
  uint32_t held_ms = 0;
  int32_t x = 0;
  int32_t y = 0;
};
