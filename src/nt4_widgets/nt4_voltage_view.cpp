#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_voltage_view.h"

#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"

namespace {

// A typical FRC 12V lead-acid battery: ~13V freshly charged, ~11.5V is
// the usual "starting to sag under load" warning point, ~10V is close
// enough to a brownout to call it danger. Not configurable from NT4 --
// see NT4NumberBar for a bar with a caller-supplied range/no threshold
// coloring, if a team's own convention differs.
constexpr double kMinVoltage = 6.0;
constexpr double kMaxVoltage = 13.0;
constexpr double kWarnBelowVolts = 11.5;
constexpr double kDangerBelowVolts = 10.0;

}  // namespace

NT4VoltageView::NT4VoltageView(lv_obj_t *parent, const char *key, const char *topic, Options opts)
    : gauge_(parent, key, kMinVoltage, kMaxVoltage, 2), gate_(opts.poll_rate_limit_ms) {
  gauge_.set_thresholds(kWarnBelowVolts, kDangerBelowVolts);

  gate_.set(topic);
}

void NT4VoltageView::poll() {
  if (source_ != nullptr) {
    double volts = 0.0;
    if (gate_.ready_local() && source_(&volts)) {
      gauge_.set_value(volts);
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

lv_obj_t *NT4VoltageView::object() const {
  return gauge_.object();
}
