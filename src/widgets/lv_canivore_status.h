#pragma once

#include <cstddef>
#include <cstdint>

#include "canivore_status.h"
#include "lvgl.h"
#include "widgets/lv_canivore_status_layout.h"
#include "poll_rate_limiter.h"

// One CANivore's health and bus utilization, in the look of the Systemcore CAN card (LVCanStatus): the
// CANbus name as the title, the utilization in the large reading font (green while the bus carries traffic,
// gray while it is idle or not known yet, "ERR" in the danger color while its error counters are rising),
// and the frame rate beneath. A card too small for text shows one LED for the health instead (lit accent:
// carrying traffic, red: unhealthy, gray: idle or unknown). It follows the card as the page manager resizes
// it on rotation, without being rebuilt.
class LVCanivoreStatus {
public:
  // `name` is the CANbus name; it is the title and is passed to `provider` to find the CANivore.
  LVCanivoreStatus(lv_obj_t *parent, const char *name, canivore_status_provider_t provider);
  ~LVCanivoreStatus();

  LVCanivoreStatus(const LVCanivoreStatus &) = delete;
  LVCanivoreStatus &operator=(const LVCanivoreStatus &) = delete;

  void poll();
  lv_obj_t *object() const;

private:
  static constexpr size_t kNameMax = 32;  // PAGE_DEF_LABEL_MAX + 1
  static constexpr size_t kValueTextMax = 8;
  static constexpr size_t kStatusTextMax = 16;
  static constexpr int32_t kLedRadiusPx = 3;

  lv_obj_t *root_ = nullptr;
  lv_obj_t *title_label_ = nullptr;
  lv_obj_t *value_label_ = nullptr;
  lv_obj_t *status_label_ = nullptr;
  lv_obj_t *led_ = nullptr;  // built on first use: the LED form is not always shown
  lv_canivore::Plan plan_{};
  bool has_plan_ = false;
  canivore_status_provider_t provider_ = nullptr;
  PollRateLimiter rate_limiter_{kDefaultPollRateLimitMs};
  canivore_status_t status_{};
  char name_[kNameMax] = {};
  char value_text_[kValueTextMax] = {};
  char status_text_[kStatusTextMax] = {};

  void create(lv_obj_t *parent);
  void apply_plan(const lv_canivore::Plan &plan);
  void update_layout_for_size();
  void apply_status();
  void apply_led_style();
  static void on_size_changed(lv_event_t *event);
};
