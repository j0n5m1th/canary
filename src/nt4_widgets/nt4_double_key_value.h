#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_key_value.h"

// LVKeyValue bound to a double-valued NT4 topic (e.g.
// "/DriveState/OdometryFrequency"). Same page_manager-subscribed behavior as
// NT4BooleanBox (see nt4_boolean_box.h); shows "--" until the topic's
// first value arrives, then switches to the formatted number --
// LVKeyValue::set_value(double) already only repaints when the
// formatted text changes, so no separate cache is needed here.
class NT4DoubleKeyValue {
public:
  using Options = NT4NumericOptions;

  NT4DoubleKeyValue(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // Call once per main-loop iteration. A no-op on most calls once
  // gate_'s rate limiter has fired once -- see that member's doc
  // comment (poll_rate_limiter.h) for why.
  void poll();

  lv_obj_t *object() const;

private:
  LVKeyValue value_;

  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
};
