#pragma once

#include <cstddef>

// The callbacks a widget uses to read a value from one of the board's own sources instead of an NT4
// topic. They live here, with the widgets that take them, so the NT4 widget wrappers need nothing
// from pages/ (pages/page.h includes this to put them in a WidgetDescriptor).

// A value provider for WidgetType::kLocalKeyValue: writes the widget's
// current text into out (NUL-terminated, bounded by out_size) and
// returns whether a value is available. On false the widget keeps its current text, so a provider
// that must not leave an old value up writes "--". See widgets/lv_polled_key_value.h.
using LocalKeyValueProvider = bool (*)(char *out, size_t out_size);

// Value providers for a widget that reads a number or a flag from one of the board's own sources (the
// Systemcore's internal hub, the radio) instead of an NT4 topic: they return whether a value is available
// and write it to *out. Nothing is mirrored into the topic table; the widget asks the source directly, so
// the source is never a name anyone can subscribe to or type into a page. On false NT4BandwidthView
// clears its reading; the voltage view and the boolean box keep theirs.
using LocalDoubleProvider = bool (*)(double *out);
using LocalBoolProvider = bool (*)(bool *out);
