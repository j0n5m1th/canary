#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_match_time.h"

// LVMatchTime bound to a double-valued NT4 match-time topic (e.g.
// "/FMSInfo/MatchTime") -- Elastic's "Match Time" widget. Same page_manager-
// subscribed behavior as NT4DoubleKeyValue (see nt4_double_key_value.h);
// shows "--:--" until the topic's first value arrives, same as the
// "no match clock running" convention LVMatchTime itself uses for a
// negative value.
class NT4MatchTime {
public:
  using Options = NT4WidgetOptions;

  NT4MatchTime(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // Call once per main-loop iteration. A no-op on most calls once
  // gate_'s rate limiter has fired once -- see that member's doc
  // comment (poll_rate_limiter.h) for why. The default cap still lands
  // on every displayed second (this widget's own format rounds to
  // whole seconds), so nothing is lost by not reformatting faster.
  void poll();

  lv_obj_t *object() const;

private:
  LVMatchTime value_;

  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
};
