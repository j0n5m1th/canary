#include "widgets/lv_canivore_status.h"

#include <cstdio>

#include "widgets/lv_can_status_format.h"
#include "widgets/lv_theme_canary.h"

namespace {

// Shown in place of the utilization while the bus's error counters are rising, in the danger color. Text,
// not just a colored block, so the fault reads without relying on color (the CAN card does the same).
constexpr char kFaultText[] = "ERR";
constexpr char kUnknownText[] = "--";

bool status_equal(const canivore_status_t &a, const canivore_status_t &b) {
  return a.health == b.health && a.utilization_known == b.utilization_known &&
         a.utilization_hundredths_percent == b.utilization_hundredths_percent &&
         a.fps_known == b.fps_known && a.frames_per_second == b.frames_per_second;
}

void set_hidden(lv_obj_t *obj, bool hidden) {
  if (hidden) {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }
}

bool in_use(const canivore_status_t &s) {
  return s.health == CAN_BUS_HEALTHY && s.utilization_known && s.utilization_hundredths_percent > 0;
}

}  // namespace

LVCanivoreStatus::LVCanivoreStatus(lv_obj_t *parent, const char *name,
                                   canivore_status_provider_t provider)
    : provider_(provider) {
  std::snprintf(name_, sizeof(name_), "%s", name != nullptr ? name : "");
  create(parent);
  poll();
}

LVCanivoreStatus::~LVCanivoreStatus() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);
  }
}

void LVCanivoreStatus::create(lv_obj_t *parent) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(root_, 1, 0);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

  title_label_ = lv_label_create(root_);
  lv_label_set_text(title_label_, name_[0] != '\0' ? name_ : "CANivore");
  lv_obj_add_style(title_label_, &lv_theme_canary::key_style(), 0);
  lv_obj_set_width(title_label_, LV_PCT(100));
  lv_obj_set_style_text_align(title_label_, LV_TEXT_ALIGN_CENTER, 0);
  // One line, ending in "..." when a page author's long name does not fit the card.
  lv_label_set_long_mode(title_label_, LV_LABEL_LONG_MODE_DOTS);

  value_label_ = lv_label_create(root_);
  std::snprintf(value_text_, sizeof(value_text_), "%s", kUnknownText);
  lv_label_set_text_static(value_label_, value_text_);
  lv_obj_set_width(value_label_, LV_PCT(100));
  lv_obj_set_style_text_align(value_label_, LV_TEXT_ALIGN_CENTER, 0);
  // A reading that ever outgrows the card is cut off, never split across two lines.
  lv_label_set_long_mode(value_label_, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_add_style(value_label_, &lv_theme_canary::value_style(), 0);
  lv_obj_set_style_text_color(value_label_, lv_theme_canary::pending(), 0);

  status_label_ = lv_label_create(root_);
  std::snprintf(status_text_, sizeof(status_text_), "%s", kUnknownText);
  lv_label_set_text_static(status_label_, status_text_);
  lv_obj_set_width(status_label_, LV_PCT(100));
  lv_obj_set_style_text_align(status_label_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_long_mode(status_label_, LV_LABEL_LONG_MODE_CLIP);
  lv_obj_add_style(status_label_, &lv_theme_canary::key_style(), 0);
  lv_obj_add_style(status_label_, &lv_theme_canary::text_secondary_style(), 0);

  // Until the page manager gives the card its cell: the text form.
  apply_plan(lv_canivore::Plan{});
  // The page manager sizes a widget after building it, and resizes it (without rebuilding) when the
  // display rotates; follow the card's size.
  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

void LVCanivoreStatus::on_size_changed(lv_event_t *event) {
  static_cast<LVCanivoreStatus *>(lv_event_get_user_data(event))->update_layout_for_size();
}

void LVCanivoreStatus::update_layout_for_size() {
  const lv_canivore::Plan plan =
      lv_canivore::plan_layout(lv_obj_get_width(root_), lv_obj_get_height(root_));
  if (has_plan_ && plan == plan_) {
    return;
  }
  apply_plan(plan);
}

void LVCanivoreStatus::apply_plan(const lv_canivore::Plan &plan) {
  plan_ = plan;
  has_plan_ = true;

  const bool led = plan.form == lv_canivore::Form::kLed;
  if (led) {
    if (led_ == nullptr) {
      led_ = lv_obj_create(root_);
      lv_obj_remove_style_all(led_);
      lv_obj_remove_flag(led_, LV_OBJ_FLAG_SCROLLABLE);
      lv_obj_set_style_radius(led_, kLedRadiusPx, 0);
    }
    lv_obj_remove_flag(led_, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_size(led_, plan.led_px, plan.led_px);
    apply_led_style();
  } else if (led_ != nullptr) {
    lv_obj_add_flag(led_, LV_OBJ_FLAG_HIDDEN);
  }

  const bool show_title = !led && plan.title;
  const bool show_value = !led;
  const bool show_status = !led && plan.status;
  const lv_font_t *small = lv_theme_canary::font_small();
  const lv_font_t *title_font = plan.compact ? small : lv_theme_canary::font_normal();
  const lv_font_t *value_font = plan.compact ? small : lv_theme_canary::font_prominent();
  lv_obj_set_style_text_font(title_label_, title_font, 0);
  lv_obj_set_height(title_label_, lv_font_get_line_height(title_font));
  lv_obj_set_style_text_font(value_label_, value_font, 0);
  lv_obj_set_style_text_font(status_label_, small, 0);
  lv_obj_set_height(status_label_, lv_font_get_line_height(small));
  set_hidden(title_label_, !show_title);
  set_hidden(value_label_, !show_value);
  set_hidden(status_label_, !show_status);
}

// Theme styles only: the accent fill while the bus carries traffic, the danger fill while it is unhealthy,
// the divider gray for an idle bus or one not known yet.
void LVCanivoreStatus::apply_led_style() {
  if (led_ == nullptr) {
    return;
  }
  lv_obj_remove_style(led_, &lv_theme_canary::accent_fill_style(), 0);
  lv_obj_remove_style(led_, &lv_theme_canary::danger_fill_style(), 0);
  lv_obj_remove_style(led_, &lv_theme_canary::divider_fill_style(), 0);
  if (in_use(status_)) {
    lv_obj_add_style(led_, &lv_theme_canary::accent_fill_style(), 0);
  } else if (status_.health == CAN_BUS_UNHEALTHY) {
    lv_obj_add_style(led_, &lv_theme_canary::danger_fill_style(), 0);
  } else {
    lv_obj_add_style(led_, &lv_theme_canary::divider_fill_style(), 0);
  }
}

void LVCanivoreStatus::poll() {
  if (!rate_limiter_.ready(lv_tick_get())) {
    return;
  }
  canivore_status_t status{};
  if (provider_ == nullptr || !provider_(name_, &status)) {
    status = {};
  }
  if (status_equal(status, status_)) {
    return;
  }
  status_ = status;
  apply_status();
}

void LVCanivoreStatus::apply_status() {
  // The reading. A local color beats any style, so clear the last choice before making the next.
  lv_obj_remove_local_style_prop(value_label_, LV_STYLE_TEXT_COLOR, 0);
  lv_obj_remove_style(value_label_, &lv_theme_canary::value_true_style(), 0);
  if (status_.health == CAN_BUS_UNHEALTHY) {
    std::snprintf(value_text_, sizeof(value_text_), "%s", kFaultText);
    lv_obj_set_style_text_color(value_label_, lv_theme_canary::danger(), 0);
  } else {
    if (status_.health == CAN_BUS_HEALTHY && status_.utilization_known) {
      lv_can_status::format_utilization(status_.utilization_hundredths_percent, value_text_,
                                        sizeof(value_text_));
    } else {
      std::snprintf(value_text_, sizeof(value_text_), "%s", kUnknownText);
    }
    if (in_use(status_)) {
      lv_obj_add_style(value_label_, &lv_theme_canary::value_true_style(), 0);  // green
    } else {
      lv_obj_set_style_text_color(value_label_, lv_theme_canary::pending(), 0);  // gray
    }
  }
  lv_label_set_text_static(value_label_, value_text_);

  if (status_.fps_known) {
    std::snprintf(status_text_, sizeof(status_text_), "%u fps",
                  static_cast<unsigned>(status_.frames_per_second));
  } else {
    std::snprintf(status_text_, sizeof(status_text_), "%s", kUnknownText);
  }
  lv_label_set_text_static(status_label_, status_text_);

  apply_led_style();
}

lv_obj_t *LVCanivoreStatus::object() const {
  return root_;
}
