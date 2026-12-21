#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_key_value.h"

// LVKeyValue bound to a numeric NT4 topic whose exact wire type
// (double vs. int) isn't known up front -- used for custom pages, where a
// widget's target topic is only known once the robot program announces
// it (see pages/page_loader.h), unlike NT4DoubleKeyValue (nt4_double_key_value.h)
// which a built-in page only ever binds to a topic it already knows is a
// double. Tries the double getter first, then the int getter, so either
// wire type renders correctly without the caller having to pick in
// advance. Shows "--" until the topic's first value arrives.
//
// Always uses LVKeyValue::Layout::kKeyLeftValueRight: the key stays
// left-justified and the value is right-justified against the row's
// far edge, truncating with an ellipsis if it somehow doesn't fit --
// see that layout's own doc comment.
class NT4NumericKeyValue {
public:
  using Options = NT4NumericOptions;

  NT4NumericKeyValue(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // Call once per main-loop iteration. A no-op on most calls once
  // gate_'s rate limiter has fired once -- see that member's doc
  // comment (poll_rate_limiter.h) for why.
  void poll();

  lv_obj_t *object() const;

  // A unit appended to the reading (see LVKeyValue::set_unit()).
  void set_unit(const char *unit) {
    value_.set_unit(unit);
  }

private:
  LVKeyValue value_;

  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
};
