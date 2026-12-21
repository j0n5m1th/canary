#pragma once

#include <cstdint>

// Pure, LVGL-free numbers behind the "robot enabled" border (see lv_robot_enabled_border.h): how
// thick it is and how its opacity pulses. Host-tested by
// tests/widgets/test_lv_robot_enabled_border_format.cpp.

namespace lv_robot_enabled_border {

// A thin frame around the whole panel: visible at a glance from across a pit, but narrow enough
// that every widget stays readable inside it.
constexpr int32_t kThicknessPx = 4;

// The panel's physical corner radius for a board whose bezel clearance is `bezel_clearance_px`
// (page_safe_area.h): that clearance is where the curve passes the corner of the content's safe
// square, which for a circular corner is a radius of clearance * sqrt(2) / (sqrt(2) - 1), about 3.4
// times it (28 px for a clearance of 8). An estimate: tune the factor against the real panel.
constexpr int32_t corner_radius_for_bezel(int32_t bezel_clearance_px) {
  return bezel_clearance_px * 7 / 2;
}

// One full pulse (dim -> bright -> dim).
constexpr uint32_t kPeriodMs = 2000;

// The pulse never goes fully dark: a person must always be able to tell the border is on.
constexpr uint8_t kMinOpacity = 48;
constexpr uint8_t kMaxOpacity = 255;

// Opacity is stepped, not continuous: every change invalidates the eight pieces, and the main loop
// polls this tens of thousands of times a second. 8 per step gives about 50 redraws a pulse.
constexpr uint8_t kOpacityStep = 8;

// Opacity (kMinOpacity..kMaxOpacity) `elapsed_ms` after the border was switched on: a triangle
// wave, quantized to kOpacityStep.
inline uint8_t opacity_at(uint32_t elapsed_ms) {
  const uint32_t phase = elapsed_ms % kPeriodMs;
  const uint32_t half = kPeriodMs / 2;
  const uint32_t rising = phase < half ? phase : kPeriodMs - phase;  // 0..half
  const uint32_t span = kMaxOpacity - kMinOpacity;
  uint32_t opacity = kMinOpacity + rising * span / half;
  opacity -= opacity % kOpacityStep;
  if (opacity < kMinOpacity) {
    opacity = kMinOpacity;
  }
  return static_cast<uint8_t>(opacity);
}

}  // namespace lv_robot_enabled_border
