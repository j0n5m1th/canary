#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_string_key_value.h"

#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"

NT4StringKeyValue::NT4StringKeyValue(lv_obj_t *parent, const char *key, const char *topic,
                                     Options opts)
    : value_(parent, key, "--"), gate_(opts.poll_rate_limit_ms) {
  value_.set_layout(LVKeyValue::Layout::kAdaptive);

  gate_.set(topic);
}

void NT4StringKeyValue::poll() {
  if (!gate_.ready()) {
    return;
  }

  char value[kValueMax];
  if (!gate_.topic().get_string(value, sizeof(value))) {
    return;
  }

  value_.set_value(value);
}

lv_obj_t *NT4StringKeyValue::object() const {
  return value_.object();
}
