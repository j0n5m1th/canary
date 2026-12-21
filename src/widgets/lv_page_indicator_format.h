#pragma once

#include <cstddef>
#include <cstdint>

// Pure, LVGL-free logic behind the transient page indicator (see
// lv_page_indicator.h): how long it stays up, how it fades, how many dots
// it draws, which one is lit, and how a page key is shortened to fit.
// Host-tested by tests/widgets/test_lv_page_indicator_format.cpp.

namespace lv_page_indicator {

// The indicator appears after a page change, holds at full opacity, then
// fades out. Long enough to read a page name once, short enough not to sit
// over live data -- watchOS/Wear OS transient overlays use roughly 1-2 s.
constexpr uint32_t kHoldMs = 1200;
constexpr uint32_t kFadeMs = 300;
constexpr uint32_t kTotalMs = kHoldMs + kFadeMs;

// Opacity is stepped, not continuous: every change invalidates the pill's
// area, and the main loop polls this tens of thousands of times a second.
// 16 per step is a smooth-looking fade for ~300 ms with about 16 redraws.
constexpr uint8_t kOpacityStep = 16;

// Most dots drawn for one tier. A tier with more pages than this (many
// discovered cameras) is drawn with proportionally placed dots instead of
// one per page, so the row never outgrows the panel. At least as many as the built-in swipe row has pages
// (nine), or a swipe would change the name without moving the lit dot; ten dots are 172 px, well inside the
// 280 px portrait panel.
constexpr size_t kMaxDots = 10;

// The swipe tiers are standard / custom / cameras (see src/main.cpp).
constexpr size_t kMaxTiers = 3;

// The longest page name drawn; longer keys end in "...".
constexpr size_t kMaxNameChars = 18;

// Opacity (0-255) `elapsed_ms` after the indicator was shown. 255 through
// the hold, then a linear fade to 0 quantized to kOpacityStep, then 0.
inline uint8_t opacity_at(uint32_t elapsed_ms) {
  if (elapsed_ms < kHoldMs) {
    return 255;
  }
  const uint32_t into_fade = elapsed_ms - kHoldMs;
  if (into_fade >= kFadeMs) {
    return 0;
  }
  const uint32_t linear = 255u - (255u * into_fade) / kFadeMs;
  const uint32_t stepped = (linear / kOpacityStep) * kOpacityStep;
  return static_cast<uint8_t>(stepped);
}

inline bool is_expired(uint32_t elapsed_ms) {
  return elapsed_ms >= kTotalMs;
}

// How many dots to draw for a tier of `page_count` pages: one per page up to
// kMaxDots.
inline size_t dot_count(size_t page_count) {
  return page_count < kMaxDots ? page_count : kMaxDots;
}

// Which of dot_count(page_count) dots is lit for the page at `page_index`.
// One-to-one while every page has its own dot; otherwise spread evenly so
// the first page lights the first dot and the last page the last, and the
// lit dot never moves backwards as the index grows.
inline size_t active_dot(size_t page_index, size_t page_count) {
  if (page_count == 0) {
    return 0;
  }
  const size_t clamped = page_index < page_count ? page_index : page_count - 1;
  if (page_count <= kMaxDots) {
    return clamped;
  }
  return (clamped * (kMaxDots - 1)) / (page_count - 1);
}

// Copies `key` into out (capacity out_size, always NUL-terminated),
// truncating to kMaxNameChars with a trailing "..." when it is longer.
// Truncation is by bytes: page keys are ASCII, and a UTF-8 tail is cut at a
// character boundary rather than mid-sequence.
inline void format_name(const char *key, char *out, size_t out_size) {
  if (out == nullptr || out_size == 0) {
    return;
  }
  if (key == nullptr) {
    out[0] = '\0';
    return;
  }
  size_t length = 0;
  while (key[length] != '\0') {
    ++length;
  }
  const size_t limit = kMaxNameChars < out_size - 1 ? kMaxNameChars : out_size - 1;
  if (length <= limit) {
    for (size_t i = 0; i < length; ++i) {
      out[i] = key[i];
    }
    out[length] = '\0';
    return;
  }
  // Leave room for the ellipsis, then back up off any UTF-8 continuation
  // byte (10xxxxxx) so a multi-byte character is dropped whole.
  size_t keep = limit > 3 ? limit - 3 : 0;
  while (keep > 0 && (static_cast<uint8_t>(key[keep]) & 0xC0) == 0x80) {
    --keep;
  }
  for (size_t i = 0; i < keep; ++i) {
    out[i] = key[i];
  }
  size_t pos = keep;
  for (size_t i = 0; i < 3 && pos < out_size - 1; ++i) {
    out[pos++] = '.';
  }
  out[pos] = '\0';
}

}  // namespace lv_page_indicator
