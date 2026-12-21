#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_double_key_value.h"

#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"

NT4DoubleKeyValue::NT4DoubleKeyValue(lv_obj_t *parent, const char *key, const char *topic,
                                     Options opts)
    : value_(parent, key, "--"), gate_(opts.poll_rate_limit_ms) {
  value_.set_decimal_places(opts.decimals);

  gate_.set(topic);
}

void NT4DoubleKeyValue::poll() {
  if (!gate_.ready()) {
    return;
  }

  double value = 0.0;
  if (!gate_.topic().get_double(&value)) {
    return;
  }

  value_.set_value(value);
}

lv_obj_t *NT4DoubleKeyValue::object() const {
  return value_.object();
}
