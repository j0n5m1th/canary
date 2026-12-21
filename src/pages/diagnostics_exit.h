#pragma once

#include "drivers/common/board_gesture.h"

// The way out of the diagnostics page: an X in its corner (widgets/lv_exit_button.h) and a swipe right.
// The page has no other chrome and the System menu is not reachable from it, so while it is on screen
// this registers as a modal (widgets/page_modal.h): page swipes do nothing and a long press does not
// open the menu. The X shows whenever the diagnostics page is on screen, however it got there.
//
// Flash-resident glue (not in ld/default_text_excludes.incl); src/app_loop_ui.cpp calls
// diagnostics_exit_poll() every main-loop iteration, which is one counter compare unless the page
// changed.

// Shows or hides the X to match the page on screen.
void diagnostics_exit_poll();

// Tries to consume a gesture on behalf of the page: a swipe right leaves it. Returns true when the
// page was up and the swipe closed it.
bool diagnostics_exit_try_consume_gesture(BoardGesture gesture);
