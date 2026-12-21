#pragma once

#include "lvgl.h"
#include "pages/page.h"

// Gives a freshly built widget card a "too small" placeholder for when its cell is below the kind's
// minimum size (pages/widget_min_sizes.h): an opaque card laid over the widget -- a warning symbol and, when
// there is room, "Too small" and the minimum -- that appears and disappears as the cell is resized (display
// rotation) without rebuilding anything. It also absorbs taps, so a card too small to read cannot be
// pressed by accident. A kind without a minimum, or an object that is null, is left alone.
//
// Kept out of page_manager.cpp (which runs from SRAM) in its own flash-resident file.
void widget_size_guard_attach(lv_obj_t *root, WidgetType type);

// Test hook: the placeholder overlay on `root`, or nullptr if none was ever needed; and whether it is
// currently showing.
lv_obj_t *widget_size_guard_overlay(lv_obj_t *root);
bool widget_size_guard_showing(lv_obj_t *root);
