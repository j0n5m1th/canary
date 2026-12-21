#include "lv_toggle_switch.h"

#include "lv_click_guard.h"
#include "lv_theme_canary.h"

LVToggleSwitch::LVToggleSwitch(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb,
                               void *click_user_data) {
  create(parent, key, click_cb, click_user_data);
}

LVToggleSwitch::~LVToggleSwitch() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);

    root_ = nullptr;
    key_label_ = nullptr;
    switch_ = nullptr;
  }
}

// ============================================================================
// Create widget
// ============================================================================

void LVToggleSwitch::create(lv_obj_t *parent, const char *key, lv_event_cb_t click_cb,
                            void *click_user_data) {
  // Root: the raised card, made tappable (the same deliberate exception to every
  // readout removing clickability as LVCommandButton).
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);
  lv_obj_add_flag(root_, LV_OBJ_FLAG_CLICKABLE);

  // Records where each press began, so the owner's click handler can refuse a click that is
  // really the end of a swipe or of a touch that only woke a dark screen (lv_click_guard.h).
  lv_click_guard_attach(root_);
  if (click_cb != nullptr) {
    lv_obj_add_event_cb(root_, click_cb, LV_EVENT_CLICKED, click_user_data);
  }

  lv_obj_set_size(root_, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(root_, lv_toggle_switch_layout::kGapPx, 0);

  key_label_ = lv_label_create(root_);
  lv_label_set_text(key_label_, key != nullptr ? key : "");
  lv_obj_add_style(key_label_, &lv_theme_canary::key_style(), 0);
  lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);

  // The switch is a picture: the card takes the touch. Every part is a shared theme style
  // (the track, the accent fill when on, the thumb), so an accent change reaches it.
  switch_ = lv_switch_create(root_);
  lv_obj_remove_style_all(switch_);
  lv_obj_remove_flag(switch_, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_style(switch_, &lv_theme_canary::bar_track_style(), LV_PART_MAIN);
  lv_obj_add_style(switch_, &lv_theme_canary::accent_fill_style(),
                   LV_PART_INDICATOR | LV_STATE_CHECKED);
  lv_obj_add_style(switch_, &lv_theme_canary::knob_style(), LV_PART_KNOB);
  lv_obj_set_style_radius(switch_, LV_RADIUS_CIRCLE, LV_PART_MAIN);
  lv_obj_set_style_radius(switch_, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
  lv_obj_set_style_radius(switch_, LV_RADIUS_CIRCLE, LV_PART_KNOB);
  lv_obj_set_style_pad_all(switch_, -2,
                           LV_PART_KNOB);       // the thumb sits 2 px inside the track's ends
  lv_obj_set_style_opa(switch_, LV_OPA_40, 0);  // not known yet: dimmed (set_state() lifts it)

  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

// ============================================================================
// Adaptive layout
// ============================================================================

void LVToggleSwitch::on_size_changed(lv_event_t *event) {
  static_cast<LVToggleSwitch *>(lv_event_get_user_data(event))->update_layout();
}

void LVToggleSwitch::update_layout() {
  const int32_t cw = lv_obj_get_content_width(root_);
  const int32_t ch = lv_obj_get_content_height(root_);
  if (cw <= 0 || ch <= 0) {
    return;
  }

  lv_point_t key_size;
  lv_text_get_size(&key_size, lv_label_get_text(key_label_), lv_theme_canary::font_normal(), 0, 0,
                   LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  const lv_toggle_switch_layout::Plan plan = lv_toggle_switch_layout::plan(
      cw, ch, key_size.x, lv_font_get_line_height(lv_theme_canary::font_normal()));
  if (has_plan_ && plan == plan_) {
    return;
  }
  plan_ = plan;
  has_plan_ = true;
  apply_layout(plan);
}

void LVToggleSwitch::apply_layout(const lv_toggle_switch_layout::Plan &plan) {
  using lv_toggle_switch_layout::Form;

  lv_obj_set_style_text_font(key_label_, lv_theme_canary::font_normal(), 0);
  // One line: a key that does not fit ends in "..." (DOTS) instead of wrapping onto a second line.
  lv_obj_set_height(key_label_, lv_font_get_line_height(lv_theme_canary::font_normal()));
  lv_obj_set_size(switch_, plan.switch_w, plan.switch_h);

  if (plan.form == Form::kSwitchOnly) {
    lv_obj_add_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return;
  }

  lv_obj_remove_flag(key_label_, LV_OBJ_FLAG_HIDDEN);
  if (plan.form == Form::kStacked) {
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(root_, lv_toggle_switch_layout::kGapPx, 0);
    lv_obj_set_width(key_label_, LV_PCT(100));
    lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_CENTER, 0);
    return;
  }

  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_text_align(key_label_, LV_TEXT_ALIGN_LEFT, 0);
  lv_obj_set_width(key_label_, plan.form == Form::kShortKey ? plan.key_w : LV_SIZE_CONTENT);
}

void LVToggleSwitch::set_state(bool known, bool on) {
  if (has_state_ && known_ == known && on_ == on) {
    return;
  }
  known_ = known;
  on_ = on;
  has_state_ = true;

  if (known && on) {
    lv_obj_add_state(switch_, LV_STATE_CHECKED);
  } else {
    lv_obj_remove_state(switch_, LV_STATE_CHECKED);
  }
  lv_obj_set_style_opa(switch_, known ? LV_OPA_COVER : LV_OPA_40, 0);
}

lv_obj_t *LVToggleSwitch::object() const {
  return root_;
}
