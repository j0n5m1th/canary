#pragma once

#include <cstdint>

// Pure sizing decisions for LVCanStatus, host-tested by
// tests/widgets/test_lv_can_status_layout.cpp. Given the card's pixel size it picks
// how the five buses are drawn, so the widget looks right in any grid footprint a
// page gives it: one row of many columns, one column of many rows, or roughly square.
//
// Forms, best first:
//   kColumns  five columns, the bus number over its reading (wide cards)
//   kRows     five rows, the number left and the reading right (tall cards)
//   kLeds     five LEDs, health only (a card too small for text)
// The two text forms come in a large tier (the theme's normal/prominent fonts) and
// a compact tier (its small font), each with or without the title.
//
// The text metrics below are the widest readings ("99.9%", "4 FD") and the line
// heights of Montserrat 20/24 (large) and 16 (compact), with a little slack.

namespace lv_can_status {

enum class Form : uint8_t { kColumns, kRows, kLeds };

struct Plan {
  Form form = Form::kColumns;
  bool compact = false;        // text forms: the small font tier
  bool title = true;           // show the header
  bool leds_vertical = false;  // kLeds: stacked top to bottom instead of left to right
  int32_t led_px = 0;          // kLeds: each LED's side

  bool operator==(const Plan &o) const {
    return form == o.form && compact == o.compact && title == o.title &&
           leds_vertical == o.leds_vertical && led_px == o.led_px;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

constexpr int32_t kCardPadPx = 3;  // lv_theme_canary's card padding, each side
constexpr int32_t kBuses = 5;

// Per-tier text metrics.
struct TextTier {
  int32_t title_line;
  int32_t label_line;
  int32_t value_line;
  int32_t value_width;  // "99.9%"
  int32_t label_width;  // "4 FD"
};
constexpr TextTier kLarge{23, 23, 28, 72, 56};
constexpr TextTier kCompact{18, 18, 18, 50, 34};

constexpr int32_t kTextGapPx = 1;
constexpr int32_t kTitleGapPx = 2;
constexpr int32_t kRowGapPx = 2;  // breathing room added to the tallest line in a row

// LEDs.
constexpr int32_t kLedGapPx = 4;
constexpr int32_t kLedMinPx = 8;
constexpr int32_t kLedMaxPx = 44;
constexpr int32_t kLedTitleLine = 18;  // the title uses the small font beside LEDs
constexpr int32_t kLedTitleMinWidthPx = 36;
// A title is kept only if it costs the LEDs less than this share of their size.
constexpr int32_t kLedTitleMinKeepPct = 75;
constexpr int32_t kLedTitleMinPx = 12;

inline bool fits_columns(const TextTier &t, int32_t cw, int32_t ch, bool title) {
  const int32_t need_h =
      t.label_line + kTextGapPx + t.value_line + (title ? t.title_line + kTitleGapPx : 0);
  return cw / kBuses >= t.value_width && ch >= need_h;
}

inline bool fits_rows(const TextTier &t, int32_t cw, int32_t ch, bool title) {
  const int32_t line = t.label_line > t.value_line ? t.label_line : t.value_line;
  const int32_t need_h = kBuses * (line + kRowGapPx) + (title ? t.title_line + kTitleGapPx : 0);
  // The widget gives the numbers 40% of the width and the readings 60%: each must fit its share.
  const int32_t need_w_labels = t.label_width * 5 / 2;
  const int32_t need_w_values = t.value_width * 5 / 3;
  const int32_t need_w = need_w_labels > need_w_values ? need_w_labels : need_w_values;
  return cw >= need_w && ch >= need_h;
}

// Largest LED side for five LEDs laid along one axis within cw x ch, with `title_h`
// of the height taken by a title above them.
inline int32_t led_side(bool vertical, int32_t cw, int32_t ch, int32_t title_h) {
  const int32_t usable_h = ch - title_h;
  const int32_t along = vertical ? usable_h : cw;
  const int32_t across = vertical ? cw : usable_h;
  int32_t d = (along - (kBuses - 1) * kLedGapPx) / kBuses;
  if (across < d) {
    d = across;
  }
  if (d > kLedMaxPx) {
    d = kLedMaxPx;
  }
  return d < kLedMinPx ? kLedMinPx : d;
}

inline Plan plan_leds(int32_t cw, int32_t ch) {
  Plan plan;
  plan.form = Form::kLeds;
  // Orientation giving the larger LEDs; a tie follows the card's longer side.
  const int32_t row = led_side(false, cw, ch, 0);
  const int32_t col = led_side(true, cw, ch, 0);
  plan.leds_vertical = col > row || (col == row && ch > cw);
  const int32_t without = plan.leds_vertical ? col : row;

  const int32_t with = led_side(plan.leds_vertical, cw, ch, kLedTitleLine + kTitleGapPx);
  const bool title_fits_width = cw >= kLedTitleMinWidthPx;
  plan.title =
      title_fits_width && with >= kLedTitleMinPx && with * 100 >= without * kLedTitleMinKeepPct;
  plan.led_px = plan.title ? with : without;
  return plan;
}

// The best text form that fits, falling back to LEDs when the card is too small for
// any of them. So the declared footprint alone decides between the readout and the
// LED strip.
inline Plan plan_layout(int32_t width, int32_t height) {
  const int32_t cw = width - 2 * kCardPadPx;
  const int32_t ch = height - 2 * kCardPadPx;
  const bool wide = cw >= ch;
  const TextTier *tiers[2] = {&kLarge, &kCompact};
  for (int tier = 0; tier < 2; ++tier) {
    const TextTier &t = *tiers[tier];
    for (int with_title = 1; with_title >= 0; --with_title) {
      const bool title = with_title != 0;
      for (int pass = 0; pass < 2; ++pass) {
        const bool columns = (pass == 0) == wide;
        const bool fits = columns ? fits_columns(t, cw, ch, title) : fits_rows(t, cw, ch, title);
        if (fits) {
          Plan plan;
          plan.form = columns ? Form::kColumns : Form::kRows;
          plan.compact = tier == 1;
          plan.title = title;
          return plan;
        }
      }
    }
  }
  return plan_leds(cw, ch);
}

}  // namespace lv_can_status
