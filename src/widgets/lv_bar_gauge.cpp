#include "lv_bar_gauge.h"
#include "cstr_copy.h"

#include <cstring>

#include "lv_bar_gauge_format.h"
#include "lv_key_value_format.h"
#include "lv_theme_canary.h"

namespace {

constexpr int32_t kBarHeight = 10;

}  // namespace

LVBarGauge::LVBarGauge(lv_obj_t *parent, const char *key, double min_value, double max_value,
                       uint8_t decimals, bool interactive)
    : min_value_(min_value), max_value_(max_value), decimals_(decimals), interactive_(interactive) {
  create(parent, key);
}

LVBarGauge::~LVBarGauge() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);

    root_ = nullptr;
    key_label_ = nullptr;
    value_label_ = nullptr;
    bar_ = nullptr;
  }
}

void LVBarGauge::create(lv_obj_t *parent, const char *key) {
  // ------------------------------------------------------------------------
  // Root container: key/value header row, bar underneath.
  // ------------------------------------------------------------------------

  root_ = lv_obj_create(parent);

  lv_obj_remove_style_all(root_);

  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);

  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);

  lv_obj_set_style_pad_row(root_, 2, 0);

  // Content-sized by default (a standalone fallback), but this widget
  // is only ever actually placed via mounted_page.cpp's mount(),
  // which stretches it to its full grid cell width -- see that
  // function's own comment. header/bar_ below are sized relative to
  // *that* resolved width (LV_PCT(100)), which is what actually fills
  // the cell out, not just root_'s own card_style() background.
  lv_obj_set_size(root_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);

  // ------------------------------------------------------------------------
  // Header: key label at its natural width, value label pushed flush
  // to the row's right edge (SPACE_BETWEEN) -- safe now that header's
  // own width is a real LV_PCT(100), not the labels' own combined
  // content width: a label as long as "Distance (m)" just leaves a
  // smaller gap before the value and cannot overlap it (a
  // content-sized header with this same SPACE_BETWEEN alignment would).
  // ------------------------------------------------------------------------

  lv_obj_t *header = lv_obj_create(root_);
  header_ = header;

  lv_obj_remove_style_all(header);

  lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);

  lv_obj_set_flex_align(header, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_set_style_pad_column(header, 6, 0);

  lv_obj_set_size(header, LV_PCT(100), LV_SIZE_CONTENT);

  key_label_ = lv_label_create(header);

  lv_label_set_text(key_label_, key != nullptr ? key : "");

  lv_obj_add_style(key_label_, &lv_theme_canary::key_style(), 0);

  value_label_ = lv_label_create(header);

  // Shows "--" until the NT4 wrapper's first real poll() -- same
  // pending-value convention as LVKeyValue/NT4DoubleKeyValue.
  cstr_copy(value_text_, sizeof(value_text_), "--");
  lv_label_set_text_static(value_label_, value_text_);

  lv_obj_add_style(value_label_, &lv_theme_canary::value_style(), 0);

  // ------------------------------------------------------------------------
  // Bar.
  // ------------------------------------------------------------------------

  // An interactive gauge is the number slider's face: an lv_slider (an lv_bar the
  // finger can drag) instead of a plain bar. Everything else about the layout is
  // shared; the owner (NT4NumberSlider) handles the touch.
  bar_ = interactive_ ? lv_slider_create(root_) : lv_bar_create(root_);

  // LV_PCT(100), not a fixed pixel width -- see this function's own
  // comment on root_'s sizing above: this is what actually fills the
  // grid cell's width, not just header/root_'s card_style() background.
  lv_obj_set_size(bar_, LV_PCT(100), kBarHeight);

  lv_bar_set_range(bar_, 0, lv_bar_gauge::kBarResolution);

  lv_obj_add_style(bar_, &lv_theme_canary::bar_track_style(), LV_PART_MAIN);

  // Fixed accent color until/unless set_thresholds() is called -- see
  // repaint_band(). Use shared style instead of direct color setting.
  lv_obj_add_style(bar_, &lv_theme_canary::accent_fill_style(), LV_PART_INDICATOR);
  current_band_style_ = &lv_theme_canary::accent_fill_style();

  // Flat, square fill/track -- matches led_style()'s de-rounding of
  // lv_led elsewhere in this theme, rather than LVGL's default rounded
  // bar look.
  lv_obj_set_style_radius(bar_, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(bar_, 0, LV_PART_INDICATOR);

  if (interactive_) {
    // A square handle that overhangs the track by 4 px each side, and a touch area
    // wider than the track so it is easy to hit with a fingertip.
    lv_obj_add_style(bar_, &lv_theme_canary::knob_style(), LV_PART_KNOB);
    lv_obj_set_style_radius(bar_, 0, LV_PART_KNOB);
    lv_obj_set_style_pad_all(bar_, 4, LV_PART_KNOB);
    lv_obj_set_ext_click_area(bar_, 10);
  }

  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

// ============================================================================
// Adaptive layout
// ============================================================================

void LVBarGauge::on_size_changed(lv_event_t *event) {
  static_cast<LVBarGauge *>(lv_event_get_user_data(event))->update_layout();
}

void LVBarGauge::update_layout() {
  const int32_t cw = lv_obj_get_content_width(root_);
  const int32_t ch = lv_obj_get_content_height(root_);
  if (cw <= 0 || ch <= 0) {
    return;
  }

  lv_point_t key_size;
  lv_point_t value_size;
  lv_text_get_size(&key_size, lv_label_get_text(key_label_), lv_theme_canary::font_normal(), 0, 0,
                   LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  lv_text_get_size(&value_size, value_text_, lv_theme_canary::font_prominent(), 0, 0, LV_COORD_MAX,
                   LV_TEXT_FLAG_NONE);

  const lv_bar_gauge_layout::Plan plan =
      lv_bar_gauge_layout::plan(cw, ch, key_size.x, value_size.x);
  if (has_plan_ && plan == plan_) {
    return;
  }
  plan_ = plan;
  has_plan_ = true;
  apply_layout(plan);
}

void LVBarGauge::apply_layout(const lv_bar_gauge_layout::Plan &plan) {
  using lv_bar_gauge_layout::Form;

  const lv_font_t *key_font =
      plan.compact ? lv_theme_canary::font_small() : lv_theme_canary::font_normal();
  const lv_font_t *value_font =
      plan.compact ? lv_theme_canary::font_small() : lv_theme_canary::font_prominent();
  lv_obj_set_style_text_font(key_label_, key_font, 0);
  lv_obj_set_style_text_font(value_label_, value_font, 0);
  lv_obj_set_height(key_label_, lv_font_get_line_height(key_font));
  lv_obj_set_height(value_label_, lv_font_get_line_height(value_font));
  lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);
  lv_label_set_long_mode(value_label_, LV_LABEL_LONG_MODE_DOTS);
  if (plan.show_value) {
    lv_obj_remove_flag(value_label_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(value_label_, LV_OBJ_FLAG_HIDDEN);
  }
  if (plan.show_key) {
    lv_obj_remove_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  }

  if (plan.form == Form::kVertical) {
    // Key, then value, centered above a vertical bar that fills the rest of the card.
    lv_obj_set_flex_flow(header_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(header_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(header_, 0, 0);
    lv_obj_set_width(key_label_, LV_PCT(100));
    lv_obj_set_width(value_label_, LV_PCT(100));
    lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_size(bar_, plan.bar_px, 10);
    lv_obj_set_flex_grow(bar_, 1);
    return;
  }

  // Horizontal: the header row over a bar of the planned thickness, the pair centered in a tall card.
  lv_obj_set_flex_flow(header_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(header_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(header_, lv_bar_gauge_layout::kGapPx, 0);
  lv_obj_set_flex_align(root_,
                        lv_obj_get_content_height(root_) >= lv_bar_gauge_layout::kTallPx
                            ? LV_FLEX_ALIGN_CENTER
                            : LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_flex_grow(bar_, 0);
  lv_obj_set_size(bar_, LV_PCT(100), plan.bar_px);
  lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_RIGHT, 0);
  if (plan.form == Form::kHeaderShortKey) {
    lv_obj_set_width(key_label_, plan.key_w);
    lv_obj_set_width(value_label_, LV_SIZE_CONTENT);
  } else if (plan.form == Form::kValueOnly) {
    lv_obj_set_width(value_label_, LV_PCT(100));
  } else {
    lv_obj_set_width(key_label_, LV_SIZE_CONTENT);
    lv_obj_set_width(value_label_, LV_SIZE_CONTENT);
  }
}

void LVBarGauge::set_unit(const char *unit) {
  unit_[0] = '\0';
  if (unit != nullptr) {
    cstr_copy(unit_, sizeof(unit_), unit);
  }
}

void LVBarGauge::set_value(double value) {
  char buffer[kValueTextMax];
  const bool formatted = lv_key_value::format_double(value, decimals_, buffer, sizeof(buffer)) != 0;
  if (formatted) {
    lv_key_value::append_unit(buffer, sizeof(buffer), unit_);
    show_value_text(buffer);
  }

  lv_bar_set_value(bar_, lv_bar_gauge::to_bar_value(value, min_value_, max_value_), LV_ANIM_OFF);

  repaint_band(value);
}

void LVBarGauge::show_value_text(const char *text) {
  if (std::strcmp(value_text_, text) != 0) {
    cstr_copy(value_text_, sizeof(value_text_), text);
    lv_label_set_text_static(value_label_, value_text_);
    update_layout();  // the value's width decides the form
  }
}

void LVBarGauge::clear() {
  show_value_text("--");
  lv_bar_set_value(bar_, 0, LV_ANIM_OFF);
}

// ============================================================================
// Thresholds
// ============================================================================

void LVBarGauge::set_thresholds(double warn_below, double danger_below) {
  has_band_ = true;
  high_is_bad_ = false;
  warn_below_ = warn_below;
  danger_below_ = danger_below;
  last_band_ = -1;  // force the next set_value() to repaint
}

void LVBarGauge::set_thresholds_high_is_bad(double warn_above, double danger_above) {
  has_band_ = true;
  high_is_bad_ = true;
  warn_above_ = warn_above;
  danger_above_ = danger_above;
  last_band_ = -1;  // force the next set_value() to repaint
}

void LVBarGauge::repaint_band(double value) {
  if (!has_band_) {
    return;
  }

  const lv_bar_gauge::ThresholdBand band =
      high_is_bad_ ? lv_bar_gauge::band_for_value_high_is_bad(value, warn_above_, danger_above_)
                   : lv_bar_gauge::band_for_value(value, warn_below_, danger_below_);

  const int band_index = static_cast<int>(band);
  if (band_index == last_band_) {
    return;
  }
  last_band_ = band_index;

  // Remove the old style and add the new one. This pattern ensures exactly
  // one of the three styles is attached at any time.
  lv_obj_remove_style(bar_, current_band_style_, LV_PART_INDICATOR);

  lv_style_t *new_style = &lv_theme_canary::accent_fill_style();
  if (band == lv_bar_gauge::ThresholdBand::kWarning) {
    new_style = &lv_theme_canary::warning_fill_style();
  } else if (band == lv_bar_gauge::ThresholdBand::kDanger) {
    new_style = &lv_theme_canary::danger_fill_style();
  }

  lv_obj_add_style(bar_, new_style, LV_PART_INDICATOR);
  current_band_style_ = new_style;
}

lv_obj_t *LVBarGauge::object() const {
  return root_;
}
