#pragma once

#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_pool_allocated.h"

// The ring that fills under a resting finger on its way to a long press (touch_gesture.h's
// kHoldFeedbackStartMs .. kLongPressMs): where the finger came down, filling clockwise from the top.
// It sits on the top layer, so it follows no page and survives every page change, never takes a touch
// itself and is deleted the moment the hold ends. Plain LVGL with no NT4, host-tested by
// tests/widgets/test_lv_hold_ring.cpp. Flash-resident: built and torn down per hold.
class LVHoldRing : public LVPoolAllocated {
public:
  // The ring's outer diameter, and how far it keeps clear of the screen edge.
  static constexpr int32_t kSizePx = 72;
  static constexpr int32_t kEdgeMarginPx = 4;

  // Centered on (x, y) in the display's logical (rotated) space, nudged inward so it stays on screen.
  LVHoldRing(int32_t x, int32_t y);
  ~LVHoldRing();

  LVHoldRing(const LVHoldRing &) = delete;
  LVHoldRing &operator=(const LVHoldRing &) = delete;

  // 0 (empty) to 100 (full). A no-op for an unchanged value.
  void set_percent(uint32_t percent);

  uint32_t percent() const {
    return percent_;
  }
  lv_obj_t *object() const {
    return arc_;
  }

private:
  static void on_deleted(lv_event_t *e);

  lv_obj_t *arc_ = nullptr;
  uint32_t percent_ = 0;
};

// Where the ring's top-left corner goes for a finger at (x, y) on a screen of this size: centered on
// the finger, then pulled inside the screen's edge margin. Pure, so the placement is tested directly.
struct LVHoldRingPlace {
  int32_t x;
  int32_t y;
};
constexpr LVHoldRingPlace lv_hold_ring_place(int32_t finger_x, int32_t finger_y, int32_t screen_w,
                                             int32_t screen_h) {
  int32_t x = finger_x - LVHoldRing::kSizePx / 2;
  int32_t y = finger_y - LVHoldRing::kSizePx / 2;
  const int32_t max_x = screen_w - LVHoldRing::kSizePx - LVHoldRing::kEdgeMarginPx;
  const int32_t max_y = screen_h - LVHoldRing::kSizePx - LVHoldRing::kEdgeMarginPx;
  if (x > max_x) {
    x = max_x;
  }
  if (y > max_y) {
    y = max_y;
  }
  if (x < LVHoldRing::kEdgeMarginPx) {
    x = LVHoldRing::kEdgeMarginPx;
  }
  if (y < LVHoldRing::kEdgeMarginPx) {
    y = LVHoldRing::kEdgeMarginPx;
  }
  return {x, y};
}
