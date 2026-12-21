#pragma once

#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_pool_allocated.h"
#include "widgets/lv_robot_enabled_border_format.h"

// A pulsing accent-colored frame around the whole panel, shown while the Robot-contact lock holds
// (the robot is enabled, or cannot be told apart from enabled). It tells a person near the robot
// at a glance that the board is read-only and its touchscreen is off (ADR 0007), while leaving
// everything inside readable.
//
// Four thin strips along the edges and four quarter arcs at the corners (the panel's corners are
// rounded, and the frame follows them) rather than one bordered object: a border-only style change
// invalidates the object's whole area, which would redraw the full panel at every pulse step; the
// pieces invalidate only themselves. Laid out from the display's size, and again whenever it
// changes (the panel turns between landscape and portrait). Parented to lv_layer_top(), never
// clickable, so it cannot intercept touch. The numbers live in lv_robot_enabled_border_format.h.
class LVRobotEnabledBorder : public LVPoolAllocated {
public:
  // `corner_radius_px`: the panel's physical corner radius (lv_robot_enabled_border_format.h).
  LVRobotEnabledBorder(lv_obj_t *parent, int32_t corner_radius_px);
  ~LVRobotEnabledBorder();

  LVRobotEnabledBorder(const LVRobotEnabledBorder &) = delete;
  LVRobotEnabledBorder &operator=(const LVRobotEnabledBorder &) = delete;

  // Shows or hides the frame. Showing restarts the pulse at its dimmest.
  void set_active(bool active, uint32_t now_ms);
  bool active() const {
    return active_;
  }

  // Steps the pulse. A single flag test while inactive.
  void poll(uint32_t now_ms);

  uint8_t opacity() const {
    return opacity_;
  }

  // For tests: the four strips (top, bottom, left, right).
  lv_obj_t *strip(int index) const {
    return strips_[index];
  }

private:
  void apply_opacity(uint8_t opacity);
  void layout();

  // Calls `fn(lv_obj_t *&)` on each of the four strips and four corners.
  template <typename Fn>
  void for_each_piece(Fn fn) {
    for (lv_obj_t *&obj : strips_) {
      fn(obj);
    }
    for (lv_obj_t *&obj : corners_) {
      fn(obj);
    }
  }
  int32_t panel_width() const;
  int32_t panel_height() const;

  lv_obj_t *parent_;
  int32_t radius_;
  int32_t laid_out_w_ = 0;
  int32_t laid_out_h_ = 0;
  lv_obj_t *strips_[4] = {};
  lv_obj_t *corners_[4] = {};
  bool active_ = false;
  uint8_t opacity_ = 0;
  uint32_t started_ms_ = 0;
};
