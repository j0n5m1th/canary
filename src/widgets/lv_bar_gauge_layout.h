#pragma once

#include <cstdint>

// (kNeedNormalPx is deliberately the built-in Overview/Radio battery and bandwidth cards' own content height.)
// Pure sizing decisions for LVBarGauge (the voltage view, number bar and bandwidth view), host-tested by
// tests/widgets/test_lv_adaptive_layouts.cpp. The standard footprint (a header row, key left and value
// right, over a 10 px bar) is unchanged; everything else follows the card's pixel size:
//   - short card (under ~42 px): the compact tier, small fonts and a thinner bar, so header and bar both fit;
//   - narrow card: the value keeps its room and the key shortens, then drops (value over the bar);
//   - tall card (about 100 px): a thicker bar; tall AND narrow: a vertical bar, key and value above it.
// Widths are natural widths of the texts in the normal fonts (key Montserrat 20, value 24).

namespace lv_bar_gauge_layout {

enum class Form : uint8_t {
  kHeaderRow,       // key left, value right, over a horizontal bar
  kHeaderShortKey,  // the same with the key shortened ("...")
  kValueOnly,       // no key: the value (right-aligned) over the bar
  kVertical,        // key and value stacked above a vertical bar
};

struct Plan {
  Form form = Form::kHeaderRow;
  bool compact = false;    // small fonts (16 pt) for key and value
  bool show_key = true;    // false: the key is not drawn
  bool show_value = true;  // false: only the bar (a strip too narrow for even the smallest number)
  int32_t bar_px = 10;     // the bar's thickness
  int32_t key_w = 0;       // kHeaderShortKey: the key's width

  bool operator==(const Plan &o) const {
    return form == o.form && compact == o.compact && show_key == o.show_key &&
           show_value == o.show_value && bar_px == o.bar_px && key_w == o.key_w;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

constexpr int32_t kGapPx = 6;
constexpr int32_t kMinKeyPx = 40;
constexpr int32_t kStandardBarPx = 10;
constexpr int32_t kCompactBarPx = 8;
constexpr int32_t kNeedNormalPx =
    34;  // the built-in pages' 40 px cards (34 px inside) keep the normal tier
constexpr int32_t kTallPx = 100;
constexpr int32_t kVerticalMinPx = 90;  // a vertical bar needs at least this height ...
constexpr int32_t kMaxBarPx = 36;
constexpr int32_t kMinVerticalKeyPx = 36;  // ... and a key at least this wide beside it

inline int32_t clamp_bar(int32_t v) {
  return v < kStandardBarPx ? kStandardBarPx : (v > kMaxBarPx ? kMaxBarPx : v);
}

inline Plan plan(int32_t cw, int32_t ch, int32_t key_w, int32_t value_w) {
  Plan p;
  if (ch >= kVerticalMinPx && ch >= cw * 3 / 2) {
    p.form = Form::kVertical;
    p.show_key = cw >= kMinVerticalKeyPx;
    p.compact = value_w > cw;
    p.show_value = value_w * 7 / 12 <= cw;  // the 16 pt reading, else nothing
    p.bar_px = clamp_bar(cw / 2);
    return p;
  }

  const bool short_card = ch < kNeedNormalPx;
  p.bar_px =
      ch >= kTallPx ? clamp_bar((ch - 30) / 3) : (short_card ? kCompactBarPx : kStandardBarPx);

  // Normal fonts first, then compact when the card is short or nothing fits.
  for (int tier = 0; tier < 2; ++tier) {
    const bool compact = tier == 1 || short_card;
    const int32_t kw = compact ? key_w * 4 / 5 : key_w;
    const int32_t vw = compact ? value_w * 2 / 3 : value_w;
    if (kw + vw + kGapPx <= cw) {
      p.form = Form::kHeaderRow;
      p.compact = compact;
      return p;
    }
    if (vw + kGapPx + kMinKeyPx <= cw) {
      p.form = Form::kHeaderShortKey;
      p.compact = compact;
      p.key_w = cw - vw - kGapPx;
      return p;
    }
  }
  p.form = Form::kValueOnly;
  p.compact = true;
  p.show_key = false;
  return p;
}

}  // namespace lv_bar_gauge_layout
