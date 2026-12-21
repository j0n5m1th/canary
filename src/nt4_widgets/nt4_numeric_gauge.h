#pragma once

#include <cstdint>
#include <utility>

#include "lvgl.h"
#include "nt4_widgets/nt4_poll_gate.h"

// What NT4NumberBar and NT4RadialGauge have in common: a gauge widget bound to a numeric NT4 topic,
// read as a double and else as an int (so either wire type renders), only when the topic's value
// generation moved and the rate limiter allows. poll() and object() are defined in
// nt4_numeric_gauge_impl.h, which each derived class's .cpp includes and instantiates, so the poll
// code stays in that object file (flash) instead of being inlined into page_manager's thunk (SRAM).
template <class Gauge>
class NT4NumericGauge {
public:
  // Call once per main-loop iteration. A no-op on most calls once gate_'s rate limiter has fired
  // once -- see that member's doc comment (poll_rate_limiter.h) for why.
  void poll();

  lv_obj_t *object() const;

  // A unit appended to the reading (" rpm", "%"); at most 7 characters.
  void set_unit(const char *unit) {
    gauge_.set_unit(unit);
  }

protected:
  template <class... GaugeArgs>
  NT4NumericGauge(const char *topic, uint32_t poll_rate_limit_ms, GaugeArgs &&...gauge_args)
      : gauge_(std::forward<GaugeArgs>(gauge_args)...), gate_(poll_rate_limit_ms) {
    gate_.set(topic);
  }

private:
  Gauge gauge_;

  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
};
