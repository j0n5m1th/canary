#pragma once

#include <cstddef>
#include <cstdint>

#include "channel_status.h"
#include "lvgl.h"
#include "widgets/lv_channel_status_layout.h"
#include "poll_rate_limiter.h"

// A hardware group's health at a glance: the title and its overall fault state ("OK" in the accent color,
// "FAULT" in red, "--" until known), and under them one square per channel: accent color = active (a pin with
// a value, a USB port with a device, an I2C bus with devices), gray = idle or not read yet. A fault shows only in
// the red word, never on a square: the Systemcore reports faults per group, not per channel. The squares are the group's own channels in order; how many there are comes from the provider. The card
// picks the square size from its own pixel size (widgets/lv_channel_status_layout.h) and follows it as
// the page manager resizes it on rotation.
class LVChannelStatus {
public:
  LVChannelStatus(lv_obj_t *parent, const char *title, channel_status_provider_t provider);
  ~LVChannelStatus();

  LVChannelStatus(const LVChannelStatus &) = delete;
  LVChannelStatus &operator=(const LVChannelStatus &) = delete;

  void poll();
  lv_obj_t *object() const;

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *header_ = nullptr;
  lv_obj_t *title_label_ = nullptr;
  lv_obj_t *fault_label_ = nullptr;
  lv_obj_t *leds_box_ = nullptr;
  lv_obj_t *leds_[CHANNEL_STATUS_MAX] = {};
  channel_status_provider_t provider_ = nullptr;
  PollRateLimiter rate_limiter_{kDefaultPollRateLimitMs};
  channel_status_t previous_{};
  bool has_previous_ = false;
  lv_channel_status::Plan plan_{};
  bool has_plan_ = false;

  void create(lv_obj_t *parent, const char *title);
  void update_layout_for_size();
  void apply_plan(const lv_channel_status::Plan &plan);
  void apply_status(const channel_status_t &status);
  void update_fault(uint8_t fault);
  void update_led(size_t index, uint8_t state);
  static void on_size_changed(lv_event_t *event);
};
