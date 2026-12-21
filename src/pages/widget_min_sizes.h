#pragma once

#include <cstdint>

#include "pages/page.h"

// The smallest card (outer pixels, the cell a widget's declared span works out to) each custom-page widget
// kind is drawn in. A smaller cell shows a "too small" placeholder over the card instead of a clipped label
// (widget_size_guard.cpp); the page and its other widgets are unaffected, and the card returns on its own
// when the cell grows (a rotation, a different grid).
//
// These are measured against the layouts in widgets/lv_*_layout.h: below them nothing meaningful is left
// (no readable number, no LED, no arc). docs/nt4-api.md's "Minimum sizes" table repeats this table, and
// tests/scripts/test_min_sizes_doc.py fails if the two drift apart -- so keep the one-entry-per-line shape:
//   {WidgetType::kXxx, "wire name", min_w, min_h, min_long, alt_w, alt_h}
// `min_long` is a floor on the card's LONGER side (0 = none): a strip of five LEDs needs ~62 px along it
// but only ~20 across. `alt_w` x `alt_h` (0 = none) is a second rectangle that is also big enough, for a card
// whose useful shapes are not one rectangle: a pose reads as three stacked lines in a tall card (64 x 52)
// or as one line in a short wide one (160 x 26).

struct WidgetMinSize {
  WidgetType type;
  const char *name;  // the custom-page WidgetType override string
  int32_t min_w;
  int32_t min_h;
  int32_t min_long;
  int32_t alt_w;
  int32_t alt_h;
};

inline constexpr WidgetMinSize kWidgetMinSizes[] = {
    {WidgetType::kNT4Pose2d, "pose2d", 64, 52, 0, 160, 26},
    {WidgetType::kNT4NumericKeyValue, "numeric", 48, 26, 0, 0, 0},
    {WidgetType::kNT4StringKeyValue, "string", 48, 26, 0, 0, 0},
    {WidgetType::kNT4BooleanBox, "boolean", 24, 24, 0, 0, 0},
    {WidgetType::kNT4ColorView, "color_view", 24, 24, 0, 0, 0},
    {WidgetType::kNT4VoltageView, "voltage_view", 24, 24, 0, 0, 0},
    {WidgetType::kNT4NumberBar, "number_bar", 24, 24, 0, 0, 0},
    {WidgetType::kNT4RadialGauge, "radial_gauge", 26, 26, 0, 0, 0},
    {WidgetType::kNT4MatchTime, "match_time", 40, 26, 0, 0, 0},
    {WidgetType::kNT4CommandButton, "command_button", 56, 26, 0, 0, 0},
    {WidgetType::kNT4Selectable, "selectable", 96, 26, 0, 0, 0},
    {WidgetType::kNT4ButtonGroup, "button_group", 100, 30, 0, 0, 0},
    {WidgetType::kNT4ToggleSwitch, "toggle_switch", 40, 24, 0, 0, 0},
    {WidgetType::kNT4NumberSlider, "number_slider", 48, 26, 0, 26, 90},
    {WidgetType::kLocalCanStatus, "can_status", 20, 20, 62, 0, 0},
    {WidgetType::kLocalCanivoreStatus, "canivore", 20, 20, 0, 0, 0},
    {WidgetType::kLocalChannelStatus, "channel_status", 60, 30, 0, 0, 0},
    {WidgetType::kLocalReadout, "readout", 90, 24, 0, 0, 0},
};

// The entry for `type`, or nullptr for a kind with no minimum (built-in-only widgets, whole-page widgets).
inline const WidgetMinSize *widget_min_size(WidgetType type) {
  for (const WidgetMinSize &entry : kWidgetMinSizes) {
    if (entry.type == type) {
      return &entry;
    }
  }
  return nullptr;
}

// Whether a w x h card is below the kind's minimum.
inline bool widget_too_small(const WidgetMinSize &min, int32_t w, int32_t h) {
  const int32_t longer = w > h ? w : h;
  if (w >= min.min_w && h >= min.min_h && longer >= min.min_long) {
    return false;
  }
  return !(min.alt_w > 0 && w >= min.alt_w && h >= min.alt_h);
}
