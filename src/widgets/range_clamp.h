#pragma once

// The one "clamp a value into [min, max]" the range widgets (bar gauge, radial gauge, number
// slider) share, pure and LVGL-free so it is host-testable.

namespace range_clamp {

// Clamps value into [min_value, max_value]. A degenerate range (max_value <= min_value) clamps
// everything to min_value rather than dividing by zero: callers treat that as "not usefully
// rangeable" and just show the floor.
inline double clamp(double value, double min_value, double max_value) {
  if (max_value <= min_value) {
    return min_value;
  }
  if (value < min_value) {
    return min_value;
  }
  if (value > max_value) {
    return max_value;
  }
  return value;
}

}  // namespace range_clamp
