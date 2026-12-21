#pragma once

#include <cstdint>

#include "drivers/common/touch_gesture.h"

// Pure decision logic for "may this LVGL click act?" -- no LVGL, no hardware, so
// host-tested on its own (tests/widgets/test_touch_click_guard.cpp). The LVGL glue
// is lv_click_guard.{h,cpp}.
//
// Why it exists. LVGL sends CLICKED to the object a press started on whenever the
// finger lifts without LVGL having started a scroll. The page container is never
// scrollable (a swipe is a navigation gesture, see page_manager.cpp), so a swipe
// that starts on a tappable card and lifts while still over it ends in a CLICKED
// -- the selectable would open, or a command button would fire, in the middle of a
// page swipe. Separately, the touch driver (ft3168_touch.cpp) lets the LVGL
// pointer read and the swipe classifier see the same samples, but LVGL acts on the
// release in the very read that the classifier completes it in, so the classifier's
// verdict (the board's gesture) is not available yet when CLICKED arrives. The
// guard therefore reapplies the classifier's own rule (classify_touch_gesture(),
// the function the tracker uses) to the press and release points LVGL reports: a
// click only counts when the same press-to-release path is a TAP to the tracker
// (under kTapMaxMovementPx in both axes). Anything the tracker would call a swipe,
// or an ambiguous drag, never clicks.
//
// A touch that only woke a dark screen must not act either: the board drops that
// touch's gesture (board_amoled164.cpp), but LVGL has no idea the panel was off and
// would still deliver the click to whatever is under the finger.

namespace touch_click {

// Whether a click on an object may act, given where the press began, where the
// finger lifted, and whether the touch woke a dark screen.
//
//   has_press   - a press origin was recorded for this touch. A click with no
//                 recorded press (a synthetic event, not from the pointer) has no
//                 movement to judge and is accepted.
//   began_dark  - the touch began while the panel was off.
inline bool click_may_act(bool has_press, int32_t press_x, int32_t press_y, int32_t release_x,
                          int32_t release_y, bool began_dark) {
  if (began_dark) {
    return false;
  }
  if (!has_press) {
    return true;
  }
  return classify_touch_gesture(press_x, press_y, release_x, release_y) == TouchGesture::kTap;
}

}  // namespace touch_click
