#pragma once

// Pure, LVGL-free decode logic for LVColorView's two NT4 bindings (see
// nt4_widgets/nt4_color_view.h): a hex color string ("Single Color View")
// and a small fixed enum-to-color palette ("Multi Color View"). Kept
// separate so both are unit-testable without a running LVGL context --
// see tests/widgets/test_lv_color_view_format.cpp.

#include <cstddef>
#include <cstdint>

namespace lv_color_view {

// Parses a "#RRGGBB" (or "#RRGGBBAA", trailing alpha ignored -- NT4 has
// no alpha channel of its own, but accepting it rather than rejecting it
// outright is friendlier to a robot program that already has 8-digit
// hex colors lying around for some other purpose) string into a packed
// 0xRRGGBB value. Returns false (out_rgb left untouched) for anything
// else: no leading '#', wrong length, or a non-hex-digit character.
inline bool parse_hex_color(const char *text, uint32_t *out_rgb) {
  if (text == nullptr || out_rgb == nullptr || text[0] != '#') {
    return false;
  }

  size_t length = 0;
  while (text[1 + length] != '\0') {
    ++length;
  }
  if (length != 6 && length != 8) {
    return false;
  }

  uint32_t value = 0;
  for (size_t i = 0; i < 6; ++i) {
    const char c = text[1 + i];
    uint32_t digit;
    if (c >= '0' && c <= '9') {
      digit = static_cast<uint32_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      digit = 10u + static_cast<uint32_t>(c - 'a');
    } else if (c >= 'A' && c <= 'F') {
      digit = 10u + static_cast<uint32_t>(c - 'A');
    } else {
      return false;
    }
    value = (value << 4) | digit;
  }

  *out_rgb = value;
  return true;
}

// A small, fixed "traffic light" palette for a numeric/enum state topic
// (Elastic's "Multi Color View"): state 0 is the theme's "good" color,
// 1 its warning color, 2 its danger color, 3 its info color, and
// anything else falls back to the pending/no-data look. Deliberately a
// fixed universal mapping rather than a per-widget configurable palette
// -- see nt4_widgets/nt4_color_view.h's own comment for why a
// configurable palette isn't worth the added WidgetDescriptor/custom-
// page surface for this rollout.
enum class PaletteSlot { kGood, kWarning, kDanger, kInfo, kPending };

inline PaletteSlot palette_slot_for_state(int64_t state) {
  switch (state) {
    case 0:
      return PaletteSlot::kGood;
    case 1:
      return PaletteSlot::kWarning;
    case 2:
      return PaletteSlot::kDanger;
    case 3:
      return PaletteSlot::kInfo;
    default:
      return PaletteSlot::kPending;
  }
}

}  // namespace lv_color_view
