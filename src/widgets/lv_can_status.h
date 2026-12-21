#pragma once

#include <cstddef>
#include <cstdint>

#include "can_status.h"
#include "lvgl.h"
#include "widgets/lv_can_status_layout.h"
#include "poll_rate_limiter.h"

// Compact Systemcore CAN summary: "ERR" in the danger color for an unhealthy
// bus, otherwise its known utilization percentage, including a valid 0%.
//
// The card picks what to draw from its own pixel size (see
// widgets/lv_can_status_layout.h): the readings when there is room for them -- five
// buses side by side when wide, one per row when tall, in a large or compact font --
// otherwise five LEDs for each bus's health (lit accent: healthy, red: unhealthy,
// gray: not known yet), laid out along the card's longer side with the title above
// them when there is room. It follows the card as the page manager resizes it on
// rotation, without being rebuilt.
class LVCanStatus {
public:
  LVCanStatus(lv_obj_t *parent, const char *title, can_status_provider_t provider);
  ~LVCanStatus();

  LVCanStatus(const LVCanStatus &) = delete;
  LVCanStatus &operator=(const LVCanStatus &) = delete;

  void poll();
  lv_obj_t *object() const;

private:
  // LEDs: corner radius, and the smallest LED that holds a digit in each font tier
  // (Montserrat 14 / 16 / 20 / 24).
  static constexpr int32_t kLedRadiusPx = 3;
  static constexpr int32_t kLedTextMinPx = 16;
  static constexpr int32_t kLedTextSmallPx = 22;
  static constexpr int32_t kLedTextMediumPx = 30;
  static constexpr int32_t kLedTextLargePx = 40;

  static constexpr size_t kBusTextMax = sizeof("100.00%");
  static constexpr size_t kBusLabelTextMax = 8;

  lv_obj_t *root_ = nullptr;
  lv_obj_t *body_ = nullptr;
  lv_obj_t *labels_box_ = nullptr;
  lv_obj_t *values_box_ = nullptr;
  lv_obj_t *title_label_ = nullptr;
  lv_obj_t *leds_box_ = nullptr;  // built on first use: the LED form is not always shown
  lv_obj_t *leds_[CAN_STATUS_BUS_COUNT] = {};
  lv_obj_t *led_labels_[CAN_STATUS_BUS_COUNT] = {};
  lv_can_status::Plan plan_{};
  bool has_plan_ = false;
  lv_obj_t *bus_number_labels_[CAN_STATUS_BUS_COUNT] = {};
  lv_obj_t *bus_value_labels_[CAN_STATUS_BUS_COUNT] = {};
  can_status_provider_t provider_ = nullptr;
  PollRateLimiter rate_limiter_{kDefaultPollRateLimitMs};
  can_status_t previous_status_{};
  bool has_previous_status_ = false;
  char bus_label_text_[CAN_STATUS_BUS_COUNT][kBusLabelTextMax] = {};
  char bus_text_[CAN_STATUS_BUS_COUNT][kBusTextMax] = {};
  char led_text_[CAN_STATUS_BUS_COUNT][2] = {};  // the bus digit

  void create(lv_obj_t *parent, const char *title);
  void apply_plan(const lv_can_status::Plan &plan);
  void apply_text_form(const lv_can_status::Plan &plan);
  void apply_led_form(const lv_can_status::Plan &plan);
  void ensure_leds();
  void update_layout_for_size();
  void update_bus_led(size_t index, const can_bus_status_t &bus);
  static void on_size_changed(lv_event_t *event);
  void apply_status(const can_status_t &status);
  void update_bus_label(size_t index, const can_bus_status_t &bus);
  void update_bus_value(size_t index, const can_bus_status_t &bus);
};
