#pragma once

#include <cstdint>

// The swipe animation: when a swipe changes the page, the new page glides in
// from the side the swipe is heading toward. Pure maths and constants, no LVGL,
// so every property of it is host-tested (tests/pages/test_page_transition.cpp).
// The LVGL side (an lv_anim moving the page container) is in
// page_presentation.cpp; the decision of when it runs is in page_manager.cpp.
//
// DIRECTION. A swipe left (finger moving right to left) goes to the next page:
// the content is carried left, so the new page enters from the RIGHT and slides
// left to rest. A swipe right is the exact mirror. Up and down (tier changes) are
// the same on the vertical axis. Left/right (and up/down) are exact mirror images
// of each other at every instant; the tests assert it.
//
// FEEL. A short ease-out: quick at first, settling gently, never overshooting
// (no bounce). Only the incoming page moves -- the outgoing one is already gone --
// so this costs one page, not two, and uses no fades (an opacity change needs an
// extra full-screen buffer in LVGL).

// ---------------------------------------------------------------------------
// MASTER SWITCH (compile time).
//
//   python scripts/build.py --page-transitions off     then reflash
//   (or cmake -DCANARY_PAGE_TRANSITIONS=OFF)
//
// OFF means pages change instantly, as they did before this animation existed.
// The default is ON.
// ---------------------------------------------------------------------------
#ifndef CANARY_PAGE_TRANSITIONS
#define CANARY_PAGE_TRANSITIONS 1
#endif

namespace page_transition {

constexpr bool kEnabled = CANARY_PAGE_TRANSITIONS != 0;

enum class Direction : uint8_t { kNone, kLeft, kRight, kUp, kDown };

// How long the slide takes.
constexpr uint32_t kDurationMs = 220;

// How far the new page starts from its resting place. Short on purpose: every
// animation frame redraws the whole screen, and a short slide reads as a clear
// directional cue without needing many frames. Vertical is shorter because the
// panel is shorter.
constexpr int32_t kHorizontalDistancePx = 64;
constexpr int32_t kVerticalDistancePx = 40;

// A swipe's direction is remembered for this long to be matched with the page
// change it causes (the change lands within a main-loop iteration or two). A
// page change after that is not from a swipe (robot code, a reconnect) and
// doesn't animate.
constexpr uint32_t kHintValidMs = 500;

struct Offset {
  int32_t dx;
  int32_t dy;
};

// Where the new page starts, relative to rest, for a swipe in `direction`.
inline Offset start_offset(Direction direction) {
  switch (direction) {
    case Direction::kLeft:
      return {kHorizontalDistancePx, 0};  // enters from the right
    case Direction::kRight:
      return {-kHorizontalDistancePx, 0};  // enters from the left
    case Direction::kUp:
      return {0, kVerticalDistancePx};  // enters from below
    case Direction::kDown:
      return {0, -kVerticalDistancePx};  // enters from above
    case Direction::kNone:
      break;
  }
  return {0, 0};
}

// Ease-out cubic, in 1/1000ths: how much of the distance has been covered
// (0 at the start, 1000 when finished) `elapsed_ms` in. Monotonic, never above
// 1000, so the page never overshoots its resting place.
inline int32_t progress_permille(uint32_t elapsed_ms) {
  if (elapsed_ms >= kDurationMs) {
    return 1000;
  }
  // t in 0..1000; eased = 1 - (1 - t)^3.
  const int64_t t = static_cast<int64_t>(elapsed_ms) * 1000 / kDurationMs;
  const int64_t remaining = 1000 - t;
  const int64_t eased = 1000 - (remaining * remaining * remaining) / 1000000;
  return static_cast<int32_t>(eased);
}

// The page's offset from rest `elapsed_ms` into a slide.
inline Offset offset_at(Direction direction, uint32_t elapsed_ms) {
  const Offset start = start_offset(direction);
  const int32_t left_to_go = 1000 - progress_permille(elapsed_ms);
  // Symmetric rounding: negate-then-divide would round the two directions
  // differently, so work on the magnitude and restore the sign.
  const auto scaled = [left_to_go](int32_t v) {
    const int32_t magnitude = v < 0 ? -v : v;
    const int32_t part = (magnitude * left_to_go + 500) / 1000;
    return v < 0 ? -part : part;
  };
  return {scaled(start.dx), scaled(start.dy)};
}

inline bool is_finished(uint32_t elapsed_ms) {
  return elapsed_ms >= kDurationMs;
}

}  // namespace page_transition
