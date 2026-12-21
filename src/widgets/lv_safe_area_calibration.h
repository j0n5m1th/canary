#pragma once

#include <cstdint>

#include "lvgl.h"

// A full-page calibration aid for kPageBezelClearancePx (see
// pages/page_manager.h): draws an "L" bracket at each of the display's
// four physical corners flush against the true screen edge (danger()
// red -- likely hidden under the panel's rounded bezel) and a second
// bracket at the current inset boundary (accent() green -- where
// page_manager.cpp actually starts drawing page content). Flash this
// page and look at the real hardware: if a red bracket is fully
// visible, the inset can shrink; if a green bracket is clipped, it
// needs to grow. Bump kPageBezelClearancePx and reflash until
// every green bracket is fully clear of the bezel with as little to
// spare as comfortable -- see pages/page_registry.cpp's "SafeAreaCalib"
// page, which is how this gets on screen. Confirmed this way against
// the real AMOLED-Touch-164 board at the current default (8px): each
// green bracket's corner point lands right where the bezel's rounded
// curve begins, not with slack to spare -- see
// kPageBezelClearancePx's own comment; re-check here again on
// a different physical unit or after any change to that constant.
//
// The bracket pairs are deliberately parented to the true, uninset
// screen root (see the constructor's screen_parent, not the page grid's
// own inset container) -- everything else this page manager draws goes
// through the already-inset page content container, which is exactly
// the boundary this page exists to check against, so it can't also be
// what draws the "true edge" reference marks.
//
// The brackets follow the display's rotation (LV_EVENT_SIZE_CHANGED on the
// screen), so they sit on the true corners in every hold; before this they
// kept the shape of whichever hold the page was opened in.
//
// Built entirely out of plain child lv_obj rectangles (bg_color, no
// border/radius), not lv_draw_line() -- see lv_field.h's header comment
// on why line/triangle draw primitives are avoided on this hardware.
class LVSafeAreaCalibration {
public:
  LVSafeAreaCalibration(lv_obj_t *parent, lv_obj_t *screen_parent, int32_t inset_px);

  ~LVSafeAreaCalibration();

  LVSafeAreaCalibration(const LVSafeAreaCalibration &) = delete;

  LVSafeAreaCalibration &operator=(const LVSafeAreaCalibration &) = delete;

  lv_obj_t *object() const;

private:
  // Sets every bar's size and position from the display's CURRENT
  // resolution: at construction, and again whenever the screen is
  // resized (the board turned between landscape and portrait).
  void place_brackets();

  static void on_screen_resized(lv_event_t *event);

  lv_obj_t *screen_parent_ = nullptr;
  int32_t inset_ = 0;

  // Up to 4 corners x 2 bars/corner x 2 sets (true edge, inset
  // boundary), in that order (set, corner TL/TR/BL/BR, horizontal bar
  // then vertical bar) -- fixed, all created up front, never grown.
  static constexpr size_t kMaxBars = 16;
  lv_obj_t *bars_[kMaxBars] = {};
  size_t bar_count_ = 0;

  lv_obj_t *root_ = nullptr;  // Hosts the instructional label; lives
                              // inside the normal (inset) page grid
                              // cell, so its own lifecycle is handled
                              // the same way every other widget's is.
};
