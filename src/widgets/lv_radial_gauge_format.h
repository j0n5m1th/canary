#pragma once

// Pure, LVGL-free value-mapping logic for LVRadialGauge. Kept separate so
// the exact needle position is unit-testable without a running LVGL
// context -- see tests/widgets/test_lv_radial_gauge_format.cpp. Mirrors
// lv_bar_gauge_format.h's clamp/resolution-mapping shape (a radial gauge
// and a bar are both "a value in [min, max] mapped onto lv_*'s own integer
// range"), kept as its own header rather than shared so each widget's pure
// logic stays independently testable, matching this codebase's usual one-
// format-header-per-widget split (see lv_key_value_format.h).

#include <cstdint>

#include "range_clamp.h"

namespace lv_radial_gauge {

// Clamps value into [min_value, max_value] (a degenerate range gives min_value): the shared
// range_clamp::clamp, under this namespace so callers keep writing clamp().
using range_clamp::clamp;

// lv_arc's own range is integer (int32_t); every LVRadialGauge instead
// always ranges its underlying lv_arc over [0, kArcResolution] and maps
// the real value's fraction of [min_value, max_value] onto that fixed
// integer scale, independent of the real range's own units or width --
// same reasoning as lv_bar_gauge_format.h's kBarResolution.
constexpr int32_t kArcResolution = 1000;

inline int32_t to_arc_value(double value, double min_value, double max_value) {
  if (max_value <= min_value) {
    return 0;
  }
  const double clamped = clamp(value, min_value, max_value);
  const double fraction = (clamped - min_value) / (max_value - min_value);
  return static_cast<int32_t>(fraction * kArcResolution + 0.5);
}

// Maps a radial gauge's square page-grid span (2, 3, or 4) to
// the arc's own pixel diameter, so a gauge published wider actually
// renders bigger instead of staying a fixed size inside a much larger
// card. Linear in span (36px per step) since the card itself scales the
// same way (docs/nt4-api.md, "Standard widget sizes"). Any other span
// (a custom page may publish 1-8) gets the 2-span size.
inline int32_t arc_diameter_for_span(int span) {
  switch (span) {
    case 3:
      return 92;
    case 4:
      return 128;
    case 2:
    default:
      return 56;
  }
}

// ---- Sizing to the card (LVRadialGauge follows its own pixel size, so a custom page can give it any
// footprint; the span it is built with only sets the arc until the page manager sizes the card). ----

constexpr int32_t kKeyLinePx = 23;  // Montserrat 20
constexpr int32_t kRowGapPx = 2;
constexpr int32_t kMinArcPx = 20;
constexpr int32_t kMaxArcPx = 220;
constexpr int32_t kMinKeyCardPx = 36;  // a card narrower than this has no room for a key
// A key that does not fit even in the small font is cut to "..." when the card is at least this wide
// (room for a few letters); on a narrower card it is dropped rather than clipped to a stub.
constexpr int32_t kMinTruncatedKeyCardPx = 72;
constexpr int32_t kMinArcWithKeyPx = 40;

// Which font the reading inside an arc of a given diameter gets: 0 none, 1 Montserrat 14, 2 16, 3 24, 4 28.
inline int value_tier_for_diameter(int32_t d) {
  if (d >= 112)
    return 4;
  if (d >= 72)
    return 3;
  if (d >= 44)
    return 2;
  if (d >= 30)
    return 1;
  return 0;
}

struct Plan {
  int32_t diameter = 56;
  bool show_key = true;
  bool small_key = false;  // the key is set in the small font because the normal one is too wide
  int value_tier = 3;

  bool operator==(const Plan &o) const {
    return diameter == o.diameter && show_key == o.show_key && small_key == o.small_key &&
           value_tier == o.value_tier;
  }
  bool operator!=(const Plan &o) const {
    return !(*this == o);
  }
};

// The largest arc that fits cw x ch, with the key above it when that leaves an arc worth drawing.
// `key_w` is the key's width in the normal font and `key_small_w` in the small one (default: the same):
// a key too wide for the card takes the small font, and one that is still too wide ends in "..." (the label
// does that itself) unless the card is too narrow for a few letters, when it is dropped instead.
inline Plan plan(int32_t cw, int32_t ch, int32_t key_w, int32_t key_small_w = -1) {
  if (key_small_w < 0) {
    key_small_w = key_w;
  }
  Plan p;
  const int32_t with_key = (cw < ch - kKeyLinePx - kRowGapPx ? cw : ch - kKeyLinePx - kRowGapPx);
  const int32_t without = cw < ch ? cw : ch;
  p.small_key = key_w > cw;
  const bool key_fits = key_w <= cw || key_small_w <= cw || cw >= kMinTruncatedKeyCardPx;
  p.show_key = cw >= kMinKeyCardPx && key_fits && with_key >= kMinArcWithKeyPx;
  int32_t d = p.show_key ? with_key : without;
  d = d > kMaxArcPx ? kMaxArcPx : (d < kMinArcPx ? kMinArcPx : d);
  p.diameter = d;
  p.value_tier = value_tier_for_diameter(d);
  return p;
}

}  // namespace lv_radial_gauge
