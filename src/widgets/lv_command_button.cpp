#include "lv_command_button.h"

#include "lv_click_guard.h"
#include "lv_theme_canary.h"

LVCommandButton::LVCommandButton(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb,
                                 void *click_user_data) {
  create(parent, key, click_cb, click_user_data);
}

LVCommandButton::~LVCommandButton() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);

    root_ = nullptr;
    key_label_ = nullptr;
  }
}

void LVCommandButton::create(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb,
                             void *click_user_data) {
  // ------------------------------------------------------------------------
  // Root: the same raised card every widget uses, made tappable -- see
  // this class's own header comment for why this is the one deliberate
  // exception to every other widget removing clickability.
  // ------------------------------------------------------------------------

  root_ = lv_obj_create(parent);

  lv_obj_remove_style_all(root_);

  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);

  lv_obj_add_style(root_, &lv_theme_canary::accent_dark_fill_style(), LV_STATE_CHECKED);

  lv_obj_add_flag(root_, LV_OBJ_FLAG_CLICKABLE);

  // Records where each press began, so the owner's click handler can refuse a click that is
  // really the end of a swipe or of a touch that only woke a dark screen (lv_click_guard.h).
  lv_click_guard_attach(root_);

  if (click_cb != nullptr) {
    lv_obj_add_event_cb(root_, click_cb, LV_EVENT_CLICKED, click_user_data);
  }

  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);

  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  lv_obj_set_size(root_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);

  // ------------------------------------------------------------------------
  // Label -- the entry key (this widget's face-up label, per Elastic's
  // Command widget), centered like LVMatchTime's countdown rather than
  // paired with a separate value the way LVKeyValue's rows are: the
  // whole card IS the one value here (tap it or don't), so there's no
  // second piece of text to lay out beside it.
  // ------------------------------------------------------------------------

  key_label_ = lv_label_create(root_);

  lv_label_set_text(key_label_, key != nullptr ? key : "");

  lv_obj_add_style(key_label_, &lv_theme_canary::value_style(), 0);

  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

void LVCommandButton::on_size_changed(lv_event_t *event) {
  static_cast<LVCommandButton *>(lv_event_get_user_data(event))->update_layout();
}

void LVCommandButton::update_layout() {
  const int32_t cw = lv_obj_get_content_width(root_);
  const int32_t ch = lv_obj_get_content_height(root_);
  if (cw <= 0 || ch <= 0 || (cw == laid_out_w_ && ch == laid_out_h_)) {
    return;
  }
  laid_out_w_ = cw;
  laid_out_h_ = ch;

  const lv_font_t *const fonts[] = {lv_theme_canary::font_prominent(),
                                    lv_theme_canary::font_normal(), lv_theme_canary::font_small(),
                                    &lv_font_montserrat_14};
  bool fits = false;
  font_ =
      lv_text_fit::largest_fitting(lv_label_get_text(key_label_), cw, ch, fonts, 4, true, &fits);
  lv_obj_set_style_text_font(key_label_, font_, 0);
  lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_width(key_label_, cw);
  if (fits) {
    lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(key_label_, LV_SIZE_CONTENT);
  } else {
    // Nothing fits even in the smallest font: as many lines as the card holds, then "...".
    lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);
    const int32_t line = lv_font_get_line_height(font_);
    lv_obj_set_height(key_label_, (ch / line > 0 ? ch / line : 1) * line);
  }
}

// ============================================================================
// Running state
// ============================================================================

void LVCommandButton::set_running(bool running) {
  if (has_running_ && running_ == running) {
    return;
  }

  running_ = running;
  has_running_ = true;

  // State-based styling: the accent_dark_fill_style() is attached with
  // LV_STATE_CHECKED selector in create(), so add/remove state to toggle
  // between the running (checked) and resting (unchecked) backgrounds.
  if (running_) {
    lv_obj_add_state(root_, LV_STATE_CHECKED);
  } else {
    lv_obj_remove_state(root_, LV_STATE_CHECKED);
  }
}

lv_obj_t *LVCommandButton::object() const {
  return root_;
}
