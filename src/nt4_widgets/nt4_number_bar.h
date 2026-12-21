#pragma once

#include <cstdint>

#include "lvgl.h"
#include "nt4_widgets/nt4_numeric_gauge.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_bar_gauge.h"

// LVBarGauge bound to a numeric NT4 topic, with a caller-supplied
// [min_value, max_value] range and no threshold coloring -- Elastic's
// "Number Bar" widget. Tries the double getter first, then the int
// getter (same fallback NT4NumericKeyValue uses), so either wire type
// renders correctly; poll(), object() and set_unit() are
// NT4NumericGauge's. See NT4VoltageView (nt4_voltage_view.h) for the
// battery-specific version of this same shape with a fixed range and
// threshold colors baked in.
class NT4NumberBar : public NT4NumericGauge<LVBarGauge> {
public:
  using Options = NT4GaugeOptions;

  NT4NumberBar(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});
};
