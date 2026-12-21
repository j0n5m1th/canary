#include "lv_match_time.h"
#include "cstr_copy.h"

#include <cstdio>
#include <cstring>

#include "lv_match_time_format.h"
#include "lv_theme_canary.h"

LVMatchTime::LVMatchTime(lv_obj_t *parent, const char *key) {
  create(parent, key);
}

LVMatchTime::~LVMatchTime() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);

    root_ = nullptr;
    key_label_ = nullptr;
    value_label_ = nullptr;
  }
}

void LVMatchTime::create(lv_obj_t *parent, const char *key) {
  // ------------------------------------------------------------------------
  // Root: a raised card, not a plain transparent row -- see card_style().
  // ------------------------------------------------------------------------

  root_ = lv_obj_create(parent);

  lv_obj_remove_style_all(root_);

  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);

  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);

  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_set_size(root_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);

  key_label_ = lv_label_create(root_);

  lv_label_set_text(key_label_, key != nullptr ? key : "");

  lv_obj_add_style(key_label_, &lv_theme_canary::key_style(), 0);

  // ------------------------------------------------------------------------
  // Countdown -- large font (lv_conf.h enables MONTSERRAT_28 "for
  // headings"; this is this project's first user of it) so it's
  // readable as the prominent value on the page, not just another row.
  // ------------------------------------------------------------------------

  value_label_ = lv_label_create(root_);

  lv_obj_set_style_text_font(value_label_, &lv_font_montserrat_28, 0);

  cstr_copy(value_text_, sizeof(value_text_), "--:--");
  lv_label_set_text_static(value_label_, value_text_);

  lv_obj_add_style(value_label_, &lv_theme_canary::value_style(), 0);

  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

void LVMatchTime::on_size_changed(lv_event_t *event) {
  static_cast<LVMatchTime *>(lv_event_get_user_data(event))->update_layout();
}

void LVMatchTime::update_layout() {
  const int32_t cw = lv_obj_get_content_width(root_);
  const int32_t ch = lv_obj_get_content_height(root_);
  if (cw <= 0 || ch <= 0 || (cw == laid_out_w_ && ch == laid_out_h_)) {
    return;
  }
  laid_out_w_ = cw;
  laid_out_h_ = ch;

  const lv_font_t *const fonts[] = {&lv_font_montserrat_28, lv_theme_canary::font_prominent(),
                                    lv_theme_canary::font_small(), &lv_font_montserrat_14};
  // The reading to fit: at least "0:00" wide so the font does not change as the time counts down, and the
  // actual text when that is longer (a clock left at 17:05, or a long match).
  char widest[sizeof(value_text_)];
  std::snprintf(widest, sizeof(widest), "%s", std::strlen(value_text_) > 4 ? value_text_ : "0:00");
  const char *kWidest = widest;
  const lv_font_t *key_font = lv_theme_canary::font_normal();
  lv_point_t key_size;
  lv_text_get_size(&key_size, lv_label_get_text(key_label_), key_font, 0, 0, LV_COORD_MAX,
                   LV_TEXT_FLAG_NONE);
  const int32_t key_h = lv_font_get_line_height(key_font) + 2;

  // Keep the key only if the clock still gets a good size beside it (24 pt or more), and the key fits.
  bool fits = false;
  const lv_font_t *with_key =
      lv_text_fit::largest_fitting(kWidest, cw, ch - key_h, fonts, 4, false, &fits);
  const bool key_fits = fits && key_size.x <= cw &&
                        lv_font_get_line_height(with_key) >= lv_font_get_line_height(fonts[1]);
  const lv_font_t *font =
      key_fits ? with_key : lv_text_fit::largest_fitting(kWidest, cw, ch, fonts, 4, false);
  if (key_fits) {
    lv_obj_remove_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_set_style_text_font(value_label_, font, 0);
}

// ============================================================================
// Value
// ============================================================================

void LVMatchTime::set_seconds_remaining(double seconds_remaining) {
  char buffer[kValueTextMax];
  const bool changed =
      lv_match_time::format_seconds(seconds_remaining, buffer, sizeof(buffer)) != 0 &&
      std::strcmp(value_text_, buffer) != 0;

  if (changed) {
    cstr_copy(value_text_, sizeof(value_text_), buffer);
    lv_label_set_text_static(value_label_, value_text_);
    if (std::strlen(value_text_) > 4 || laid_out_len_ > 4) {
      laid_out_w_ = 0;  // the reading changed length: refit its font
      update_layout();
    }
    laid_out_len_ = static_cast<int32_t>(std::strlen(value_text_));
  }

  const lv_match_time::ThresholdBand band = lv_match_time::band_for_seconds(seconds_remaining);
  const int band_index = static_cast<int>(band);
  if (band_index == last_band_) {
    return;
  }
  last_band_ = band_index;

  // Remove both candidate overlays first (removing one that isn't
  // attached is a harmless no-op) so hovering between bands doesn't
  // keep accumulating attached styles over time -- same pattern as
  // LVKeyValue::set_value(bool).
  lv_obj_remove_style(value_label_, &lv_theme_canary::value_warning_style(), 0);

  lv_obj_remove_style(value_label_, &lv_theme_canary::value_false_style(), 0);

  if (band == lv_match_time::ThresholdBand::kWarning) {
    lv_obj_add_style(value_label_, &lv_theme_canary::value_warning_style(), 0);
  } else if (band == lv_match_time::ThresholdBand::kCritical) {
    // Reuses the existing danger overlay (LVKeyValue's boolean
    // "false" color) rather than introducing a fourth text style --
    // danger() is exactly this widget's "critical" semantic too.
    lv_obj_add_style(value_label_, &lv_theme_canary::value_false_style(), 0);
  }
}

lv_obj_t *LVMatchTime::object() const {
  return root_;
}
