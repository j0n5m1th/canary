#pragma once

#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_led_row_layout.h"
#include "widgets/lv_theme_canary.h"

// Makes a "key + LED" card (LVBooleanBox, LVColorView) follow its own size, so a custom page can give
// it any footprint:
//   kRow      key left, LED in a fixed slot at the right edge (the standard look; the key ends in
//             "..." when it is too long)
//   kLedOnly  the card is too narrow for a readable key: the LED alone, centered
//   kStacked  a tall card: the key centered above a larger LED
// The decision is pure (plan_led_row, host-tested by test_lv_key_value_layout); the adapter applies
// it whenever the card is resized.

namespace lv_led_row {

class Adapter {
public:
  // Call once the card's children exist. `slot` is the fixed-width box holding `led`.
  void attach(lv_obj_t *root, lv_obj_t *key, lv_obj_t *slot, lv_obj_t *led) {
    root_ = root;
    key_ = key;
    slot_ = slot;
    led_ = led;
    lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_ = nullptr;
  lv_obj_t *slot_ = nullptr;
  lv_obj_t *led_ = nullptr;
  Plan plan_{};
  bool has_plan_ = false;

  static void on_size_changed(lv_event_t *event) {
    static_cast<Adapter *>(lv_event_get_user_data(event))->update();
  }

  void update() {
    const int32_t cw = lv_obj_get_content_width(root_);
    const int32_t ch = lv_obj_get_content_height(root_);
    if (cw <= 0 || ch <= 0) {
      return;
    }
    lv_point_t key_size;
    lv_text_get_size(&key_size, lv_label_get_text(key_), lv_theme_canary::font_normal(), 0, 0,
                     LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    const Plan plan = plan_led_row(cw, ch, key_size.x);
    if (has_plan_ && plan == plan_) {
      return;
    }
    plan_ = plan;
    has_plan_ = true;
    apply(plan);
  }

  void apply(const Plan &plan) {
    lv_obj_set_size(led_, plan.led_px, plan.led_px);
    if (plan.form == Form::kStacked) {
      lv_obj_remove_flag(key_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_row(root_, 4, 0);
      lv_obj_set_flex_grow(key_, 0);
      lv_obj_set_width(key_, LV_PCT(100));
      lv_obj_set_style_text_align(key_, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_size(slot_, LV_PCT(100), plan.led_px);
      return;
    }
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(root_, kGapPx, 0);
    lv_obj_set_style_text_align(key_, LV_TEXT_ALIGN_LEFT, 0);
    if (plan.form == Form::kLedOnly) {
      lv_obj_add_flag(key_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_size(slot_, LV_PCT(100), LV_PCT(100));
    } else {
      lv_obj_remove_flag(key_, LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_flex_grow(key_, 1);
      lv_obj_set_size(slot_, kSlotPx, LV_PCT(100));
    }
  }
};

}  // namespace lv_led_row
