#pragma once

// Pure, LVGL-free value-to-text/band logic for LVMatchTime. Kept separate
// so the exact countdown text and threshold band are unit-testable
// without a running LVGL context -- see
// tests/widgets/test_lv_match_time_format.cpp.

#include <cstddef>
#include <cstdio>

namespace lv_match_time {

// FRC's own convention (matched by Elastic and every other dashboard):
// a negative match-time value means "there is no match clock running
// right now" (before autonomous starts, or after the match ends), not
// an error -- shown as "--:--" rather than a nonsensical negative
// countdown.
//
// Formats a non-negative value as "M:SS", rounded to the nearest whole
// second. Returns the number of characters written (excluding the NUL
// terminator), or 0 if it didn't fit in out_size.
inline size_t format_seconds(double seconds_remaining, char *out, size_t out_size) {
  int written;
  if (seconds_remaining < 0.0) {
    written = std::snprintf(out, out_size, "--:--");
  } else {
    const int total_seconds = static_cast<int>(seconds_remaining + 0.5);
    const int minutes = total_seconds / 60;
    const int secs = total_seconds % 60;
    written = std::snprintf(out, out_size, "%d:%02d", minutes, secs);
  }
  if (written < 0 || static_cast<size_t>(written) >= out_size) {
    return 0;
  }
  return static_cast<size_t>(written);
}

// Color band for the current countdown: kNormal at 30s or more remaining
// (or no match clock running -- see format_seconds() above), kWarning
// under 30s, kCritical under 15s. Chosen to give a driver a clear heads-
// up well before the match ends, not just a last-second flash.
enum class ThresholdBand { kNormal, kWarning, kCritical };

inline ThresholdBand band_for_seconds(double seconds_remaining) {
  if (seconds_remaining < 0.0) {
    return ThresholdBand::kNormal;
  }
  if (seconds_remaining < 15.0) {
    return ThresholdBand::kCritical;
  }
  if (seconds_remaining < 30.0) {
    return ThresholdBand::kWarning;
  }
  return ThresholdBand::kNormal;
}

}  // namespace lv_match_time
