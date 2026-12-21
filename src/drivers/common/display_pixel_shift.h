#pragma once

#include <cstddef>
#include <cstdint>

// Pure, hardware-free burn-in mitigation for the AMOLED panel: the whole UI
// is nudged a couple of pixels, in a slow orbit, so no lit pixel stays lit at
// exactly the same place for hours. Host-tested by
// tests/drivers/common/test_display_pixel_shift.cpp.
//
// Static elements (card edges, the green accent, text baselines) are exactly
// what burns in. A shift of 1-2 px is invisible to a viewer at 326 PPI
// (about 0.15 mm) but spreads the wear across a few pixel columns and rows.
// It is applied to the page container (page_manager.cpp), whose content is
// already inset from the panel edge by PAGE_MANAGER_SAFE_AREA_INSET_PX, so a
// shifted page never reaches the rounded corners.

struct PixelShiftOffset {
  int8_t dx;
  int8_t dy;
};

// How far the UI moves from its rest position, at most, on each axis.
constexpr int32_t kPixelShiftAmplitudePx = 2;

// How long it rests at one offset before stepping to the next. Slow enough
// that the move is never seen happening, frequent enough to matter over a
// day. Each step redraws the whole page, so it is also not made more often
// than needed.
constexpr uint32_t kPixelShiftIntervalMs = 120000;

// The orbit: center, then once around the square of side 2*amplitude. Eight
// outer positions plus the center; every position is at most
// kPixelShiftAmplitudePx from rest on both axes.
constexpr size_t kPixelShiftStepCount = 9;

// The offset for step `step` (any value; it wraps).
inline PixelShiftOffset pixel_shift_for_step(uint32_t step) {
  constexpr int8_t a = static_cast<int8_t>(kPixelShiftAmplitudePx);
  static constexpr PixelShiftOffset kOrbit[kPixelShiftStepCount] = {
      {0, 0}, {a, 0}, {a, a}, {0, a}, {-a, a}, {-a, 0}, {-a, -a}, {0, -a}, {a, -a},
  };
  return kOrbit[step % kPixelShiftStepCount];
}

// Which step applies `elapsed_ms` after the shifter started.
inline uint32_t pixel_shift_step_at(uint32_t elapsed_ms) {
  return elapsed_ms / kPixelShiftIntervalMs;
}
