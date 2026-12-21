#pragma once

#include <cstdint>

// Pure sizing decisions for LVCanivoreStatus, host-tested by tests/widgets/test_lv_canivore_status_layout.cpp.
// Given the card's pixel size it picks what to draw, so the widget looks right in any grid footprint a page
// gives it, the same way lv_can_status_layout.h does for the five-bus CAN card.
//
// Forms, best first:
//   kText  the utilization reading, under the CANbus name, over the frame rate; each of the two lines
//          is dropped in turn (the name first, then the frame rate) when the card is too short for it
//   kLed   one LED for the bus's health (a card too small for text)
// The text form comes in a large tier (the theme's prominent font for the reading) and a compact tier (its
// small font). The metrics are the widest readings ("99.9%", "65535 fps") and the line heights of
// Montserrat 20/24 (large) and 16 (compact), with a little slack.

namespace lv_canivore {

enum class Form : uint8_t { kText, kLed };

struct Plan {
  Form form = Form::kText;
  bool compact = false;  // kText: the small font tier
  bool title = true;     // kText: the CANbus name above the reading
  bool status = true;    // kText: the frame rate under it
  int32_t led_px = 0;    // kLed: the LED's side

  bool operator==(const Plan &o) const {
    return form == o.form && compact == o.compact && title == o.title && status == o.status &&
           led_px == o.led_px;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

constexpr int32_t kCardPadPx = 3;  // lv_theme_canary's card padding, each side

struct TextTier {
  int32_t title_line;
  int32_t value_line;
  int32_t status_line;
  int32_t value_width;   // "99.9%", "ERR"
  int32_t status_width;  // "65535 fps"
};
constexpr TextTier kLarge{23, 28, 18, 72, 76};
constexpr TextTier kCompact{18, 18, 18, 50, 76};

constexpr int32_t kLineGapPx = 2;

constexpr int32_t kLedMinPx = 8;
constexpr int32_t kLedMaxPx = 44;

inline bool fits_text(const TextTier &t, int32_t cw, int32_t ch, bool title, bool status) {
  int32_t need_h = t.value_line;
  int32_t need_w = t.value_width;
  if (title) {
    need_h += t.title_line + kLineGapPx;
  }
  if (status) {
    need_h += t.status_line + kLineGapPx;
    need_w = need_w > t.status_width ? need_w : t.status_width;
  }
  return cw >= need_w && ch >= need_h;
}

inline Plan plan_layout(int32_t width, int32_t height) {
  const int32_t cw = width - 2 * kCardPadPx;
  const int32_t ch = height - 2 * kCardPadPx;
  const TextTier *tiers[2] = {&kLarge, &kCompact};
  for (int tier = 0; tier < 2; ++tier) {
    for (int with_title = 1; with_title >= 0; --with_title) {
      for (int with_status = 1; with_status >= 0; --with_status) {
        if (fits_text(*tiers[tier], cw, ch, with_title != 0, with_status != 0)) {
          Plan plan;
          plan.form = Form::kText;
          plan.compact = tier == 1;
          plan.title = with_title != 0;
          plan.status = with_status != 0;
          return plan;
        }
      }
    }
  }
  Plan plan;
  plan.form = Form::kLed;
  plan.title = false;
  plan.status = false;
  int32_t d = cw < ch ? cw : ch;
  d = d > kLedMaxPx ? kLedMaxPx : d;
  plan.led_px = d < kLedMinPx ? kLedMinPx : d;
  return plan;
}

}  // namespace lv_canivore
