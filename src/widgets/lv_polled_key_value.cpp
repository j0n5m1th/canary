#include "uptime_ms.h"
#include "cstr_copy.h"
#include "lv_polled_key_value.h"

#include <cstring>

#include "pico/time.h"

// ============================================================================
// Constructor
// ============================================================================

static int32_t display_shorter_side(const lv_obj_t *parent) {
  const lv_display_t *display = lv_obj_get_display(parent);
  return display == nullptr ? INT32_MAX
                            : LV_MIN(lv_display_get_horizontal_resolution(display),
                                     lv_display_get_vertical_resolution(display));
}

LVPolledKeyValue::LVPolledKeyValue(lv_obj_t *parent, const char *key,
                                   LVPolledKeyValueProvider provider, bool wrap_long_values,
                                   bool compact_text, uint32_t poll_rate_limit_ms)
    : value_(parent, key, ""), provider_(provider), rate_limiter_(poll_rate_limit_ms) {
  last_value_[0] = '\0';
  // A short display (the 172 px LCD147) has rows for about one 14 px line: every row there uses
  // that font, with 3 px less between key and value, and 2 px less above and below so that the
  // two lines a wrapped value may need (32 px) fit the 29 px a row leaves. Rows that asked for
  // compact_text (diagnostics, 24 px tall there) still cannot wrap, so they truncate.
  if (display_shorter_side(parent) < kMinCompactWrapPx) {
    wrap_long_values = wrap_long_values && !compact_text;
    compact_text = true;
    lv_obj_set_style_pad_ver(value_.object(), 1, 0);
    lv_obj_set_style_pad_column(value_.object(), 3, 0);
  }
  if (compact_text) {
    // Before set_layout(): a one-line value label is pinned to its font's line height there.
    value_.set_font(&lv_font_montserrat_14);
  }
  value_.set_layout(wrap_long_values ? LVKeyValue::Layout::kKeyLeftValueRightMultiline
                                     : LVKeyValue::Layout::kKeyLeftValueRight);
}

void LVPolledKeyValue::poll() {
  if (!rate_limiter_.ready(uptime_ms())) {
    return;
  }

  char buffer[kValueMax];
  if (provider_ == nullptr || !provider_(buffer, sizeof(buffer))) {
    return;
  }

  if (has_value_ && std::strcmp(buffer, last_value_) == 0) {
    return;
  }

  value_.set_value(buffer);

  cstr_copy(last_value_, sizeof(last_value_), buffer);
  has_value_ = true;
}

lv_obj_t *LVPolledKeyValue::object() const {
  return value_.object();
}
