#pragma once

#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_pool_allocated.h"

// The X in a corner of a page that has no other way out: the diagnostics page, which the System menu
// opens and which a swipe right also leaves. A small button on the top layer (so it belongs to no page,
// and every touch outside it reaches the page), top right inside the safe-area margin, the same look
// and size as the System menu's own X. The page it sits over keeps its cell clear of the corner (see
// src/pages/builtin/diagnostics.json). Plain LVGL with no NT4, host-tested by
// tests/widgets/test_lv_exit_button.cpp. Flash-resident: built once when the page opens.
class LVExitButton : public LVPoolAllocated {
public:
  static constexpr int32_t kWidthPx = 56;
  static constexpr int32_t kHeightPx = 44;
  // The X ignores a touch for this long after it appears (the finger that opened the page).
  static constexpr uint32_t kSettleMs = 450;
  // The button is small (about 4.4 x 3.4 mm) and sits in a corner where the touch chip is least
  // accurate, so a touch within this many pixels of it, on every side, counts as a touch on it: an
  // invisible margin, the drawn button is unchanged (LVGL's extended click area).
  static constexpr int32_t kTapMarginPx = 14;

  // `on_exit(user)` is called when the X is tapped. `inset_px` is the safe-area margin
  // (PAGE_MANAGER_SAFE_AREA_INSET_PX).
  LVExitButton(int32_t inset_px, void (*on_exit)(void *user), void *user);
  ~LVExitButton();

  LVExitButton(const LVExitButton &) = delete;
  LVExitButton &operator=(const LVExitButton &) = delete;

  lv_obj_t *object() const {
    return button_;
  }

private:
  static void on_clicked(lv_event_t *e);
  static void on_deleted(lv_event_t *e);

  void (*on_exit_)(void *user);
  void *user_;
  lv_obj_t *button_ = nullptr;
  uint32_t created_ms_ = 0;
};
