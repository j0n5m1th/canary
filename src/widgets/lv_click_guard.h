#pragma once

#include "lvgl.h"

// LVGL glue for touch_click_guard.h: lets a tappable widget refuse a CLICKED that
// is really the end of a swipe, or the end of a touch that only woke a dark
// screen. See touch_click_guard.h for why both can happen.
//
// Use: call lv_click_guard_attach(obj) once on the object (it records where each
// press on it began), and begin the object's CLICKED handler with
//
//     if (!lv_click_guard_accept(e)) return;
//
// A CLICKED that did not come from the touch pointer (a synthetic
// lv_obj_send_event(), as the host tests send) is always accepted.

// Records the press origin of every press that starts on `obj` (or, with the
// event-bubble flag, on a child of it).
void lv_click_guard_attach(lv_obj_t *obj);

// Whether the CLICKED event `e` may act.
bool lv_click_guard_accept(lv_event_t *e);

// Whether the touch in progress began on a dark screen (see below): for a control that acts on a
// press or a drag rather than on a CLICKED (the number slider), which has no click to judge.
// Always false when there is no dark source.
bool lv_click_guard_touch_is_dark();

// Where "this touch began on a dark screen" comes from: the board layer's
// BoardDisplayPower (board_amoled164.cpp registers it). nullptr (the default,
// and every host build) means the screen is never dark.
using LVClickGuardDarkSource = bool (*)();
void lv_click_guard_set_dark_touch_source(LVClickGuardDarkSource source);
