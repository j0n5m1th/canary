#pragma once

// The out-of-line members of NT4NumericGauge<Gauge>. Include this in exactly one .cpp per Gauge and
// end it with `template class NT4NumericGauge<Gauge>;` there.

#include "nt4_widgets/nt4_numeric_gauge.h"
#include "nt4_widgets/nt4_numeric_value.h"
#include "uptime_ms.h"

template <class Gauge>
void NT4NumericGauge<Gauge>::poll() {
  if (!gate_.ready()) {
    return;
  }

  NT4NumericValue numeric;
  if (!nt4_read_numeric_value(gate_.topic(), &numeric)) {
    return;
  }

  const double value = numeric.type == NT4NumericValueType::kDouble
                           ? numeric.as_double
                           : static_cast<double>(numeric.as_int);
  gauge_.set_value(value);
}

template <class Gauge>
lv_obj_t *NT4NumericGauge<Gauge>::object() const {
  return gauge_.object();
}
