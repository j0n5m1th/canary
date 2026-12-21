#pragma once

#include <cstdint>

// Pure sizing decision for a "key + LED" card (see lv_led_row_adapter.h, which applies it), host-tested by
// tests/widgets/test_lv_adaptive_layouts.cpp.

namespace lv_led_row {

enum class Form : uint8_t { kRow, kLedOnly, kStacked };

struct Plan {
  Form form = Form::kRow;
  int32_t led_px = 16;

  bool operator==(const Plan &o) const {
    return form == o.form && led_px == o.led_px;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

constexpr int32_t kSlotPx = 28;    // the LED slot's width in the row form
constexpr int32_t kRowLedPx = 16;  // the LED in the row form
constexpr int32_t kGapPx = 6;
constexpr int32_t kMinKeyPx = 36;  // the shortest key worth showing beside the LED
constexpr int32_t kTallPx = 100;
constexpr int32_t kKeyLinePx = 23;  // Montserrat 20
constexpr int32_t kMaxLedPx = 44;
constexpr int32_t kMinLedPx = 12;

inline int32_t clamp_led(int32_t v) {
  return v < kMinLedPx ? kMinLedPx : (v > kMaxLedPx ? kMaxLedPx : v);
}

inline Plan plan_led_row(int32_t cw, int32_t ch, int32_t key_w) {
  Plan p;
  if (ch >= kTallPx && cw < kMinKeyPx) {
    // A tall strip too narrow for any key: just the LED, as wide as the strip allows.
    p.form = Form::kLedOnly;
    p.led_px = clamp_led(cw - 6);
    return p;
  }
  if (ch >= kTallPx) {
    p.form = Form::kStacked;
    int32_t room = ch - kKeyLinePx - 6;  // under the key
    p.led_px = clamp_led((cw < room ? cw : room) / 2);
    return p;
  }
  const int32_t key_room = cw - kSlotPx - kGapPx;
  if (key_room >= kMinKeyPx || key_room >= key_w) {
    p.form = Form::kRow;
    return p;
  }
  p.form = Form::kLedOnly;
  const int32_t m = cw < ch ? cw : ch;
  p.led_px = m / 2 < kRowLedPx ? kRowLedPx : clamp_led(m / 2);
  return p;
}

}  // namespace lv_led_row
