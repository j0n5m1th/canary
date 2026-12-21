#pragma once

#include <cstdint>
#include <cstddef>

// Pure color-parsing and color-math helpers for the accent color feed.
// No NT4, no LVGL, no dependencies beyond standard C++17 and <cstdint>.
// All functions are inline and constexpr-compatible where applicable.

namespace accent_color {

// The default accent color (Canary Yellow, #ffef00) and its darker/lighter variants
// (the same derivation darker()/lighter() give). Changing these changes every golden image.
constexpr uint32_t kDefaultBase = 0xffef00;
constexpr uint32_t kDefaultDark = 0xccc000;
constexpr uint32_t kDefaultLight = 0xfff233;

// Parses a hex color string into a 0xRRGGBB value.
// Accepts exactly 6 hex digits (0-9, a-f, A-F) optionally preceded by '#'.
// Examples: "#ffef00", "FFEF00", "#FF6600" all parse successfully.
// Invalid inputs (nullptr, empty string, wrong length, non-hex characters,
// spaces, "0x" prefix, "##..." etc.) return false and leave *out_rgb untouched.
inline bool parse_hex(const char *text, uint32_t *out_rgb) {
  if (!text || !out_rgb) {
    return false;
  }

  // Skip optional leading '#'
  if (text[0] == '#') {
    text++;
  }

  // Check for exactly 6 hex digits
  const char *p = text;
  for (int i = 0; i < 6; ++i) {
    const char c = *p++;
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) {
      return false;
    }
  }

  // Ensure the string ends after the 6th digit (no trailing characters)
  if (*p != '\0') {
    return false;
  }

  // Parse the 6 hex digits
  uint32_t result = 0;
  for (int i = 0; i < 6; ++i) {
    const char c = *text++;
    result = (result << 4);
    if (c >= '0' && c <= '9') {
      result |= (c - '0');
    } else if (c >= 'a' && c <= 'f') {
      result |= (c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      result |= (c - 'A' + 10);
    }
  }

  *out_rgb = result;
  return true;
}

// Returns a darker variant: each channel c becomes c - c/5 (approximately 80%).
// Edge cases: darker(0x000000) == 0x000000, darker(0xffffff) == 0xcccccc.
inline uint32_t darker(uint32_t rgb) {
  const uint8_t r = (rgb >> 16) & 0xFF;
  const uint8_t g = (rgb >> 8) & 0xFF;
  const uint8_t b = (rgb >> 0) & 0xFF;

  const uint8_t r_dark = r - (r / 5);
  const uint8_t g_dark = g - (g / 5);
  const uint8_t b_dark = b - (b / 5);

  return ((uint32_t)r_dark << 16) | ((uint32_t)g_dark << 8) | (uint32_t)b_dark;
}

// Returns a lighter variant: each channel c becomes c + (255 - c)/5 (approximately 120%).
// Edge cases: lighter(0x000000) == 0x333333, lighter(0xffffff) == 0xffffff.
inline uint32_t lighter(uint32_t rgb) {
  const uint8_t r = (rgb >> 16) & 0xFF;
  const uint8_t g = (rgb >> 8) & 0xFF;
  const uint8_t b = (rgb >> 0) & 0xFF;

  const uint8_t r_light = r + ((255 - r) / 5);
  const uint8_t g_light = g + ((255 - g) / 5);
  const uint8_t b_light = b + ((255 - b) / 5);

  return ((uint32_t)r_light << 16) | ((uint32_t)g_light << 8) | (uint32_t)b_light;
}

// True when text on this background should be dark rather than light (perceived luma
// above ~58%). Keeps text readable on light accents such as the yellow default.
inline bool is_light(uint32_t rgb) {
  const uint32_t r = (rgb >> 16) & 0xFF;
  const uint32_t g = (rgb >> 8) & 0xFF;
  const uint32_t b = rgb & 0xFF;
  return (299 * r + 587 * g + 114 * b) / 1000 > 148;
}

// Resolves the accent color based on the NT4 feed state:
// - have_value=false (topic absent) -> returns kDefaultBase
// - have_value=true but text is nullptr -> returns kDefaultBase
// - have_value=true and text parses successfully -> returns the parsed 0xRRGGBB value
// - have_value=true but text is invalid (empty, wrong format, etc.) -> returns kDefaultBase
inline uint32_t resolve(const char *text, bool have_value) {
  if (!have_value || !text) {
    return kDefaultBase;
  }

  uint32_t rgb;
  if (parse_hex(text, &rgb)) {
    return rgb;
  }

  return kDefaultBase;
}

}  // namespace accent_color
