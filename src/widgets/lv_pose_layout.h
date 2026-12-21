#pragma once

#include <cstdint>

// Pure sizing decision for the Pose2d card (NT4Pose2d), host-tested by tests/widgets/test_lv_adaptive_layouts.cpp.
// A pose is three numbers, so unlike a one-value card it has a choice of SHAPES as well as fonts and forms:
//   variant  k3Line  "x:3.46 / y:7.89 / rot:90°"  one per line (the standard look)
//            k2Line  "x:3.46  y:7.89 / rot:90°"
//            k1Line  "x:3.46 y:7.89 rot:90°"
//   form     kRow        the key at the left, the reading right-aligned beside it
//            kStacked    the key (small) above the reading
//            kValueOnly  the reading alone (no key)
//   tier     the reading's font: 0 Montserrat 24, 1 20, 2 16, 3 14
// The plan is the first that fits, trying every size and shape WITH the key before any without it (the
// key says which pose this is), the largest font first, the tallest shape first. The text is measured by
// the caller (LVGL in the firmware, a character count in the test), so this header needs no LVGL.

namespace lv_pose_layout {

enum class Variant : uint8_t { k3Line, k2Line, k1Line };
enum class Form : uint8_t { kRow, kStacked, kValueOnly };

constexpr int kTierCount = 4;
constexpr int32_t kGapPx = 6;
constexpr int32_t kStackedKeyLinePx = 18;  // the key in Montserrat 16, above the reading

struct Plan {
  Variant variant = Variant::k3Line;
  Form form = Form::kRow;
  int tier = 0;
  bool truncate = false;  // nothing fit: the smallest one-line reading, ending in "..."

  bool operator==(const Plan &o) const {
    return variant == o.variant && form == o.form && tier == o.tier && truncate == o.truncate;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

struct Size {
  int32_t w = 0;
  int32_t h = 0;
};

// measure(variant, tier) -> the reading's size; key_w is the key's width in the normal (row) font.
template <class Measure>
Plan plan(int32_t cw, int32_t ch, int32_t key_w, Measure measure) {
  const Variant variants[] = {Variant::k3Line, Variant::k2Line, Variant::k1Line};
  for (int tier = 0; tier < kTierCount; ++tier) {
    for (Variant variant : variants) {
      const Size s = measure(variant, tier);
      if (key_w + kGapPx + s.w <= cw && s.h <= ch) {
        return Plan{variant, Form::kRow, tier, false};
      }
      if (s.w <= cw && s.h + kStackedKeyLinePx <= ch) {
        return Plan{variant, Form::kStacked, tier, false};
      }
    }
  }
  for (int tier = 0; tier < kTierCount; ++tier) {
    for (Variant variant : variants) {
      const Size s = measure(variant, tier);
      if (s.w <= cw && s.h <= ch) {
        return Plan{variant, Form::kValueOnly, tier, false};
      }
    }
  }
  return Plan{Variant::k1Line, Form::kValueOnly, kTierCount - 1, true};
}

}  // namespace lv_pose_layout
