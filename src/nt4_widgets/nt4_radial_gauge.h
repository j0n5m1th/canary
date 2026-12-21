#pragma once

#include <cstdint>

#include "lvgl.h"
#include "nt4_widgets/nt4_numeric_gauge.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_radial_gauge.h"

// LVRadialGauge bound to a numeric NT4 topic, with a caller-supplied
// [min_value, max_value] range -- Elastic's "Radial Gauge" widget (e.g.
// an arm/elevator position, or a heading over a 0-360 range). Tries the
// double getter first, then the int getter (same fallback
// NT4NumericKeyValue uses), so either wire type renders correctly;
// poll(), object() and set_unit() are NT4NumericGauge's.
class NT4RadialGauge : public NT4NumericGauge<LVRadialGauge> {
public:
  using Options = NT4GaugeOptions;

  NT4RadialGauge(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});
};
