#pragma once

#include <cstdint>

// Pure sizing decisions for LVToggleSwitch, host-tested by tests/widgets/test_lv_toggle_switch_layout.cpp.
// Everything follows the card's content size (cw x ch, the card minus its padding):
//   - the standard shape is a row: the key at its natural width on the left, a switch on the right;
//   - when the key does not fit beside the switch it is shortened ("..."), down to kMinKeyPx;
//   - a tall card the row does not fit stacks them: the key over a larger switch, both centered;
//   - when even a shortened key does not fit, the switch alone fills the card, centered.
// The switch is always twice as wide as it is tall (a pill), as large as the card allows up to a limit
// that keeps it a switch and not a banner.

namespace lv_toggle_switch_layout {

enum class Form : uint8_t {
  kRow,         // key left, switch right
  kShortKey,    // the same with the key shortened to `key_w`
  kStacked,     // key above a larger switch, centered
  kSwitchOnly,  // no key: just the switch, centered
};

struct Plan {
  Form form = Form::kRow;
  int32_t key_w = 0;  // kShortKey: the key's width
  int32_t switch_w = 0;
  int32_t switch_h = 0;

  bool operator==(const Plan &o) const {
    return form == o.form && key_w == o.key_w && switch_w == o.switch_w && switch_h == o.switch_h;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

constexpr int32_t kGapPx = 6;
constexpr int32_t kMinKeyPx = 40;
constexpr int32_t kMinSwitchHPx = 14;
constexpr int32_t kRowMaxSwitchHPx = 28;
constexpr int32_t kStackedMaxSwitchHPx = 40;
constexpr int32_t kStackedMinHeightPx = 60;  // a card this tall (content) may stack key over switch

inline int32_t clamp_i(int32_t v, int32_t lo, int32_t hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// key_w is the key's natural width in the normal font, key_line its line height.
inline Plan plan(int32_t cw, int32_t ch, int32_t key_w, int32_t key_line) {
  Plan p;
  const int32_t row_h = clamp_i(ch, kMinSwitchHPx, kRowMaxSwitchHPx);
  const int32_t row_w = row_h * 2;

  // A card too narrow for a switch of its height: shrink the pill to the width.
  if (row_w > cw) {
    p.form = Form::kSwitchOnly;
    p.switch_w = cw > 0 ? cw : 0;
    p.switch_h = p.switch_w / 2;
    return p;
  }

  if (key_w + kGapPx + row_w <= cw) {
    p.form = Form::kRow;
    p.switch_w = row_w;
    p.switch_h = row_h;
    return p;
  }

  if (ch >= kStackedMinHeightPx) {
    const int32_t h = clamp_i(ch - key_line - kGapPx, kMinSwitchHPx, kStackedMaxSwitchHPx);
    int32_t w = h * 2;
    int32_t hh = h;
    if (w > cw) {
      w = cw;
      hh = cw / 2;
    }
    p.form = Form::kStacked;
    p.switch_w = w;
    p.switch_h = hh;
    return p;
  }

  if (kMinKeyPx + kGapPx + row_w <= cw) {
    p.form = Form::kShortKey;
    p.key_w = cw - kGapPx - row_w;
    p.switch_w = row_w;
    p.switch_h = row_h;
    return p;
  }

  p.form = Form::kSwitchOnly;
  p.switch_h = row_h;
  p.switch_w = row_w;
  return p;
}

}  // namespace lv_toggle_switch_layout
