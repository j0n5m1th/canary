#include "widgets/lv_hold_ring.h"

#include "widgets/lv_theme_canary.h"

namespace {
namespace theme = lv_theme_canary;

constexpr int32_t kStartAngle = 270;  // 12 o'clock
constexpr int32_t kRingWidthPx = 6;

}  // namespace

LVHoldRing::LVHoldRing(int32_t x, int32_t y) {
  lv_obj_t *top = lv_layer_top();
  lv_display_t *display = lv_obj_get_display(top);
  const LVHoldRingPlace place =
      lv_hold_ring_place(x, y, lv_display_get_horizontal_resolution(display),
                         lv_display_get_vertical_resolution(display));

  arc_ = lv_arc_create(top);
  lv_obj_set_size(arc_, kSizePx, kSizePx);
  lv_obj_set_pos(arc_, place.x, place.y);
  lv_arc_set_rotation(arc_, kStartAngle);
  lv_arc_set_bg_angles(arc_, 0, 360);
  lv_arc_set_range(arc_, 0, 100);
  lv_arc_set_value(arc_, 0);
  lv_obj_add_style(arc_, &theme::arc_track_style(), LV_PART_MAIN);
  lv_obj_add_style(arc_, &theme::accent_arc_style(), LV_PART_INDICATOR);
  lv_obj_set_style_arc_width(arc_, kRingWidthPx, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc_, kRingWidthPx, LV_PART_INDICATOR);
  // A readout, never an input: no knob, and the finger under it must reach the page.
  lv_obj_remove_style(arc_, nullptr, LV_PART_KNOB);
  lv_obj_remove_flag(arc_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(arc_, on_deleted, LV_EVENT_DELETE, this);
}

LVHoldRing::~LVHoldRing() {
  if (arc_ != nullptr) {
    lv_obj_delete(arc_);  // fires on_deleted, which clears arc_
  }
  arc_ = nullptr;
}

void LVHoldRing::set_percent(uint32_t percent) {
  if (percent > 100) {
    percent = 100;
  }
  if (percent == percent_ || arc_ == nullptr) {
    return;
  }
  percent_ = percent;
  lv_arc_set_value(arc_, static_cast<int32_t>(percent));
}

void LVHoldRing::on_deleted(lv_event_t *e) {
  auto *self = static_cast<LVHoldRing *>(lv_event_get_user_data(e));
  if (self != nullptr && lv_event_get_target(e) == self->arc_) {
    self->arc_ = nullptr;
  }
}
