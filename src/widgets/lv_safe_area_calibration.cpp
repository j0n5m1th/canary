#include "lv_safe_area_calibration.h"

#include <algorithm>

#include "lv_theme_canary.h"

namespace {

constexpr int32_t kBracketLength = 16;
constexpr int32_t kBracketThickness = 2;

// Corner index -> which way each of its two bars extends from the
// corner point, toward the inside of the screen. TL/BL bars extend
// rightward (h_dir +1); TR/BR extend leftward (h_dir -1). TL/TR extend
// downward (v_dir +1); BL/BR extend upward (v_dir -1).
constexpr int kCornerHDir[4] = {+1, -1, +1, -1};  // TL, TR, BL, BR
constexpr int kCornerVDir[4] = {+1, +1, -1, -1};

lv_obj_t *make_bar(lv_obj_t *parent, lv_style_t &style) {
  lv_obj_t *bar = lv_obj_create(parent);
  lv_obj_remove_style_all(bar);
  lv_obj_add_style(bar, &style, 0);
  lv_obj_set_style_border_width(bar, 0, 0);
  lv_obj_set_style_radius(bar, 0, 0);
  return bar;
}

}  // namespace

LVSafeAreaCalibration::LVSafeAreaCalibration(lv_obj_t *parent, lv_obj_t *screen_parent,
                                             int32_t inset_px)
    : screen_parent_(screen_parent), inset_(std::max<int32_t>(inset_px, 0)) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_set_size(root_, LV_PCT(100), LV_PCT(100));

  lv_obj_t *label = lv_label_create(root_);
  lv_label_set_text_fmt(label, "SAFE AREA CALIB\nred=true edge\ngreen=closest content (%ldpx)",
                        static_cast<long>(inset_px));
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_add_style(label, &lv_theme_canary::value_style(), 0);
  lv_obj_center(label);

  // True-edge set first (offset 0) -- always drawn, since it's the
  // one reference point that never moves regardless of how the inset
  // constant gets tuned. Inset-boundary set is skipped when inset is
  // 0 -- it would sit exactly on top of the true-edge bracket, only
  // hiding it under whichever color is drawn second.
  const int set_count = inset_ > 0 ? 2 : 1;
  for (int set = 0; set < set_count; ++set) {
    lv_style_t &style =
        set == 0 ? lv_theme_canary::danger_fill_style() : lv_theme_canary::accent_fill_style();
    for (int bar = 0; bar < 8; ++bar) {
      if (bar_count_ < kMaxBars) {
        bars_[bar_count_++] = make_bar(screen_parent_, style);
      }
    }
  }
  place_brackets();

  // The brackets hang off the screen, not off the page's own container, so
  // nothing re-lays them out when the board is turned: LVGL resizes the
  // screen (and tells it so) and the brackets would stay where the old shape
  // put them -- off the panel in the other hold, which defeats a tool whose
  // whole point is where the true corners are.
  lv_obj_add_event_cb(screen_parent_, on_screen_resized, LV_EVENT_SIZE_CHANGED, this);
}

LVSafeAreaCalibration::~LVSafeAreaCalibration() {
  lv_obj_remove_event_cb_with_user_data(screen_parent_, on_screen_resized, this);
  for (size_t i = 0; i < bar_count_; ++i) {
    lv_obj_delete(bars_[i]);
    bars_[i] = nullptr;
  }
  if (root_ != nullptr) {
    lv_obj_delete(root_);  // Also takes the instructional label with it.
    root_ = nullptr;
  }
}

void LVSafeAreaCalibration::on_screen_resized(lv_event_t *event) {
  static_cast<LVSafeAreaCalibration *>(lv_event_get_user_data(event))->place_brackets();
}

void LVSafeAreaCalibration::place_brackets() {
  lv_display_t *display = lv_obj_get_display(screen_parent_);
  if (display == nullptr) {
    return;  // a screen being torn down: nothing to place against
  }
  const int32_t w = lv_display_get_horizontal_resolution(display);
  const int32_t h = lv_display_get_vertical_resolution(display);
  const int32_t offsets[2] = {0, inset_};

  for (size_t first = 0; first + 1 < bar_count_; first += 2) {
    const size_t bracket = first / 2;
    const int32_t off = offsets[bracket / 4];
    const int corner = static_cast<int>(bracket % 4);
    const int32_t corner_x = (corner % 2 == 0) ? off : w - 1 - off;
    const int32_t corner_y = (corner < 2) ? off : h - 1 - off;

    const int h_dir = kCornerHDir[corner];
    const int v_dir = kCornerVDir[corner];
    const int32_t h_bar_x = h_dir > 0 ? corner_x : corner_x - kBracketLength + 1;
    const int32_t h_bar_y = v_dir > 0 ? corner_y : corner_y - kBracketThickness + 1;
    const int32_t v_bar_x = h_dir > 0 ? corner_x : corner_x - kBracketThickness + 1;
    const int32_t v_bar_y = v_dir > 0 ? corner_y : corner_y - kBracketLength + 1;

    lv_obj_set_size(bars_[first], kBracketLength, kBracketThickness);
    lv_obj_set_pos(bars_[first], h_bar_x, h_bar_y);
    lv_obj_set_size(bars_[first + 1], kBracketThickness, kBracketLength);
    lv_obj_set_pos(bars_[first + 1], v_bar_x, v_bar_y);
  }
}

lv_obj_t *LVSafeAreaCalibration::object() const {
  return root_;
}
