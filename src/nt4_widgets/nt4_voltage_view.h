#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/local_providers.h"
#include "widgets/lv_bar_gauge.h"

// LVBarGauge bound to a battery-voltage NT4 topic (e.g.
// "/PowerDistribution/Voltage"), with a fixed range and good/warning/
// danger thresholds tuned for a typical FRC 12V battery -- Elastic's
// "Voltage View" widget. Same page_manager-subscribed behavior as
// NT4DoubleKeyValue (see nt4_double_key_value.h). See NT4NumberBar
// (nt4_number_bar.h) for the same shape with a caller-supplied range and
// no threshold coloring, for any other numeric topic.
class NT4VoltageView {
public:
  using Options = NT4WidgetOptions;

  NT4VoltageView(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // Call once per main-loop iteration. A no-op on most calls once
  // gate_'s rate limiter has fired once -- see that member's doc comment
  // (poll_rate_limiter.h) for why.
  void poll();

  // Read the value from one of the board's own sources instead of the topic (a preset such as the
  // Systemcore battery): nothing is subscribed and nothing is mirrored into the topic table. nullptr = the topic.
  void set_source(LocalDoubleProvider source) {
    source_ = source;
  }

  lv_obj_t *object() const;

private:
  LVBarGauge gauge_;

  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
  LocalDoubleProvider source_ = nullptr;
};
