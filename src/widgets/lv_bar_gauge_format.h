#pragma once

// Pure, LVGL-free value-mapping logic for LVBarGauge. Kept separate so the
// exact bar position and threshold-band decision are unit-testable without
// a running LVGL context -- see tests/widgets/test_lv_bar_gauge_format.cpp.

#include <cstdint>

#include "range_clamp.h"

namespace lv_bar_gauge {

// Clamps value into [min_value, max_value] (a degenerate range gives min_value): the shared
// range_clamp::clamp, under this namespace so callers keep writing clamp().
using range_clamp::clamp;

// lv_bar's own range is integer (int32_t), which would truncate a
// widget's real-world range to whole units -- e.g. a 0..1 topic could
// only ever show fully empty or fully full. Every LVBarGauge instead
// always ranges its underlying lv_bar over [0, kBarResolution] and maps
// the real value's fraction of [min_value, max_value] onto that fixed
// integer scale, independent of the real range's own units or width.
constexpr int32_t kBarResolution = 1000;

inline int32_t to_bar_value(double value, double min_value, double max_value) {
  if (max_value <= min_value) {
    return 0;
  }
  const double clamped = clamp(value, min_value, max_value);
  const double fraction = (clamped - min_value) / (max_value - min_value);
  return static_cast<int32_t>(fraction * kBarResolution + 0.5);
}

// Good/warning/danger banding shared by any bar-shaped widget that wants
// threshold coloring (e.g. NT4VoltageView) rather than one fixed color.
// Ascending thresholds compared against the raw (unclamped) value: >=
// warn_below is "good", [danger_below, warn_below) is "warning", below
// danger_below is "danger". A caller that never wants banding (e.g.
// NT4NumberBar) simply never calls into this at all -- see
// LVBarGauge::set_thresholds().
enum class ThresholdBand { kGood, kWarning, kDanger };

inline ThresholdBand band_for_value(double value, double warn_below, double danger_below) {
  if (value < danger_below) {
    return ThresholdBand::kDanger;
  }
  if (value < warn_below) {
    return ThresholdBand::kWarning;
  }
  return ThresholdBand::kGood;
}

// The mirror-image banding for a value where HIGH is the bad direction
// (e.g. FRC radio bandwidth usage against a ~5 Mbps budget -- see
// nt4_widgets/nt4_bandwidth_view.h): value > danger_above is "danger",
// (warn_above, danger_above] is "warning", <= warn_above is "good".
// Same inclusive-on-the-good-side boundary convention as band_for_value():
// a value exactly at a threshold belongs to the band on the good side of
// it, not the bad side -- the exact mirror of band_for_value(), where
// value == warn_below is "good" and value == danger_below is "warning".
inline ThresholdBand band_for_value_high_is_bad(double value, double warn_above,
                                                double danger_above) {
  if (value > danger_above) {
    return ThresholdBand::kDanger;
  }
  if (value > warn_above) {
    return ThresholdBand::kWarning;
  }
  return ThresholdBand::kGood;
}

}  // namespace lv_bar_gauge
