#include "widgets/lv_exit_button.h"

#include "widgets/lv_click_guard.h"
#include "widgets/lv_theme_canary.h"

namespace theme = lv_theme_canary;

LVExitButton::LVExitButton(int32_t inset_px, void (*on_exit)(void *user), void *user)
    : on_exit_(on_exit), user_(user), created_ms_(lv_tick_get()) {
  button_ = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(button_);
  lv_obj_remove_flag(button_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(button_, kWidthPx, kHeightPx);
  lv_obj_align(button_, LV_ALIGN_TOP_RIGHT, -inset_px, inset_px);
  lv_obj_set_ext_click_area(button_, kTapMarginPx);
  lv_obj_set_style_bg_color(button_, theme::surface(), 0);
  lv_obj_set_style_bg_opa(button_, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(button_, theme::divider(), LV_STATE_PRESSED);
  lv_obj_set_style_radius(button_, 6, 0);
  lv_click_guard_attach(button_);
  lv_obj_add_event_cb(button_, on_clicked, LV_EVENT_CLICKED, this);
  lv_obj_add_event_cb(button_, on_deleted, LV_EVENT_DELETE, this);

  lv_obj_t *cross = lv_label_create(button_);
  lv_label_set_text(cross, LV_SYMBOL_CLOSE);
  lv_obj_set_style_text_font(cross, theme::font_prominent(), 0);
  lv_obj_set_style_text_color(cross, theme::text_primary(), 0);
  lv_obj_center(cross);
}

LVExitButton::~LVExitButton() {
  if (button_ != nullptr) {
    lv_obj_delete(button_);  // fires on_deleted, which clears button_
  }
  button_ = nullptr;
}

void LVExitButton::on_clicked(lv_event_t *e) {
  auto *self = static_cast<LVExitButton *>(lv_event_get_user_data(e));
  if (self == nullptr || !lv_click_guard_accept(e) ||
      lv_tick_elaps(self->created_ms_) < kSettleMs) {
    return;
  }
  if (self->on_exit_ != nullptr) {
    self->on_exit_(self->user_);  // may delete `self`
  }
}

void LVExitButton::on_deleted(lv_event_t *e) {
  auto *self = static_cast<LVExitButton *>(lv_event_get_user_data(e));
  if (self != nullptr && lv_event_get_target(e) == self->button_) {
    self->button_ = nullptr;
  }
}
