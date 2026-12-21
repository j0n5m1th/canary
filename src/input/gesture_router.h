#pragma once

#include <cstdint>

#include "drivers/common/board_gesture.h"

// Where a recognized touch gesture goes: the one place that decides what a swipe, a tap and a long
// press do on the board, called once per main-loop iteration with whatever canary_board_poll()
// returned (kNone is a cheap no-op).
//
//  - A swipe right backs out of the System menu or the diagnostics page when one is open.
//  - A long press opens the System menu where hold_opens_menu_now() (input/hold_decision.h) allows: not
//    while a modal is open, over a widget that owns a long press, or over a live camera view. It
//    never navigates.
//  - While a modal overlay is open, and for a moment after it closes, no swipe navigates.
//  - Otherwise a swipe changes page: left/right steps within the tier on screen, up/down steps to the
//    neighboring tier (built-in, custom, cameras), resuming the page last shown there. The request
//    goes out as an ActivePage write and page_manager_poll() acts on it, so a page change lands one
//    page_manager_poll() later.
//
// Lives in its own flash-resident file (not in ld/default_text_excludes.incl): a gesture arrives a
// few times a minute. It is also what the behavioral tests (tests/behavior/) drive, so the firmware
// and the tests take the same route from a finger to a page.
void gesture_router_dispatch(BoardGesture gesture, uint32_t now_ms);

// "tap", "swipe-left", ... for the debug log.
const char *gesture_router_gesture_name(BoardGesture gesture);
