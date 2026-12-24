#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_bandwidth_view.h"

#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"

namespace {

// The FRC radio's usable bandwidth budget is ~5 Mbps total (the number
// the ask called out as the recommended maximum), so the bar tops out
// there. Unlike a battery, where LOW is the failure direction, bandwidth
// is bad when it runs HIGH -- approaching the ceiling means the link is
// saturated and latency/loss follow. Warn at 80% of the budget (4.0
// Mbps), danger at 95% (4.75 Mbps). Not configurable from NT4 -- a team
// whose own convention differs can use NT4NumberBar (a bar over an
// explicit range with no threshold coloring) instead.
constexpr double kMinMbps = 0.0;
constexpr double kMaxMbps = 5.0;
constexpr double kWarnAboveMbps = 4.0;
constexpr double kDangerAboveMbps = 4.75;

}  // namespace

NT4BandwidthView::NT4BandwidthView(lv_obj_t *parent, const char *key, const char *topic,
                                   Options opts)
    : gauge_(parent, key, kMinMbps, kMaxMbps, 2), gate_(opts.poll_rate_limit_ms) {
  gauge_.set_thresholds_high_is_bad(kWarnAboveMbps, kDangerAboveMbps);

  gate_.set(topic);
}

void NT4BandwidthView::poll() {
  if (source_ != nullptr) {
    if (!gate_.ready_local()) {
      return;
    }
    double mbps = 0.0;
    if (source_(&mbps)) {
      gauge_.set_value(mbps);
    } else {
      gauge_.clear();
    }
    return;
  }
  if (!gate_.ready()) {
    return;
  }

  double value = 0.0;
  if (!gate_.topic().get_double(&value)) {
    return;
  }

  gauge_.set_value(value);
}

lv_obj_t *NT4BandwidthView::object() const {
  return gauge_.object();
}
