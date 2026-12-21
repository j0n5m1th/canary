#pragma once

#include <cstdint>

#include "poll_rate_limiter.h"

// The constructor rule for the single-value NT4 widget family (see the NT4 wrappers section of
// docs/internals/widgets.md): a widget's constructor takes its IDENTITY positionally -- parent,
// key, topic, plus any per-kind identity argument (a ControlWord field accessor) -- and every
// optional knob in ONE of the aggregates below, passed by value and defaulted per member. No
// heap, no dynamic init, no positional option list, and no required option: the usual call passes
// nothing (or `{}`) at all. Each widget aliases its aggregate as `Options`, so a call site reads
// `NT4NumberBar(parent, key, topic, {0.0, 100.0, 1})` rather than an eight-parameter line.
//
// What page_manager or a test still changes after construction -- set_unit, set_inverted,
// set_source, set_url_source -- stays a setter on purpose: those apply to a widget already built,
// and converting them to ctor args would only move the same string one call earlier.
//
// The kinds with genuinely different needs keep their own short, identity-only signatures: the
// raw-buffer swerve diagram and field map (parent, topic), the prefix-bound Command button and
// Selectable (parent, key, base path), and the write-back switch/slider pair.

// The shape shared by every single-value wrapper: how often poll() may do its work. See
// kDefaultPollRateLimitMs's own doc comment (poll_rate_limiter.h) for the reasoning.
struct NT4WidgetOptions {
  uint32_t poll_rate_limit_ms = kDefaultPollRateLimitMs;
};

// A numeric readout's shape (NT4DoubleKeyValue, NT4NumericKeyValue): how the reading is printed,
// plus the cadence.
struct NT4NumericOptions {
  // Digits after the decimal point.
  uint8_t decimals = 1;
  uint32_t poll_rate_limit_ms = kDefaultPollRateLimitMs;
};

// The bar/arc family's shape (NT4NumberBar, NT4RadialGauge): the range the bar fills or the arc
// sweeps, the reading's format and the cadence. The defaults match WidgetDescriptor's own
// min_value/max_value, so a page that names no range gets the same bounds either way.
struct NT4GaugeOptions {
  double min_value = 0.0;
  double max_value = 100.0;
  uint8_t decimals = 1;
  // The radial gauge's square footprint in page-grid columns/rows -- 2 (the default), 3 or 4;
  // see LVRadialGauge's own constructor comment. The bar ignores it.
  uint8_t span = 2;
  uint32_t poll_rate_limit_ms = kDefaultPollRateLimitMs;
};
