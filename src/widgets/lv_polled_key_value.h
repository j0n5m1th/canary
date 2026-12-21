#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"

#include "widgets/lv_key_value.h"
#include "poll_rate_limiter.h"

// A value provider writes its current text into out (NUL-terminated,
// bounded by out_size) and returns whether a value is available.
using LVPolledKeyValueProvider = bool (*)(char *out, size_t out_size);

// LVKeyValue wired to a locally-computed value -- device or link state
// such as the USB IP or NT4 connection status -- instead of an NT4
// topic. Polls its provider once per poll() call and only touches the
// LVGL label when the formatted text actually changed, the same "diff
// before repaint" discipline LVKeyValue's own set_value() applies.
class LVPolledKeyValue {
public:
  // The value is right-justified against the card's far edge and truncated
  // with "..." if it does not fit on one line (LVKeyValue's
  // kKeyLeftValueRight): the standard look for a key/value row on the 8x4 grid,
  // the same as NT4NumericKeyValue/NT4StringKeyValue. wrap_long_values instead
  // lets a value that does not fit continue on a second line (still
  // right-justified), for the rare row whose whole text matters more than a
  // fixed height -- e.g. the System page's list of faults, whose worst case is
  // every fault at once. compact_text sets both labels in the small 14 px font
  // (lv_font_montserrat_14) so such a wrapped value takes fewer lines; a display whose
  // shorter side is under kMinCompactWrapPx (the 172 px LCD147) always gets it, with tighter
  // padding, whatever the caller asks.
  static constexpr int32_t kMinCompactWrapPx = 240;

  LVPolledKeyValue(lv_obj_t *parent, const char *key, LVPolledKeyValueProvider provider,
                   bool wrap_long_values = false, bool compact_text = false,
                   uint32_t poll_rate_limit_ms = kDefaultPollRateLimitMs);

  // Call once per main-loop iteration. A no-op on most calls once
  // rate_limiter_ has fired once -- see that member's doc comment
  // (poll_rate_limiter.h) for why.
  void poll();

  lv_obj_t *object() const;

private:
  static constexpr size_t kValueMax = 128;

  LVKeyValue value_;
  LVPolledKeyValueProvider provider_;
  char last_value_[kValueMax];
  bool has_value_ = false;

  // Defaults to kDefaultPollRateLimitMs -- see NT4Pose2d's identical
  // member (nt4_widgets/nt4_pose2d.h) for the reasoning, which applies
  // just as well to a locally-computed value like this one (e.g. LVGL
  // heap stats).
  PollRateLimiter rate_limiter_;
};
