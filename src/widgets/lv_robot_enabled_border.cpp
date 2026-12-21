#include "widgets/lv_robot_enabled_border.h"

#include <algorithm>

#include "widgets/lv_inert.h"
#include "widgets/lv_theme_canary.h"

namespace {

lv_obj_t *make_strip(lv_obj_t *parent) {
  lv_obj_t *strip = lv_obj_create(parent);
  lv_obj_remove_style_all(strip);
  lv_obj_make_inert(strip);
  lv_obj_add_style(strip, &lv_theme_canary::accent_fill_style(), 0);
  lv_obj_add_flag(strip, LV_OBJ_FLAG_HIDDEN);
  return strip;
}

// One quarter of the rounded corner: an arc object the size of the full circle, of which only its
// background arc between `start` and `end` degrees is drawn.
lv_obj_t *make_corner(lv_obj_t *parent, int32_t start, int32_t end) {
  lv_obj_t *arc = lv_arc_create(parent);
  lv_obj_remove_style_all(arc);
  lv_obj_make_inert(arc);
  lv_obj_add_style(arc, &lv_theme_canary::accent_arc_style(), LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc, lv_robot_enabled_border::kThicknessPx, LV_PART_MAIN);
  lv_obj_set_style_arc_rounded(arc, false, LV_PART_MAIN);
  lv_arc_set_rotation(arc, 0);
  lv_arc_set_bg_angles(arc, static_cast<lv_value_precise_t>(start),
                       static_cast<lv_value_precise_t>(end));
  lv_obj_add_flag(arc, LV_OBJ_FLAG_HIDDEN);
  return arc;
}

}  // namespace

LVRobotEnabledBorder::LVRobotEnabledBorder(lv_obj_t *parent, int32_t corner_radius_px)
    : parent_(parent), radius_(corner_radius_px) {
  // Strips: top, bottom, left, right. Corners: top-left, top-right, bottom-right, bottom-left.
  for (int i = 0; i < 4; ++i) {
    strips_[i] = make_strip(parent);
  }
  corners_[0] = make_corner(parent, 180, 270);
  corners_[1] = make_corner(parent, 270, 360);
  corners_[2] = make_corner(parent, 0, 90);
  corners_[3] = make_corner(parent, 90, 180);
  layout();
}

LVRobotEnabledBorder::~LVRobotEnabledBorder() {
  for_each_piece([](lv_obj_t *&obj) {
    if (obj != nullptr) {
      lv_obj_delete(obj);
      obj = nullptr;
    }
  });
}

int32_t LVRobotEnabledBorder::panel_width() const {
  return lv_display_get_horizontal_resolution(lv_obj_get_display(parent_));
}

int32_t LVRobotEnabledBorder::panel_height() const {
  return lv_display_get_vertical_resolution(lv_obj_get_display(parent_));
}

// Places every piece from the display's size now. The panel turns between landscape and portrait
// at runtime, which swaps the parent's width and height, so this runs again whenever they change.
void LVRobotEnabledBorder::layout() {
  const int32_t w = panel_width();
  const int32_t h = panel_height();
  if (w <= 0 || h <= 0) {
    return;
  }
  laid_out_w_ = w;
  laid_out_h_ = h;
  const int32_t t = lv_robot_enabled_border::kThicknessPx;
  const int32_t r = std::min({radius_, w / 2, h / 2});
  const int32_t straight_w = w - 2 * r;
  const int32_t straight_h = h - 2 * r;

  lv_obj_set_size(strips_[0], straight_w, t);
  lv_obj_set_pos(strips_[0], r, 0);
  lv_obj_set_size(strips_[1], straight_w, t);
  lv_obj_set_pos(strips_[1], r, h - t);
  lv_obj_set_size(strips_[2], t, straight_h);
  lv_obj_set_pos(strips_[2], 0, r);
  lv_obj_set_size(strips_[3], t, straight_h);
  lv_obj_set_pos(strips_[3], w - t, r);

  const int32_t d = 2 * r;
  const lv_point_t origins[4] = {{0, 0}, {w - d, 0}, {w - d, h - d}, {0, h - d}};
  for (int i = 0; i < 4; ++i) {
    lv_obj_set_size(corners_[i], d, d);
    lv_obj_set_pos(corners_[i], origins[i].x, origins[i].y);
  }
}

void LVRobotEnabledBorder::apply_opacity(uint8_t opacity) {
  opacity_ = opacity;
  for (lv_obj_t *strip : strips_) {
    lv_obj_set_style_bg_opa(strip, opacity, 0);
  }
  for (lv_obj_t *corner : corners_) {
    lv_obj_set_style_arc_opa(corner, opacity, LV_PART_MAIN);
  }
}

void LVRobotEnabledBorder::set_active(bool active, uint32_t now_ms) {
  if (active == active_) {
    return;
  }
  active_ = active;
  started_ms_ = now_ms;
  if (active) {
    layout();
  }
  for_each_piece([active](lv_obj_t *&obj) { lv_obj_set_flag(obj, LV_OBJ_FLAG_HIDDEN, !active); });
  if (active) {
    apply_opacity(lv_robot_enabled_border::opacity_at(0));
  }
}

void LVRobotEnabledBorder::poll(uint32_t now_ms) {
  if (!active_) {
    return;
  }
  if (panel_width() != laid_out_w_ || panel_height() != laid_out_h_) {
    layout();
  }
  const uint8_t opacity = lv_robot_enabled_border::opacity_at(now_ms - started_ms_);
  if (opacity != opacity_) {
    apply_opacity(opacity);
  }
}
