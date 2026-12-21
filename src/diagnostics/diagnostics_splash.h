#pragma once

#include "lvgl.h"

class LVConnectionSplash;

// Builds the "Connecting" page's one widget, binding the provider that reads
// the candidate rotation and NT4 state (connection_status.cpp, its cold --
// flash-resident -- translation unit, the way auto_selectable_widget_create()
// keeps constructors out of the SRAM-resident page manager; see CLAUDE.md).
// The data itself is the widget's own plain model,
// widgets/lv_connection_splash_format.h.
LVConnectionSplash *connection_splash_create(lv_obj_t *parent);
