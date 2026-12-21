#pragma once

#include <cstdint>

// Pure sizing decisions for an adaptive key/value card (LVKeyValue's kAdaptive layout, used by the
// custom-page numeric and string kinds), host-tested by tests/widgets/test_lv_key_value_layout.cpp.
//
// A key/value card is "key ........ value" in one row when it is wide enough, which is every
// footprint today's custom pages use. The cases the row cannot serve:
//   - too narrow for both: the VALUE is what matters, so it keeps its room and the key shortens
//     (ending in "...") down to a minimum, then moves above the value (stacked) when the card is
//     tall enough, and is dropped (value only) when it is not;
//   - tall: the row would float in a big card, so key over value, centered, with a larger value.
// Widths are the natural widths of the texts in the normal fonts (key Montserrat 20, value 24).

namespace lv_key_value_layout {

enum class Form : uint8_t {
  kRow,          // key left, value right, both whole
  kRowShortKey,  // key left shortened with "...", value whole
  kStacked,      // key (small) above the value, centered
  kValueOnly,    // the value alone
};

struct Plan {
  Form form = Form::kRow;
  bool small_value =
      false;                // stacked / value only: the small font, for a value wider than the card
  bool tiny_value = false;  // ... and the smallest font (14 pt), for a value wider still
  bool big_value = false;   // stacked / value only: the larger font, for a roomy card

  bool operator==(const Plan &o) const {
    return form == o.form && small_value == o.small_value && tiny_value == o.tiny_value &&
           big_value == o.big_value;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

constexpr int32_t kGapPx = 6;
constexpr int32_t kMinKeyPx = 40;  // a key narrower than this is not worth showing beside the value
constexpr int32_t kTallPx = 100;   // at least this tall: stack key over value
constexpr int32_t kStackedNeedPx = 48;  // key (small, 18) + value (24 pt, 28) + a little air
constexpr int32_t kBigNeedPx = 64;      // the larger value font (28 pt, 32) over the small key
// Fonts: value 24 pt -> 28 pt is x7/6; 24 -> 16 is x2/3.
constexpr int32_t kBigNum = 7;
constexpr int32_t kBigDen = 6;
constexpr int32_t kSmallNum = 2;
constexpr int32_t kSmallDen = 3;
constexpr int32_t kTinyNum = 7;  // 24 -> 14 pt
constexpr int32_t kTinyDen = 12;

inline Plan plan(int32_t cw, int32_t ch, int32_t key_w, int32_t value_w) {
  Plan p;
  const bool stacked_possible = ch >= kStackedNeedPx;
  auto stacked_like = [&](Form form) {
    p.form = form;
    // Larger value font when it fits the card both ways; the small one when the normal one does not.
    if (ch >= kBigNeedPx && value_w * kBigNum / kBigDen <= cw) {
      p.big_value = true;
    } else if (value_w > cw && value_w * kSmallNum / kSmallDen <= cw) {
      p.small_value = true;
    } else if (value_w > cw && value_w * kTinyNum / kTinyDen <= cw) {
      p.tiny_value = true;
    }
    return p;
  };
  if (ch >= kTallPx) {
    return stacked_like(Form::kStacked);
  }
  if (key_w + value_w + kGapPx <= cw) {
    p.form = Form::kRow;
    return p;
  }
  if (value_w + kGapPx + kMinKeyPx <= cw) {
    p.form = Form::kRowShortKey;
    return p;
  }
  return stacked_like(stacked_possible ? Form::kStacked : Form::kValueOnly);
}

}  // namespace lv_key_value_layout
