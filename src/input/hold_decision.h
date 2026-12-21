#pragma once

// May a hold open the System menu here? Decided in one place, asked by both halves of one touch:
// the ring that fills under a resting finger (system_menu.cpp) and the long press that opens the menu
// (gesture_router.cpp), so the ring never fills for a menu that will not open, nor the reverse.
// hold_opens_menu() is pure and header-only (host-tested in tests/input/test_hold_decision.cpp);
// hold_opens_menu_now() gathers the facts from the page manager and the page-modal gate
// (hold_decision.cpp, flash-resident: it runs once per press).
//
// The Robot-contact lock is not a fact here: while it holds, the touchscreen is off (ADR 0007), the
// main loop drops the gesture before the router and the ring clears itself, so no question reaches
// this decision.

// What the page manager and the page-modal gate say about the touch right now.
struct HoldFacts {
  // A modal overlay is open (the System menu, a Selectable's picker, a slider under the finger, the
  // diagnostics page): it owns the touch.
  bool modal_open = false;
  // The touch landed on a widget of a kind that owns a long press (widget_types.def): the widget
  // answers the hold.
  bool on_long_press_owner = false;
  // A live camera view is up: its frames are blitted straight to the panel and would paint over the
  // menu or the ring, so the user swipes to another page first.
  bool camera_view_up = false;
};

// A hold opens the menu (fills the ring and, once long enough, opens it) only when none of the facts
// says someone else owns it.
constexpr bool hold_opens_menu(const HoldFacts &facts) {
  return !facts.modal_open && !facts.on_long_press_owner && !facts.camera_view_up;
}

// The same, for the last touch right now.
bool hold_opens_menu_now();
