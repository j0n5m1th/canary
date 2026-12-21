#pragma once

#include <cstdint>

// Pure sizing for the Selectable card's one-row (wide) form: how much of the row the key may take.
// Host-tested (tests/widgets/test_lv_adaptive_layouts.cpp); LVSelectableCard applies it.

namespace lv_selectable_layout {

// The least gap kept between the key and what is on the value side, so the two never read as one.
constexpr int32_t kMinGapPx = 16;

// The widest the key label may be on a one-row card `row` px wide (inside the padding and between the
// key and the value side). `key_need` is the key's full width, `body_need` what the value side wants
// (the value's full width, the check / "default" / ring marker, the chevron, and the gaps between).
// The key keeps whatever the value side leaves over (less kMinGapPx), so a long label next to a short
// value gets almost the whole row; when both are long it never drops under two fifths of the row, so a
// long value cannot squeeze it to nothing and the value keeps the rest. It never gets more than it needs.
inline int32_t key_max_width(int32_t row, int32_t key_need, int32_t body_need) {
  const int32_t floor = row * 2 / 5;
  int32_t take = row - body_need - kMinGapPx;
  if (take < floor) {
    take = floor;
  }
  return take < key_need ? take : key_need;
}

}  // namespace lv_selectable_layout
