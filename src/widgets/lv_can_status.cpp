#include "widgets/lv_can_status.h"

#include <cstdio>
#include <cstring>

#include "widgets/lv_can_status_format.h"
#include "widgets/lv_theme_canary.h"

namespace {

// Shown in place of the utilization for a bus whose health is unhealthy, in the
// danger color. Text, not just a colored block, so the fault reads without
// relying on color; short enough to fit a bus's column in both orientations.
constexpr char kFaultText[] = "ERR";

bool bus_status_equal(const can_bus_status_t &a, const can_bus_status_t &b) {
  return a.health == b.health && a.utilization_known == b.utilization_known &&
         a.utilization_hundredths_percent == b.utilization_hundredths_percent &&
         a.can_fd_known == b.can_fd_known && a.can_fd == b.can_fd;
}

// One color language for both forms: red = unhealthy, green = healthy and carrying traffic, gray = not
// in use (healthy with none, or not known yet).
bool bus_in_use(const can_bus_status_t &bus) {
  return bus.health == CAN_BUS_HEALTHY && bus.utilization_known &&
         bus.utilization_hundredths_percent > 0;
}

}  // namespace

LVCanStatus::LVCanStatus(lv_obj_t *parent, const char *title, can_status_provider_t provider)
    : provider_(provider) {
  create(parent, title);
  poll();
}

LVCanStatus::~LVCanStatus() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);
  }
}

void LVCanStatus::create(lv_obj_t *parent, const char *title) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_add_style(root_, &lv_theme_canary::card_style(), 0);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(root_, 1, 0);

  lv_obj_t *header = lv_obj_create(root_);
  lv_obj_remove_style_all(header);
  lv_obj_set_width(header, LV_PCT(100));
  lv_obj_set_height(header, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(header, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

  title_label_ = lv_label_create(header);
  lv_label_set_text(title_label_, title != nullptr ? title : "CAN");
  lv_obj_add_style(title_label_, &lv_theme_canary::key_style(), 0);
  lv_obj_set_flex_grow(title_label_, 1);
  lv_obj_set_style_text_align(title_label_, LV_TEXT_ALIGN_CENTER, 0);
  // One line, ending in "..." when a page author's long label does not fit the card; its
  // height is fixed to the font's line in apply_plan().
  lv_label_set_long_mode(title_label_, LV_LABEL_LONG_MODE_DOTS);

  // body_ holds the two groups of five labels (the bus numbers, and their
  // readings). Wide, they are two rows, one above the other. Narrow, they are two
  // columns side by side, so each bus is one row. See apply_text_form().
  body_ = lv_obj_create(root_);
  lv_obj_remove_style_all(body_);
  lv_obj_set_width(body_, LV_PCT(100));
  lv_obj_set_height(body_, LV_SIZE_CONTENT);

  labels_box_ = lv_obj_create(body_);
  lv_obj_remove_style_all(labels_box_);
  lv_obj_set_height(labels_box_, LV_SIZE_CONTENT);

  values_box_ = lv_obj_create(body_);
  lv_obj_remove_style_all(values_box_);
  lv_obj_set_height(values_box_, LV_SIZE_CONTENT);

  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    lv_obj_t *bus_label = lv_label_create(labels_box_);
    bus_number_labels_[i] = bus_label;
    std::snprintf(bus_label_text_[i], sizeof(bus_label_text_[i]), "%zu ?", i);
    lv_label_set_text_static(bus_label, bus_label_text_[i]);
    lv_obj_add_style(bus_label, &lv_theme_canary::key_style(), 0);
    lv_obj_add_style(bus_label, &lv_theme_canary::text_secondary_style(),
                     0);  // pending() is this same gray

    bus_value_labels_[i] = lv_label_create(values_box_);
    lv_label_set_text_static(bus_value_labels_[i], "--");
    // A reading that ever outgrows its column is cut off, never split across two lines.
    lv_label_set_long_mode(bus_value_labels_[i], LV_LABEL_LONG_MODE_CLIP);
    lv_obj_add_style(bus_value_labels_[i], &lv_theme_canary::value_style(), 0);
    lv_obj_set_style_text_color(bus_value_labels_[i], lv_theme_canary::pending(), 0);
    std::snprintf(bus_text_[i], sizeof(bus_text_[i]), "--");
  }

  // Until the page manager gives the card its cell: the wide text form.
  apply_plan(lv_can_status::Plan{});
  // The page manager sizes a widget after building it, and resizes it (without
  // rebuilding) when the display rotates; follow the card's size.
  lv_obj_add_event_cb(root_, on_size_changed, LV_EVENT_SIZE_CHANGED, this);
}

void LVCanStatus::on_size_changed(lv_event_t *event) {
  static_cast<LVCanStatus *>(lv_event_get_user_data(event))->update_layout_for_size();
}

void LVCanStatus::update_layout_for_size() {
  const lv_can_status::Plan plan =
      lv_can_status::plan_layout(lv_obj_get_width(root_), lv_obj_get_height(root_));
  if (has_plan_ && plan == plan_) {
    return;
  }
  apply_plan(plan);
}

void LVCanStatus::apply_plan(const lv_can_status::Plan &plan) {
  plan_ = plan;
  has_plan_ = true;

  const bool leds = plan.form == lv_can_status::Form::kLeds;
  const lv_font_t *title_font =
      leds || plan.compact ? lv_theme_canary::font_small() : lv_theme_canary::font_normal();
  lv_obj_set_style_text_font(title_label_, title_font, 0);
  lv_obj_set_height(title_label_, lv_font_get_line_height(title_font));
  lv_obj_t *header = lv_obj_get_parent(title_label_);
  if (plan.title) {
    lv_obj_remove_flag(header, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(header, LV_OBJ_FLAG_HIDDEN);
  }

  if (leds) {
    apply_led_form(plan);
  } else {
    apply_text_form(plan);
  }
  if (has_previous_status_) {
    for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
      update_bus_led(i, previous_status_.buses[i]);
    }
  }
}

// kColumns (wide): the bus numbers in one row and their readings in a row
// beneath, each bus taking a fifth of the width, centered.
//
// kRows (tall; a fifth of the width is too little for "00.0%" at the readable
// size): one row per bus, the number on the left and the reading right-aligned on
// the right. Both columns use the same row height so every number sits level with
// its reading.
//
// Either form in the large fonts, or the compact (small font) tier when the card
// is too small for those: the plan says which.
void LVCanStatus::apply_text_form(const lv_can_status::Plan &plan) {
  const bool narrow = plan.form == lv_can_status::Form::kRows;
  if (leds_box_ != nullptr) {
    lv_obj_add_flag(leds_box_, LV_OBJ_FLAG_HIDDEN);
  }
  lv_obj_remove_flag(body_, LV_OBJ_FLAG_HIDDEN);

  lv_obj_set_flex_flow(body_, narrow ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(body_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  lv_obj_set_width(labels_box_, narrow ? LV_PCT(40) : LV_PCT(100));
  lv_obj_set_width(values_box_, narrow ? LV_PCT(60) : LV_PCT(100));
  const lv_flex_flow_t box_flow = narrow ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW;
  lv_obj_set_flex_flow(labels_box_, box_flow);
  lv_obj_set_flex_flow(values_box_, box_flow);
  lv_obj_set_flex_align(labels_box_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_flex_align(values_box_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  const lv_font_t *label_font =
      plan.compact ? lv_theme_canary::font_small() : lv_theme_canary::font_normal();
  const lv_font_t *value_font =
      plan.compact ? lv_theme_canary::font_small() : lv_theme_canary::font_prominent();
  const int32_t label_line = lv_font_get_line_height(label_font);
  const int32_t value_line = lv_font_get_line_height(value_font);
  const int32_t row_height =
      (value_line > label_line ? value_line : label_line) + lv_can_status::kRowGapPx;

  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    lv_obj_t *number = bus_number_labels_[i];
    lv_obj_t *value = bus_value_labels_[i];
    lv_obj_set_style_text_font(number, label_font, 0);
    lv_obj_set_style_text_font(value, value_font, 0);
    if (narrow) {
      lv_obj_set_size(number, LV_PCT(100), row_height);
      lv_obj_set_size(value, LV_PCT(100), row_height);
      // A label draws its text from the top of its box: center each line in the row.
      lv_obj_set_style_pad_top(number, (row_height - label_line) / 2, 0);
      lv_obj_set_style_pad_top(value, (row_height - value_line) / 2, 0);
      lv_obj_set_style_text_align(number, LV_TEXT_ALIGN_LEFT, 0);
      lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_RIGHT, 0);
    } else {
      lv_obj_set_size(number, LV_PCT(20), LV_SIZE_CONTENT);
      lv_obj_set_size(value, LV_PCT(20), LV_SIZE_CONTENT);
      lv_obj_set_style_pad_top(number, 0, 0);
      lv_obj_set_style_pad_top(value, 0, 0);
      lv_obj_set_style_text_align(number, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_style_text_align(value, LV_TEXT_ALIGN_CENTER, 0);
    }
  }
}

// Five squares in a line, each lit for its bus's health. Built the first time the
// LED form is needed, so a normal card that never shrinks that far never pays for them.
void LVCanStatus::ensure_leds() {
  if (leds_box_ != nullptr) {
    return;
  }
  leds_box_ = lv_obj_create(root_);
  lv_obj_remove_style_all(leds_box_);
  lv_obj_set_width(leds_box_, LV_PCT(100));
  lv_obj_set_flex_grow(leds_box_, 1);
  lv_obj_remove_flag(leds_box_, LV_OBJ_FLAG_SCROLLABLE);

  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    lv_obj_t *led = lv_obj_create(leds_box_);
    lv_obj_remove_style_all(led);
    lv_obj_remove_flag(led, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_radius(led, kLedRadiusPx, 0);
    leds_[i] = led;

    std::snprintf(led_text_[i], sizeof(led_text_[i]), "%zu", i);
    lv_obj_t *label = lv_label_create(led);
    led_labels_[i] = label;
    lv_label_set_text_static(label, led_text_[i]);
    lv_obj_center(label);
  }
}

void LVCanStatus::apply_led_form(const lv_can_status::Plan &plan) {
  ensure_leds();
  lv_obj_add_flag(body_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_flag(leds_box_, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_flex_flow(leds_box_, plan.leds_vertical ? LV_FLEX_FLOW_COLUMN : LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(leds_box_, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  // The bus number inside each LED, when the LED is big enough to hold it.
  const int32_t d = plan.led_px;
  const lv_font_t *font = nullptr;
  if (d >= kLedTextLargePx) {
    font = lv_theme_canary::font_prominent();
  } else if (d >= kLedTextMediumPx) {
    font = lv_theme_canary::font_normal();
  } else if (d >= kLedTextSmallPx) {
    font = lv_theme_canary::font_small();
  } else if (d >= kLedTextMinPx) {
    font = &lv_font_montserrat_14;
  }
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    lv_obj_set_size(leds_[i], d, d);
    if (font == nullptr) {
      lv_obj_add_flag(led_labels_[i], LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_remove_flag(led_labels_[i], LV_OBJ_FLAG_HIDDEN);
      lv_obj_set_style_text_font(led_labels_[i], font, 0);
      lv_obj_center(led_labels_[i]);
    }
  }
}

// Theme styles only: the accent fill for a healthy bus, the danger fill for an
// unhealthy one, the divider gray for a bus whose health is not known yet. The bus
// number stays in every LED.
void LVCanStatus::update_bus_led(size_t index, const can_bus_status_t &bus) {
  if (leds_box_ == nullptr) {
    return;
  }
  lv_obj_t *led = leds_[index];
  lv_obj_remove_style(led, &lv_theme_canary::accent_fill_style(), 0);
  lv_obj_remove_style(led, &lv_theme_canary::danger_fill_style(), 0);
  lv_obj_remove_style(led, &lv_theme_canary::divider_fill_style(), 0);

  lv_color_t text = lv_theme_canary::background();
  if (bus_in_use(bus)) {
    lv_obj_add_style(led, &lv_theme_canary::accent_fill_style(), 0);
  } else if (bus.health == CAN_BUS_UNHEALTHY) {
    lv_obj_add_style(led, &lv_theme_canary::danger_fill_style(), 0);
  } else {
    lv_obj_add_style(led, &lv_theme_canary::divider_fill_style(), 0);
    text = lv_theme_canary::pending();
  }
  lv_obj_set_style_text_color(led_labels_[index], text, 0);
}

void LVCanStatus::poll() {
  if (!rate_limiter_.ready(lv_tick_get())) {
    return;
  }

  can_status_t status{};
  if (provider_ == nullptr || !provider_(&status)) {
    status = {};
  }
  apply_status(status);
}

void LVCanStatus::apply_status(const can_status_t &status) {
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    if (!has_previous_status_ || !bus_status_equal(previous_status_.buses[i], status.buses[i])) {
      update_bus_label(i, status.buses[i]);
      update_bus_value(i, status.buses[i]);
      update_bus_led(i, status.buses[i]);
    }
  }
  previous_status_ = status;
  has_previous_status_ = true;
}

void LVCanStatus::update_bus_label(size_t index, const can_bus_status_t &bus) {
  char text[kBusLabelTextMax];
  if (!bus.can_fd_known) {
    std::snprintf(text, sizeof(text), "%zu ?", index);
  } else if (bus.can_fd) {
    std::snprintf(text, sizeof(text), "%zu FD", index);
  } else {
    std::snprintf(text, sizeof(text), "%zu", index);
  }
  if (std::strcmp(bus_label_text_[index], text) == 0) {
    return;
  }
  std::snprintf(bus_label_text_[index], sizeof(bus_label_text_[index]), "%s", text);
  lv_label_set_text_static(bus_number_labels_[index], bus_label_text_[index]);

  // Theme styles, never a copied color: the accent text style for a CAN-FD bus, the secondary
  // gray for CAN 2.0 and for a bus whose mode is not known yet (`pending()` is that same gray).
  lv_obj_t *label = bus_number_labels_[index];
  lv_obj_remove_style(label, &lv_theme_canary::value_true_style(), 0);
  lv_obj_remove_style(label, &lv_theme_canary::text_secondary_style(), 0);
  lv_obj_add_style(label,
                   bus.can_fd_known && bus.can_fd ? &lv_theme_canary::value_true_style()
                                                  : &lv_theme_canary::text_secondary_style(),
                   0);
}

void LVCanStatus::update_bus_value(size_t index, const can_bus_status_t &bus) {
  lv_obj_t *label = bus_value_labels_[index];
  // A local color beats any style, so clear the last choice before making the next.
  lv_obj_remove_local_style_prop(label, LV_STYLE_TEXT_COLOR, 0);
  lv_obj_remove_style(label, &lv_theme_canary::value_true_style(), 0);
  if (bus.health == CAN_BUS_UNHEALTHY) {
    std::snprintf(bus_text_[index], sizeof(bus_text_[index]), "%s", kFaultText);
    lv_label_set_text_static(label, bus_text_[index]);
    lv_obj_set_style_text_color(label, lv_theme_canary::danger(), 0);
    return;
  }

  const bool utilization_available = bus.health == CAN_BUS_HEALTHY && bus.utilization_known;
  if (utilization_available) {
    lv_can_status::format_utilization(bus.utilization_hundredths_percent, bus_text_[index],
                                      sizeof(bus_text_[index]));
  } else {
    std::snprintf(bus_text_[index], sizeof(bus_text_[index]), "--");
  }
  lv_label_set_text_static(label, bus_text_[index]);
  if (bus_in_use(bus)) {
    lv_obj_add_style(label, &lv_theme_canary::value_true_style(), 0);  // green
  } else {
    lv_obj_set_style_text_color(label, lv_theme_canary::pending(), 0);  // gray
  }
}

lv_obj_t *LVCanStatus::object() const {
  return root_;
}
