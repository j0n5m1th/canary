#pragma once

#include <cstddef>
#include <cstdint>

// Pure sizing decisions for LVChannelStatus, host-tested by tests/widgets/test_lv_channel_status_layout.cpp.
// A card is a header line (the title and the fault word) over a row of square LEDs, one per channel. Given
// the card's pixel size and the channel count it picks the LED side and whether the header fits above them;
// a card too short for both keeps the LEDs and drops the header, and one too small for either shows only
// what it can (the size guard puts its "too small" placeholder over anything below the kind's minimum).

namespace lv_channel_status {

constexpr int32_t kCardPadPx = 3;  // lv_theme_canary's card padding, each side
constexpr int32_t kHeaderGapPx = 2;
constexpr int32_t kLedGapPx = 4;
constexpr int32_t kLedMinPx = 8;
constexpr int32_t kLedMaxPx = 30;
constexpr int32_t kHeaderLargePx = 23;  // the theme's normal font line
constexpr int32_t kHeaderSmallPx = 18;  // the small font line

struct Plan {
  bool header = true;         // show the title and the fault word
  bool header_small = false;  // the header in the small font
  int32_t led_px = kLedMinPx;

  bool operator==(const Plan &o) const {
    return header == o.header && header_small == o.header_small && led_px == o.led_px;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

inline int32_t clamp(int32_t v, int32_t lo, int32_t hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// The LED side that fits `count` of them across `inner_w` px and `inner_h` px tall.
inline int32_t led_side(int32_t inner_w, int32_t inner_h, size_t count) {
  const int32_t n = count > 0 ? static_cast<int32_t>(count) : 1;
  const int32_t across = (inner_w - (n - 1) * kLedGapPx) / n;
  return clamp(across < inner_h ? across : inner_h, kLedMinPx, kLedMaxPx);
}

inline Plan plan_layout(int32_t width, int32_t height, size_t count) {
  const int32_t iw = width - 2 * kCardPadPx;
  const int32_t ih = height - 2 * kCardPadPx;
  Plan plan;
  // Large header when the LEDs keep a comfortable size under it, then the small one, then none.
  const int32_t room_large = ih - kHeaderLargePx - kHeaderGapPx;
  const int32_t room_small = ih - kHeaderSmallPx - kHeaderGapPx;
  if (room_large >= 20) {
    plan.header = true;
    plan.header_small = false;
    plan.led_px = led_side(iw, room_large, count);
  } else if (room_small >= kLedMinPx) {
    plan.header = true;
    plan.header_small = true;
    plan.led_px = led_side(iw, room_small, count);
  } else {
    plan.header = false;
    plan.led_px = led_side(iw, ih, count);
  }
  return plan;
}

}  // namespace lv_channel_status
