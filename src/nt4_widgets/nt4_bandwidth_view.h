#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/local_providers.h"
#include "widgets/lv_bar_gauge.h"

// LVBarGauge bound to a bandwidth-in-Mbps NT4 topic (e.g. the radio's
// bandwidthUsedMbps; the Radio page gives the widget a LocalDoubleProvider instead of a topic),
// with a fixed 0..5 Mbps range and good/warning/danger thresholds tuned
// for the FRC radio's ~5 Mbps total budget -- the bandwidth analog of
// NT4VoltageView (see nt4_voltage_view.h), but with the threshold
// direction flipped: for a battery LOW is bad, for bandwidth HIGH is bad.
// Reads its value through the same by-name getters as NT4DoubleKeyValue, or from a
// LocalDoubleProvider (set_source()) when the value comes from one of the board's own sources.
class NT4BandwidthView {
public:
  using Options = NT4WidgetOptions;

  NT4BandwidthView(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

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
