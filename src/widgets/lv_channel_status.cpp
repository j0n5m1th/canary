#include "widgets/lv_channel_status.h"

#include <cstring>

#include "widgets/lv_theme_canary.h"

namespace {

constexpr char kOkText[] = "OK";
constexpr char kFaultText[] = "FAULT";
constexpr char kUnknownText[] = "--";

}  // namespace

LVChannelStatus::LVChannelStatus(lv_obj_t *parent, const char *title,
                                 channel_status_provider_t provider)
    : provider_(provider) {
  create(parent, title);
  poll();
}

LVChannelStatus::~LVChannelStatus() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);
  }
}

void LVChannelStatus::create(lv_obj_t *parent, const char *title) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(root_, lv_channel_status::kHeaderGapPx, 0);

  header_ = lv_obj_create(root_);
  lv_obj_remove_style_all(header_);
  lv_obj_set_width(header_, LV_PCT(100));
  lv_obj_set_height(header_, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(header_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(header_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  title_label_ = lv_label_create(header_);
  lv_label_set_text(title_label_, title != nullptr ? title : "");
  lv_obj_add_style(title_label_, &lv_theme_canary::key_style(), 0);
  lv_label_set_long_mode(title_label_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_set_flex_grow(title_label_, 1);

  fault_label_ = lv_label_create(header_);
  lv_label_set_text_static(fault_label_, kUnknownText);
  lv_obj_add_style(fault_label_, &lv_theme_canary::value_style(), 0);
  lv_obj_set_style_text_color(fault_label_, lv_theme_canary::pending(), 0);
  lv_label_set_long_mode(fault_label_, LV_LABEL_LONG_MODE_CLIP);

  leds_box_ = lv_obj_create(root_);
  lv_obj_remove_style_all(leds_box_);
  lv_obj_set_width(leds_box_, LV_PCT(100));
  lv_obj_set_flex_grow(leds_box_, 1);
  lv_obj_remove_flag(leds_box_, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(leds_box_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(leds_box_, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  for (size_t i = 0; i < CHANNEL_STATUS_MAX; ++i) {
    lv_obj_t *led = lv_obj_create(leds_box_);
    lv_obj_remove_style_all(led);
    lv_obj_remove_flag(led, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(led, 3, 0);
    lv_obj_add_style(led, &lv_theme_canary::divider_fill_style(), 0);
    lv_obj_add_flag(led, LV_OBJ_FLAG_HIDDEN);
    leds_[i] = led;
  }

  apply_plan(lv_channel_status::Plan{});
  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

void LVChannelStatus::on_size_changed(lv_event_t *event) {
  static_cast<LVChannelStatus *>(lv_event_get_user_data(event))->update_layout_for_size();
}

void LVChannelStatus::update_layout_for_size() {
  const size_t count = has_previous_ ? previous_.count : CHANNEL_STATUS_MAX;
  const lv_channel_status::Plan plan =
      lv_channel_status::plan_layout(lv_obj_get_width(root_), lv_obj_get_height(root_), count);
  if (has_plan_ && plan == plan_) {
    return;
  }
  apply_plan(plan);
}

void LVChannelStatus::apply_plan(const lv_channel_status::Plan &plan) {
  plan_ = plan;
  has_plan_ = true;
  const lv_font_t *font =
      plan.header_small ? lv_theme_canary::font_small() : lv_theme_canary::font_normal();
  lv_obj_set_style_text_font(title_label_, font, 0);
  lv_obj_set_style_text_font(fault_label_, font, 0);
  if (plan.header) {
    lv_obj_remove_flag(header_, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(header_, LV_OBJ_FLAG_HIDDEN);
  }
  for (size_t i = 0; i < CHANNEL_STATUS_MAX; ++i) {
    lv_obj_set_size(leds_[i], plan.led_px, plan.led_px);
  }
}

void LVChannelStatus::update_fault(uint8_t fault) {
  // Text as well as color, so a fault reads without relying on it.
  const char *text = fault == CHANNEL_FAULT_PRESENT ? kFaultText
                     : fault == CHANNEL_FAULT_NONE  ? kOkText
                                                    : kUnknownText;
  lv_label_set_text_static(fault_label_, text);
  if (fault == CHANNEL_FAULT_NOT_REPORTED) {
    lv_obj_add_flag(fault_label_, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_remove_flag(fault_label_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_style(fault_label_, &lv_theme_canary::value_true_style(), 0);
  // A local color beats any style, so drop the last one before choosing again.
  lv_obj_remove_local_style_prop(fault_label_, LV_STYLE_TEXT_COLOR, 0);
  if (fault == CHANNEL_FAULT_NONE) {
    lv_obj_add_style(fault_label_, &lv_theme_canary::value_true_style(), 0);
  } else {
    lv_obj_set_style_text_color(
        fault_label_,
        fault == CHANNEL_FAULT_PRESENT ? lv_theme_canary::danger() : lv_theme_canary::pending(), 0);
  }
}

// The CAN card's colors where the data allows: green for a channel in use, gray for one that is idle or not
// read yet. Never red: the Systemcore reports faults per group, not per channel, so which channel faulted is
// unknown and a fault shows only in the header word (update_fault()).
void LVChannelStatus::update_led(size_t index, uint8_t state) {
  lv_obj_t *led = leds_[index];
  lv_obj_remove_style(led, &lv_theme_canary::accent_fill_style(), 0);
  lv_obj_remove_style(led, &lv_theme_canary::divider_fill_style(), 0);
  lv_obj_add_style(led,
                   state == CHANNEL_ACTIVE ? &lv_theme_canary::accent_fill_style()
                                           : &lv_theme_canary::divider_fill_style(),
                   0);
}

void LVChannelStatus::poll() {
  if (!rate_limiter_.ready(lv_tick_get())) {
    return;
  }
  channel_status_t status{};
  if (provider_ == nullptr || !provider_(&status)) {
    status = {};
  }
  apply_status(status);
}

void LVChannelStatus::apply_status(const channel_status_t &raw) {
  channel_status_t status = raw;
  if (status.count > CHANNEL_STATUS_MAX) {
    status.count = CHANNEL_STATUS_MAX;
  }
  if (has_previous_ && std::memcmp(&status, &previous_, sizeof(status)) == 0) {
    return;
  }
  const bool count_changed = !has_previous_ || status.count != previous_.count;
  if (!has_previous_ || status.fault != previous_.fault) {
    update_fault(status.fault);
  }
  for (size_t i = 0; i < CHANNEL_STATUS_MAX; ++i) {
    if (i >= status.count) {
      lv_obj_add_flag(leds_[i], LV_OBJ_FLAG_HIDDEN);
      continue;
    }
    lv_obj_remove_flag(leds_[i], LV_OBJ_FLAG_HIDDEN);
    if (!has_previous_ || i >= previous_.count || status.state[i] != previous_.state[i]) {
      update_led(i, status.state[i]);
    }
  }
  previous_ = status;
  has_previous_ = true;
  if (count_changed) {
    update_layout_for_size();
  }
}

lv_obj_t *LVChannelStatus::object() const {
  return root_;
}
