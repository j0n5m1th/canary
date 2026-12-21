#pragma once

#include <cstdint>

#include "drivers/common/board_gesture.h"

// The System menu: the one entry point to every system-wide action. A long press opens a scrolling list
// (Diagnostics, Restart Robot Code, Reboot Systemcore, Update firmware); each action but Diagnostics is
// confirmed by holding its row. The presentation is system_menu/lv_system_menu.*, the pure logic is
// system_menu_state.h; this file owns the one instance, tells the view what each row may do (from the
// robot state and whether a Systemcore is answering), and carries the actions out.
//
// Also owns the ring that fills under a finger resting toward the long press, so the user sees the menu
// coming.
//
// Flash-resident (not in ld/default_text_excludes.incl). src/app_loop_ui.cpp calls
// system_menu_poll() every main-loop iteration; with no menu, no ring and no finger resting it
// is a couple of flag reads.

// Opens the menu (a no-op if it is already open).
void system_menu_open();

// Closes it back to the page it opened over, unchanged (a no-op if it is not open).
void system_menu_close();

bool system_menu_is_open();

// Once per main-loop iteration, with the time in ms since boot.
void system_menu_poll(uint32_t now_ms);

// Tries to consume a gesture on behalf of the menu: a swipe right backs out of it. Returns true
// when the menu was open and the swipe closed it.
bool system_menu_try_consume_gesture(BoardGesture gesture);
