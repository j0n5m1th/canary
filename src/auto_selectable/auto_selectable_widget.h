#pragma once

#include "lvgl.h"

class LVPolledKeyValue;
class NT4Selectable;

// Builds the Pre-Match page's auto-selectable widget (WidgetType::kNT4AutoSelectable):
// an NT4Selectable on the base path auto_selectable/auto_selectable_discovery.h has latched, or --
// while none has been found -- a card saying so. Lives in its own translation unit,
// apart from page_manager.cpp, because it runs once per page build: that keeps its
// constructors out of the SRAM-resident page manager (see CLAUDE.md).
struct AutoSelectableWidget {
  // Exactly one is non-null, or neither is when the kNoThrow new failed: the page manager
  // records the widget as whichever kind filled its pointer, so no cast is ever needed.
  NT4Selectable *selectable;
  LVPolledKeyValue *card;
};

AutoSelectableWidget auto_selectable_widget_create(lv_obj_t *parent, const char *label);
