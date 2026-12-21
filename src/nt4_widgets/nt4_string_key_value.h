#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_key_value.h"

// LVKeyValue bound to a string-valued NT4 topic (e.g. "/DriverStation/GameData").
// Same page_manager-subscribed behavior as NT4DoubleKeyValue (see
// nt4_double_key_value.h); shows "--" until the topic's first value
// arrives. Always uses LVKeyValue::Layout::kKeyLeftValueRight (key
// left-justified, value right-justified against the row's far edge) --
// unlike a numeric reading, a string's length isn't bounded in advance,
// so this layout's ellipsis truncation is what keeps an arbitrarily long
// value from overflowing the card instead of wrapping or being silently
// cut off mid-render.
class NT4StringKeyValue {
public:
  using Options = NT4WidgetOptions;

  NT4StringKeyValue(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // Call once per main-loop iteration. A no-op on most calls once
  // gate_'s rate limiter has fired once -- see that member's doc
  // comment (poll_rate_limiter.h) for why.
  void poll();

  lv_obj_t *object() const;

private:
  static constexpr size_t kValueMax = 128;

  LVKeyValue value_;

  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
};
