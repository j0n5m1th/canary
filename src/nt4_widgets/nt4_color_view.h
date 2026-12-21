#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_color_view.h"

// LVColorView bound to an NT4 topic that can be either of Elastic's two
// color widgets, auto-detected from the topic's wire type (same
// double-then-int-fallback spirit as NT4NumericKeyValue, just string-
// then-int here):
//
//  - a string topic holding a "#RRGGBB" hex color -- Elastic's "Single
//    Color View", any color a publisher wants.
//  - an int topic holding a small state number (0-3) -- Elastic's
//    "Multi Color View", mapped through a fixed universal palette (see
//    widgets/lv_color_view_format.h's palette_slot_for_state()) rather
//    than a per-widget configurable one. A configurable N-color palette
//    would need its own array-typed WidgetDescriptor field (and a
//    matching custom-page wire representation) for what's a fairly
//    narrow use case; the fixed palette covers "a handful of named
//    states, each a theme color" without that added surface, and can
//    grow into a configurable one later if a real need for more than
//    four states shows up.
//
// Shows a neutral gray "pending" indicator -- not a guessed color --
// until the topic's first value arrives, same convention (and same
// inherit-rather-than-compose shape, to reach the protected
// invalidate_cached_color() hook) as NT4BooleanBox.
class NT4ColorView : public LVColorView {
public:
  using Options = NT4WidgetOptions;

  NT4ColorView(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // Call once per main-loop iteration. A no-op on most calls once
  // gate_'s rate limiter has fired once -- see that member's doc
  // comment (poll_rate_limiter.h) for why.
  void poll();

private:
  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;

  // Track which palette slot was last applied (if any) so we can
  // re-apply it when the theme accent changes.
  bool last_was_slot_ = false;
  int8_t last_slot_ = -1;
  uint32_t theme_generation_ = 0;
};
