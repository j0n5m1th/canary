#include "lv_radial_gauge.h"
#include "cstr_copy.h"

#include <cstring>

#include "lv_key_value_format.h"
#include "lv_radial_gauge_format.h"
#include "lv_theme_canary.h"

namespace {

// A 270-degree sweep with the open gap centered at the bottom (LVGL's
// angle 0 is 3 o'clock, increasing clockwise, so 90 is straight down) --
// the standard instrument-gauge look, e.g. a car's speedometer.
constexpr int32_t kArcStartAngle = 135;
constexpr int32_t kArcEndAngle = 45;

}  // namespace

LVRadialGauge::LVRadialGauge(lv_obj_t *parent, const char *key, double min_value, double max_value,
                             uint8_t decimals, uint8_t span)
    : min_value_(min_value), max_value_(max_value), decimals_(decimals) {
  create(parent, key, lv_radial_gauge::arc_diameter_for_span(span));
}

LVRadialGauge::~LVRadialGauge() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);

    root_ = nullptr;
    key_label_ = nullptr;
    arc_ = nullptr;
    value_label_ = nullptr;
  }
}

void LVRadialGauge::create(lv_obj_t *parent, const char *key, int32_t arc_size) {
  // ------------------------------------------------------------------------
  // Root container: key label, arc, numeric readout, stacked.
  // ------------------------------------------------------------------------

  root_ = lv_obj_create(parent);

  lv_obj_remove_style_all(root_);

  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);

  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);

  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_set_style_pad_row(root_, 2, 0);

  lv_obj_set_size(root_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);

  key_label_ = lv_label_create(root_);

  lv_label_set_text(key_label_, key != nullptr ? key : "");

  lv_obj_add_style(key_label_, &lv_theme_canary::key_style(), 0);

  // ------------------------------------------------------------------------
  // Arc.
  // ------------------------------------------------------------------------

  arc_ = lv_arc_create(root_);

  lv_obj_set_size(arc_, arc_size, arc_size);

  lv_arc_set_bg_angles(arc_, kArcStartAngle, kArcEndAngle);

  lv_arc_set_rotation(arc_, 0);

  lv_arc_set_range(arc_, 0, lv_radial_gauge::kArcResolution);

  lv_arc_set_value(arc_, 0);

  lv_obj_add_style(arc_, &lv_theme_canary::arc_track_style(), LV_PART_MAIN);

  lv_obj_add_style(arc_, &lv_theme_canary::accent_arc_style(), LV_PART_INDICATOR);

  // A plain readout, not a draggable input -- see the Tier 1 rollout
  // notes on why every widget in this batch is display-only for now.
  // Removing the knob's style entirely (rather than just its size)
  // also removes the default theme's focus/pressed visuals on it.
  lv_obj_remove_style(arc_, nullptr, LV_PART_KNOB);

  lv_obj_remove_flag(arc_, LV_OBJ_FLAG_CLICKABLE);

  // ------------------------------------------------------------------------
  // Numeric readout -- centered inside the arc's own bounding box
  // (a child of arc_, not stacked below it as a third row), the usual
  // instrument-gauge convention. This is also what keeps the widget's
  // overall footprint close to square: a label stacked below the arc
  // adds a full extra text line of height for comparatively little
  // width, which would make the widget narrow and tall (67x98px) rather
  // than roughly square.
  // ------------------------------------------------------------------------

  value_label_ = lv_label_create(arc_);

  // Shows "--" until the NT4 wrapper's first real poll() -- same
  // pending-value convention as LVKeyValue/NT4DoubleKeyValue.
  cstr_copy(value_text_, sizeof(value_text_), "--");
  lv_label_set_text_static(value_label_, value_text_);

  lv_obj_add_style(value_label_, &lv_theme_canary::value_style(), 0);

  // lv_obj_align()'s alignment is "sticky" -- LVGL recomputes the
  // label's position from it automatically whenever the label's own
  // size changes (e.g. its text getting longer/shorter), so this only
  // needs to be set once here, not re-applied on every set_value().
  lv_obj_align(value_label_, LV_ALIGN_CENTER, 0, 0);

  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

void LVRadialGauge::on_size_changed(lv_event_t *event) {
  static_cast<LVRadialGauge *>(lv_event_get_user_data(event))->update_layout();
}

// The arc, its width and the reading's font follow the card: the largest arc that fits (the key above
// it when that leaves one worth drawing).
void LVRadialGauge::update_layout() {
  const int32_t cw = lv_obj_get_content_width(root_);
  const int32_t ch = lv_obj_get_content_height(root_);
  if (cw <= 0 || ch <= 0) {
    return;
  }
  lv_point_t key_size;
  lv_text_get_size(&key_size, lv_label_get_text(key_label_), lv_theme_canary::font_normal(), 0, 0,
                   LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  // The small font only matters when the key does not fit in the normal one.
  lv_point_t key_small_size = key_size;
  if (key_size.x > cw) {
    lv_text_get_size(&key_small_size, lv_label_get_text(key_label_), lv_theme_canary::font_small(),
                     0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  }
  const lv_radial_gauge::Plan plan = lv_radial_gauge::plan(cw, ch, key_size.x, key_small_size.x);
  if (has_plan_ && plan == plan_) {
    return;
  }
  plan_ = plan;
  has_plan_ = true;

  if (plan.show_key) {
    lv_obj_remove_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_font(
        key_label_, plan.small_key ? lv_theme_canary::font_small() : lv_theme_canary::font_normal(),
        0);
    lv_obj_set_width(key_label_, cw);
    lv_obj_set_height(key_label_, lv_radial_gauge::kKeyLinePx);
    lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);
  } else {
    lv_obj_add_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  }

  lv_obj_set_size(arc_, plan.diameter, plan.diameter);
  const int32_t width =
      plan.diameter / 9 < 4 ? 4 : (plan.diameter / 9 > 14 ? 14 : plan.diameter / 9);
  lv_obj_set_style_arc_width(arc_, width, LV_PART_MAIN);
  lv_obj_set_style_arc_width(arc_, width, LV_PART_INDICATOR);

  fit_reading();
}

// The reading's font: the arc's size caps it (value_tier), and the actual text steps it down further so a
// long reading ("123456.8") stays inside the arc instead of being clipped by its edges.
void LVRadialGauge::fit_reading() {
  if (!has_plan_) {
    return;
  }
  if (plan_.value_tier == 0) {
    lv_obj_add_flag(value_label_, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  const lv_font_t *fonts[] = {nullptr, &lv_font_montserrat_14, lv_theme_canary::font_small(),
                              lv_theme_canary::font_prominent(), &lv_font_montserrat_28};
  // The widest the text can be: the chord through the arc's inside, a little inside the stroke.
  const int32_t width = plan_.diameter * 7 / 10;
  int tier = plan_.value_tier;
  while (tier > 1) {
    lv_point_t size;
    lv_text_get_size(&size, value_text_, fonts[tier], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x <= width) {
      break;
    }
    --tier;
  }
  lv_obj_remove_flag(value_label_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_style_text_font(value_label_, fonts[tier], 0);
  // Still too wide at the smallest font: end in "..." inside the arc rather than being clipped by its edges.
  // (DOTS needs an owned copy of the text, not the static buffer, so only a reading that needs it pays that.)
  lv_point_t size;
  lv_text_get_size(&size, value_text_, fonts[tier], 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  const bool too_wide = size.x > width;
  lv_obj_set_width(value_label_, too_wide ? width : LV_SIZE_CONTENT);
  lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(value_label_,
                         too_wide ? LV_LABEL_LONG_MODE_DOTS : LV_LABEL_LONG_MODE_WRAP);
  if (too_wide) {
    lv_obj_set_height(value_label_, lv_font_get_line_height(fonts[tier]));
    lv_label_set_text(value_label_, value_text_);  // an owned copy, so DOTS can cut it
    reading_owned_ = true;
  } else {
    lv_obj_set_height(value_label_, LV_SIZE_CONTENT);
    if (reading_owned_) {
      lv_label_set_text_static(value_label_, value_text_);
      reading_owned_ = false;
    }
  }
  lv_obj_align(value_label_, LV_ALIGN_CENTER, 0, 0);
}

void LVRadialGauge::set_unit(const char *unit) {
  unit_[0] = '\0';
  if (unit != nullptr) {
    cstr_copy(unit_, sizeof(unit_), unit);
  }
}

void LVRadialGauge::set_value(double value) {
  char buffer[kValueTextMax];
  if (lv_key_value::format_double(value, decimals_, buffer, sizeof(buffer)) != 0 &&
      (lv_key_value::append_unit(buffer, sizeof(buffer), unit_), true) &&
      std::strcmp(value_text_, buffer) != 0) {
    cstr_copy(value_text_, sizeof(value_text_), buffer);
    if (reading_owned_) {
      lv_label_set_text(value_label_, value_text_);  // keep the owned copy in step
    } else {
      lv_label_set_text_static(value_label_, value_text_);
    }
    fit_reading();  // a longer or shorter reading may need another font
  }

  lv_arc_set_value(arc_, lv_radial_gauge::to_arc_value(value, min_value_, max_value_));
}

lv_obj_t *LVRadialGauge::object() const {
  return root_;
}
