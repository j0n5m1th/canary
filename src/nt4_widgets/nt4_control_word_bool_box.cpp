#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_control_word_bool_box.h"

#include <cstring>

#include "pico/time.h"

#include "nt4/networktables_ws.h"
#include "widgets/lv_theme_canary.h"

namespace {

// org.wpilib.hardware.hal.struct.ControlWordStruct.getSize() == 8: one
// packed uint64.
constexpr size_t kControlWordStructSize = 8;

}  // namespace

// ============================================================================
// Constructor
// ============================================================================

NT4ControlWordBoolBox::NT4ControlWordBoolBox(lv_obj_t *parent, const char *key, const char *topic,
                                             ControlWordFieldAccessor field, Options opts)
    // The `false` here is never actually shown -- see NT4BooleanBox's
    // constructor for why.
    : LVBooleanBox(parent, key, false), gate_(opts.poll_rate_limit_ms), field_(field) {
  gate_.set(topic);

  lv_led_set_color(led(), lv_theme_canary::pending());

  invalidate_cached_value();
}

void NT4ControlWordBoolBox::poll() {
  if (theme_changed()) {
    refresh_theme();
  }

  if (!gate_.ready()) {
    return;
  }

  uint8_t raw[kControlWordStructSize];
  size_t raw_len = 0;
  if (!gate_.topic().get_raw(raw, sizeof(raw), &raw_len) || raw_len < kControlWordStructSize) {
    return;
  }

  uint64_t word = 0;
  std::memcpy(&word, raw, sizeof(word));

  has_data_ = true;
  set_value(field_ != nullptr && field_(word));
}

bool NT4ControlWordBoolBox::has_data() const {
  return has_data_;
}
