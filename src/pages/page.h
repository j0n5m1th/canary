#pragma once

// Static description of a page's widget layout: which widget renders which topic, and where it
// sits in the page's grid. Pure data, so a built-in page (a `const PageDescriptor` in flash) and a
// custom page (the same struct, filled at runtime by page_loader.cpp) share one activation path.

#include <cstddef>
#include <cstdint>

#include "can_status.h"
#include "canivore_status.h"
#include "widgets/local_providers.h"
#include "channel_status.h"
#include "readout.h"

// Max widgets on any one page. Bounds both PageDescriptor::widget_count
// and, by construction, how many topics a page's activation subscribes
// to at once -- keeping a single page's footprint well under
// NT4_MAX_SUBSCRIPTIONS (see nt4/nt4_subscriptions.h) even though the
// page set as a whole can describe far more topics than that.
#define PAGE_MAX_WIDGETS 9

// A derived-field accessor for WidgetType::kNT4ControlWordBoolBox, e.g.
// control_word_is_enabled(). See wpilib/control_word.h and
// nt4_widgets/nt4_control_word_bool_box.h.
using ControlWordFieldAccessor = bool (*)(uint64_t word);

// One entry per widget type the page manager knows how to instantiate, generated from
// pages/widget_types.def (one line per type, in this order). To add a widget kind, add a line there
// and a create_<enumerator>() function in widget_factory.cpp; see docs/developing.md.
enum class WidgetType {
#define WIDGET_TYPE(enumerator, widget_class, owns_long_press) enumerator,
#include "pages/widget_types.def"
#undef WIDGET_TYPE
};

// How many widget types there are (the .def file's line count).
enum : size_t {
  kWidgetTypeCount = 0
#define WIDGET_TYPE(enumerator, widget_class, owns_long_press) +1
#include "pages/widget_types.def"
#undef WIDGET_TYPE
};

// Whether a hold on a widget of this kind is the widget's own, not the System menu's (the third
// column of widget_types.def: the kinds that act on a touch). Constant data in flash; a new kind
// must say which in its .def line.
inline constexpr bool kWidgetTypeOwnsLongPress[] = {
#define WIDGET_TYPE(enumerator, widget_class, owns_long_press) owns_long_press,
#include "pages/widget_types.def"
#undef WIDGET_TYPE
};
static_assert(sizeof(kWidgetTypeOwnsLongPress) / sizeof(kWidgetTypeOwnsLongPress[0]) ==
                  kWidgetTypeCount,
              "one owns_long_press flag per line of widget_types.def");

constexpr bool widget_type_owns_long_press(WidgetType type) {
  return kWidgetTypeOwnsLongPress[static_cast<size_t>(type)];
}

// A widget's position is a grid cell, matching the LV_LAYOUT_GRID model
// used for every page: (col, row) is
// the cell's top-left, (col_span, row_span) how many cells it covers.
struct WidgetDescriptor {
  const char *topic;  // NT4 topic name, e.g. "/DriverStation/IsRedAlliance".
                      // Unused (nullptr) for local widgets.
  const char *label;  // Key label shown next to the value.
  WidgetType type;
  uint8_t col;
  uint8_t row;
  uint8_t col_span;
  uint8_t row_span;
  LocalKeyValueProvider provider;               // Only meaningful when type ==
                                                // kLocalKeyValue.
  ControlWordFieldAccessor control_word_field;  // Only meaningful when
                                                // type ==
                                                // kNT4ControlWordBoolBox.
  double min_value = 0.0;                       // Only meaningful when type == kNT4NumberBar
                                                // or kNT4RadialGauge -- the bar/arc's lower
                                                // bound. (kNT4VoltageView has its own fixed
                                                // range instead; see nt4_voltage_view.cpp.)
  double max_value = 100.0;                     // Only meaningful when type == kNT4NumberBar
                                                // or kNT4RadialGauge -- the bar/arc's upper
                                                // bound.
  can_status_provider_t can_status_provider = nullptr;  // kLocalCanStatus only.
  bool wrap_value = false;     // kLocalKeyValue only: a value too long for one line
                               // continues on a second line instead of ending in
                               // "..." (see LVPolledKeyValue).
  bool compact_text = false;   // kLocalKeyValue only: key and value in the small
                               // 14 px font, so a wrapped value needs fewer lines
                               // than a row can hold (the diagnostics page).
  int8_t decimals = -1;        // A custom page's Decimals: digits after the point for a
                               // numeric, number bar or radial gauge reading; -1 = the
                               // widget's own default.
  bool invert = false;         // A custom page's Invert, for a boolean: true is the bad state
                               // (the LED's two colors swap).
  const char *unit = nullptr;  // A custom page's Unit, appended to such a reading
                               // (nullptr or "" = none). Points into the page's own storage.
  LocalDoubleProvider double_provider = nullptr;  // kNT4VoltageView / kNT4BandwidthView read this
                                                  // instead of `topic` when set (then `topic` is
                                                  // nullptr and nothing is subscribed).
  LocalBoolProvider bool_provider = nullptr;      // kNT4BooleanBox: the same, for a flag.
  const char *live_text = nullptr;  // kCameraStream: the stream URL, a string the page's owner
                                    // (camera_pages.cpp) keeps current; read live, never a topic.
  channel_status_provider_t channel_status_provider = nullptr;    // kLocalChannelStatus only.
  readout_provider_t readout_provider = nullptr;                  // kLocalReadout only.
  canivore_status_provider_t canivore_status_provider = nullptr;  // kLocalCanivoreStatus only.
  // (Ordered after the small members so they pack with the bools above.)
};

// One widget's grid cell in a page's alternative portrait layout -- the
// same four fields as WidgetDescriptor's own placement.
struct GridCell {
  uint8_t col;
  uint8_t row;
  uint8_t col_span;
  uint8_t row_span;
};

// A page: a selectable key, its grid dimensions, and its widgets (a static array for a built-in
// page, parsed NT4 data for a custom one).
//
// The widgets' own col/row/span place them for landscape. portrait_cells, when set, holds one
// GridCell per widget (same order) on a portrait_grid_cols x portrait_grid_rows grid; the page
// manager moves the existing widgets between layouts on rotation (no rebuild or resubscribe).
// Without it a page uses one layout in both orientations.
//
// A hidden page is never a swipe target and has no page-indicator position: it is reached only by
// name (an ActivePage topic, or the System menu for diagnostics). Built-in: diagnostics,
// SafeAreaCalib and Connecting.
struct PageDescriptor {
  const char *key;  // Selector value matched against the active-page NT4
                    // topic's string value, e.g. "FMS".
  uint8_t grid_cols;
  uint8_t grid_rows;
  const WidgetDescriptor *widgets;
  uint8_t widget_count;  // <= PAGE_MAX_WIDGETS.
  uint8_t portrait_grid_cols = 0;
  uint8_t portrait_grid_rows = 0;
  const GridCell *portrait_cells = nullptr;
  bool hidden = false;

  // How many of `widgets` a page shows: widget_count, capped at PAGE_MAX_WIDGETS (a longer
  // descriptor shows its first PAGE_MAX_WIDGETS). Every scan over a page's widgets uses this.
  uint8_t usable_widget_count() const {
    return widget_count < PAGE_MAX_WIDGETS ? widget_count : PAGE_MAX_WIDGETS;
  }

  bool has_widget_type(WidgetType type) const {
    for (uint8_t i = 0; i < usable_widget_count(); ++i) {
      if (widgets[i].type == type) {
        return true;
      }
    }
    return false;
  }
};
