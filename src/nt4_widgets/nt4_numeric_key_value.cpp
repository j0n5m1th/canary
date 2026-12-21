#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_numeric_key_value.h"

#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"
#include "nt4_numeric_value.h"

NT4NumericKeyValue::NT4NumericKeyValue(lv_obj_t *parent, const char *key, const char *topic,
                                       Options opts)
    : value_(parent, key, "--"), gate_(opts.poll_rate_limit_ms) {
  value_.set_decimal_places(opts.decimals);
  value_.set_layout(LVKeyValue::Layout::kAdaptive);

  gate_.set(topic);
}

void NT4NumericKeyValue::poll() {
  if (!gate_.ready()) {
    return;
  }

  NT4NumericValue numeric;
  if (!nt4_read_numeric_value(gate_.topic(), &numeric)) {
    return;
  }

  if (numeric.type == NT4NumericValueType::kDouble) {
    value_.set_value(numeric.as_double);
  } else {
    value_.set_value(static_cast<int32_t>(numeric.as_int));
  }
}

lv_obj_t *NT4NumericKeyValue::object() const {
  return value_.object();
}
