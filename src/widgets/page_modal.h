#pragma once

#include <cstdint>

#include "widgets/selectable_state.h"

// "Is a modal overlay open?" -- the Selectable's picker, the System menu and the diagnostics page's X -- and
// what that means for page navigation: while one is open, EVERY navigation
// gesture (page and tier swipes) is
// ignored, and stays ignored for SelectableLimits::kNavigationHoldoffMs after it
// closes. The touch gesture tracker (drivers/common/touch_gesture.h) is
// independent of LVGL and knows nothing about overlays, so
// input/gesture_router.cpp asks this before it acts on a gesture. See docs/internals/behavior.md PAGE-028.
//
// PageModalState is the pure logic (no LVGL, no clock: every time is passed in),
// host-tested exhaustively in tests/widgets/test_page_modal.cpp. The functions
// below it are the process-wide instance the firmware uses; they live in
// page_modal.cpp, which is flash-resident on purpose (the gesture router is
// SRAM-resident and nearly full: it only pays for the tiny inline test below).

class PageModalState {
public:
  // An overlay opened / closed. Balanced calls from the overlay's owner; a
  // close with none open is ignored (never goes negative), so a destructor
  // that closes an already-closed overlay is harmless.
  void note_opened() {
    if (open_count_ < 255) {
      ++open_count_;
    }
    active_ = true;
    opened_since_check_ = true;
  }

  void note_closed() {
    if (open_count_ > 0) {
      --open_count_;
    }
  }

  bool open() const {
    return open_count_ > 0;
  }

  // True while navigation may be suppressed: an overlay is open, or the
  // hold-off after one closed has not been confirmed expired yet. A cheap
  // flag for the main loop: when it is false nothing needs a clock read.
  bool active() const {
    return active_;
  }

  // Whether navigation must be ignored now. Call once per main-loop pass while
  // active() (and whenever a gesture arrives). Tracks the open/close edge for
  // the hold-off and clears active() once everything is over.
  bool suppress_navigation(uint32_t now_ms) {
    // An overlay that opened and closed again between two checks still
    // owes its hold-off: show the gate the open before the close.
    if (opened_since_check_ && !open()) {
      gate_.update(true, now_ms);
    }
    opened_since_check_ = false;
    gate_.update(open(), now_ms);
    const bool suppressed = gate_.navigation_suppressed(now_ms);
    if (!suppressed && !open()) {
      active_ = false;
    }
    return suppressed;
  }

  // Forget everything (tests; a page manager restart).
  void reset() {
    open_count_ = 0;
    active_ = false;
    opened_since_check_ = false;
    gate_ = SelectableNavigationGate();
  }

private:
  uint8_t open_count_ = 0;
  bool active_ = false;
  bool opened_since_check_ = false;
  SelectableNavigationGate gate_;
};

// ---- the process-wide instance ---------------------------------------------

void page_modal_note_opened();
void page_modal_note_closed();

// Whether any overlay is open right now (today only a Selectable's picker, on
// LVGL's top layer).
bool page_modal_is_open();

// The cheap per-iteration test for the main loop: true while navigation may be
// suppressed (an overlay is open, or its hold-off may still be running).
bool page_modal_active();

// Whether navigation must be ignored right now (see PageModalState).
bool page_modal_suppress_navigation(uint32_t now_ms);

// Resets the instance (tests).
void page_modal_reset();

// One owner's hold on the gate: acquire() counts it open, release() (or the destructor) counts it
// closed, each at most once, so an owner can neither forget its close nor close twice and
// decrement another owner's count. Every writer of the gate (the slider, the picker, the System
// menu, the diagnostics exit) keeps one of these instead of calling the two functions above.
class PageModalHold {
public:
  PageModalHold() = default;
  PageModalHold(const PageModalHold &) = delete;
  PageModalHold &operator=(const PageModalHold &) = delete;
  ~PageModalHold() {
    release();
  }

  void acquire() {
    if (!held_) {
      held_ = true;
      page_modal_note_opened();
    }
  }

  void release() {
    if (held_) {
      held_ = false;
      page_modal_note_closed();
    }
  }

  bool held() const {
    return held_;
  }

private:
  bool held_ = false;
};
