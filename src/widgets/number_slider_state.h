#pragma once

#include <cstdint>

#include "lv_bar_gauge_format.h"

// Pure logic behind NT4NumberSlider (no LVGL, no NT4): the mapping between the
// slider's integer position and the number it stands for, and when a drag
// publishes.
//
// The slider ranges its lv_slider over [0, lv_bar_gauge::kBarResolution] (the
// same fixed integer scale LVBarGauge uses, since an lv_slider is an lv_bar) and
// maps a position onto [min, max]. The value is then snapped to a step of
// 10^-decimals (the page's `Decimals`), so a slider that shows one decimal moves
// in tenths, and the number it publishes is exactly the number it shows.
namespace number_slider {

// The largest Decimals a slider honors (the parser clamps to 6).
constexpr uint8_t kMaxDecimals = 6;

// 10^decimals.
inline double scale_for_decimals(uint8_t decimals) {
  double scale = 1.0;
  for (uint8_t i = 0; i < decimals && i < kMaxDecimals; ++i) {
    scale *= 10.0;
  }
  return scale;
}

// Snaps value to the step grid (10^-decimals) anchored at `min_value`, inside
// [min, max]. A degenerate range (max <= min) is always min_value. The step count
// is divided by the power of ten rather than multiplied by 0.1, so 3 steps of a
// tenth is exactly 0.3 (the nearest double), not 0.30000000000000004: what the
// slider publishes is the number it shows.
inline double snap(double value, double min_value, double max_value, uint8_t decimals) {
  if (max_value <= min_value) {
    return min_value;
  }
  const double scale = scale_for_decimals(decimals);
  const double clamped = lv_bar_gauge::clamp(value, min_value, max_value);
  const double steps =
      static_cast<double>(static_cast<int64_t>((clamped - min_value) * scale + 0.5));
  return lv_bar_gauge::clamp(min_value + steps / scale, min_value, max_value);
}

// The value a slider position stands for (position clamped to the scale).
inline double value_from_position(int32_t position, double min_value, double max_value,
                                  uint8_t decimals) {
  if (position < 0) {
    position = 0;
  }
  if (position > lv_bar_gauge::kBarResolution) {
    position = lv_bar_gauge::kBarResolution;
  }
  const double fraction = static_cast<double>(position) / lv_bar_gauge::kBarResolution;
  return snap(min_value + fraction * (max_value - min_value), min_value, max_value, decimals);
}

}  // namespace number_slider

// What a drag step asks the owner to do.
struct NumberSliderSend {
  bool send = false;
  double value = 0.0;
};

// A slider's value and its drag, as the owner sees them. The owner feeds it the
// press, the positions the finger moves through, and the release; it answers with
// what to publish.
//
// Sending: while the finger is down a changed value is published at most every
// kSendIntervalMs (so the robot follows the slider live without a flood), and the
// release publishes the final value if the last send was not already it. A press
// and release that never moved the value publish nothing.
//
// Echo: like ToggleSwitchState, the slider keeps its own copy of the value (a
// server never sends a client its own writes back). The value the drag ends on
// stays until the robot delivers a newer one (the topic's generation moves); a
// robot value that arrives while the finger is down is remembered as seen but not
// shown (the finger wins), and the drag's final value is what the robot gets.
class NumberSliderState {
public:
  // Minimum time between two publishes during one drag.
  static constexpr uint32_t kSendIntervalMs = 100;

  NumberSliderState(double min_value, double max_value, uint8_t decimals)
      : min_(min_value), max_(max_value), decimals_(decimals) {}

  // The finger went down on the slider.
  void begin_drag() {
    dragging_ = true;
    start_value_ = value_;
    has_sent_ = false;
  }

  // The finger is at `position` (slider scale). Returns what to publish now.
  NumberSliderSend drag_to(int32_t position, uint32_t now_ms) {
    if (!dragging_) {
      return {};
    }
    value_ = number_slider::value_from_position(position, min_, max_, decimals_);
    known_ = true;
    if (has_sent_ && value_ == last_sent_) {
      return {};
    }
    if (!has_sent_ && value_ == start_value_ && was_known_at_start_) {
      return {};  // back where it started: nothing to say
    }
    if (has_sent_ &&
        static_cast<int32_t>(now_ms - last_send_ms_) < static_cast<int32_t>(kSendIntervalMs)) {
      return {};
    }
    return record_send(now_ms);
  }

  // The finger lifted (or the press was lost). Returns the final value to
  // publish if it was not already sent.
  NumberSliderSend end_drag(uint32_t now_ms) {
    if (!dragging_) {
      return {};
    }
    dragging_ = false;
    if (has_sent_ ? value_ == last_sent_ : (value_ == start_value_ && was_known_at_start_)) {
      return {};
    }
    return record_send(now_ms);
  }

  bool dragging() const {
    return dragging_;
  }

  // True when `generation` (nt4_value_generation_ref(); 0 = no value yet) is a
  // value this object has not taken yet.
  bool has_new_value(uint32_t generation) const {
    return generation != 0 && generation != seen_generation_;
  }

  // A generation whose value could not be read as a number.
  void skip_value(uint32_t generation) {
    seen_generation_ = generation;
  }

  // A value the robot delivered. Shown unless the finger is down (then it is
  // only marked seen). Returns whether it changed what is shown.
  bool on_robot_value(uint32_t generation, double value) {
    seen_generation_ = generation;
    if (dragging_) {
      return false;
    }
    const double snapped = lv_bar_gauge::clamp(value, min_, max_);
    const bool changed = !known_ || snapped != value_;
    value_ = snapped;
    known_ = true;
    was_known_at_start_ = true;
    return changed;
  }

  bool known() const {
    return known_;
  }

  // The value to show (the finger's while dragging).
  double value() const {
    return value_;
  }

  double min_value() const {
    return min_;
  }

  double max_value() const {
    return max_;
  }

  uint8_t decimals() const {
    return decimals_;
  }

private:
  NumberSliderSend record_send(uint32_t now_ms) {
    has_sent_ = true;
    last_sent_ = value_;
    last_send_ms_ = now_ms;
    was_known_at_start_ = true;
    return {true, value_};
  }

  double min_;
  double max_;
  uint8_t decimals_;

  bool known_ = false;
  bool was_known_at_start_ = false;
  double value_ = 0.0;
  double start_value_ = 0.0;

  bool dragging_ = false;
  bool has_sent_ = false;
  double last_sent_ = 0.0;
  uint32_t last_send_ms_ = 0;

  uint32_t seen_generation_ = 0;
};
