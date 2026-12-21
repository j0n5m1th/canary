#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/local_providers.h"
#include "widgets/lv_boolean_box.h"

// NT4-integrated Boolean Box: knows how to pull its own value from
// NetworkTables, so the main loop doesn't need to fetch the value,
// compare it against a cached copy, and call set_value() -- it just
// constructs one of these once and calls poll() once per loop iteration.
// The subscription to its topic is taken and released by
// pages/mounted_page.cpp on its behalf (mount()/unmount()), which
// is what lets the page release exactly the reference it was granted.
//
// Shows a neutral gray "pending" indicator -- not a guessed true/false
// -- until the topic's first value actually arrives. A Boolean Box that
// confidently shows red or green before real data exists would look
// exactly like real telemetry to whoever is reading the dashboard.
class NT4BooleanBox : public LVBooleanBox {
public:
  using Options = NT4WidgetOptions;

  NT4BooleanBox(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // For a value where true is the BAD state (a fault flag): the LED shows the false color for true and
  // the true color for false. A custom page's `Invert`.
  void set_inverted(bool inverted) {
    inverted_ = inverted;
  }

  // Call once per main-loop iteration. Reads the current value for
  // this widget's topic from NetworkTables and updates the LED if a
  // value is available. A no-op (the pending indicator stays as-is)
  // until the topic's first value arrives, and a no-op on most calls
  // once gate_'s rate limiter has fired once -- see that member's doc
  // comment (poll_rate_limiter.h) for why.
  void poll();

  // Read the flag from one of the board's own sources instead of the topic (a preset such as "code
  // running"): nothing is subscribed or mirrored. nullptr = the topic.
  void set_source(LocalBoolProvider source) {
    source_ = source;
  }

  // True once this topic's first value has been received.
  bool has_data() const;

private:
  bool inverted_ = false;
  LocalBoolProvider source_ = nullptr;
  bool source_had_value_ = false;

  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
};
