#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_boolean_box.h"

#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"
#include "widgets/lv_theme_canary.h"

// ============================================================================
// Constructor
// ============================================================================

NT4BooleanBox::NT4BooleanBox(lv_obj_t *parent, const char *key, const char *topic, Options opts)
    // The `false` here is never actually shown -- it's immediately
    // overridden by the pending indicator below -- so there's no
    // meaningful "default value" to accept as a constructor parameter.
    : LVBooleanBox(parent, key, false), gate_(opts.poll_rate_limit_ms) {
  gate_.set(topic);

  // Show "we don't know yet" honestly instead of a guessed
  // true/false. invalidate_cached_value() ensures the first real
  // set_value() call in poll() repaints the LED even if that first
  // real value happens to match the unused default above.
  lv_led_set_color(led(), lv_theme_canary::pending());

  invalidate_cached_value();
}

void NT4BooleanBox::poll() {
  if (theme_changed()) {
    refresh_theme();
  }

  if (source_ != nullptr) {
    bool flag = false;
    if (gate_.ready_local() && source_(&flag)) {
      source_had_value_ = true;
      set_value(inverted_ ? !flag : flag);
    }
    return;
  }

  if (!gate_.ready()) {
    return;
  }

  bool value = false;
  if (!gate_.topic().get_bool(&value)) {
    return;
  }

  set_value(inverted_ ? !value : value);
}

bool NT4BooleanBox::has_data() const {
  return source_ != nullptr ? source_had_value_ : nt4_has_value(gate_.name());
}
