#include "input/gesture_router.h"

#include <cstring>

#include "debug_log.h"
#include "input/hold_decision.h"
#include "nt4/networktables_ws.h"
#include "pages/diagnostics_exit.h"
#include "pages/page_manager.h"
#include "pages/swipe_tiers.h"
#include "widgets/page_modal.h"
#include "system_menu/system_menu.h"

// Verification aid for touch bring-up (see src/board/board.h's
// BoardGesture) -- logs every recognized tap/swipe over both UART and
// UDP (debug_log_linef() goes out both channels), independent of NT4
// connection state, so touch input can be confirmed working on its own
// before anything downstream (page navigation, future rotation) is
// trusted to be seeing real gestures.
const char *gesture_router_gesture_name(BoardGesture gesture) {
  switch (gesture) {
    // No `default:` -- deliberately, matching this codebase's existing
    // convention (see page_manager.cpp) so a new BoardGesture value
    // without a case here is a compiler warning, not a silent "unknown".
    case BoardGesture::kNone:
      return "none";
    case BoardGesture::kTap:
      return "tap";
    case BoardGesture::kLongPress:
      return "long-press";
    case BoardGesture::kSwipeLeft:
      return "swipe-left";
    case BoardGesture::kSwipeRight:
      return "swipe-right";
    case BoardGesture::kSwipeUp:
      return "swipe-up";
    case BoardGesture::kSwipeDown:
      return "swipe-down";
  }
  return "unknown";
}

// Which way a swipe moves the content, for the page change's slide-in animation.
static page_transition::Direction swipe_transition_direction(BoardGesture gesture) {
  switch (gesture) {
    case BoardGesture::kSwipeLeft:
      return page_transition::Direction::kLeft;
    case BoardGesture::kSwipeRight:
      return page_transition::Direction::kRight;
    case BoardGesture::kSwipeUp:
      return page_transition::Direction::kUp;
    case BoardGesture::kSwipeDown:
      return page_transition::Direction::kDown;
    case BoardGesture::kNone:
    case BoardGesture::kTap:
    case BoardGesture::kLongPress:
      break;
  }
  return page_transition::Direction::kNone;
}

// Swipe-driven page navigation -- left/right cycles within whichever Swipe tier
// (pages/swipe_tiers.h: built-in, custom, cameras) currently owns the page the user is on;
// up/down steps to the next/previous tier in that cyclic order, resuming whatever page was last
// shown there, or that tier's first page the first time. Only while NT4-connected, matching page
// selection being meaningless while disconnected. Rather than switch pages directly, this asks the
// page manager to request the resolved key (page_manager_request_page(): published to
// NT4_ACTIVE_PAGE_TOPIC, where page_manager_poll() picks it up): a second, locally-driven
// switching path would just get overwritten by that same poll.
//
// The swipe itself does not wait on the network: the request is cached locally at once (a server
// doesn't echo a client's own publish back) and page_manager_poll(), later in the same main-loop
// iteration, switches. What lags is the page on screen; "where the user is" is the page
// manager's navigation key (page_manager_navigation_key()): the page just requested, else the page
// on screen, so a second swipe fired before the first lands steps from the first's target.
static void handle_swipe_navigation(BoardGesture gesture) {
  if (!nt4_is_connected()) {
    // No page can be selected without a server.
    return;
  }

  const char *current_key = page_manager_navigation_key();
  const char *target_key = nullptr;
  switch (gesture) {
    case BoardGesture::kSwipeLeft:  // Next page.
      target_key = swipe_tiers_step(current_key, 1);
      break;
    case BoardGesture::kSwipeRight:  // Previous page.
      target_key = swipe_tiers_step(current_key, -1);
      break;
    case BoardGesture::kSwipeUp:  // Next tier.
      target_key = swipe_tiers_step_vertical(current_key, 1);
      break;
    case BoardGesture::kSwipeDown:  // Previous tier.
      target_key = swipe_tiers_step_vertical(current_key, -1);
      break;
    case BoardGesture::kNone:
    case BoardGesture::kTap:
    case BoardGesture::kLongPress:  // opens the System menu (the main loop), never navigates
      return;
  }

  if (target_key == nullptr) {
    debug_log_linef("[touch] %s: no-op (no target page)", gesture_router_gesture_name(gesture));
    return;
  }
  if (strcmp(target_key, current_key) == 0) {
    debug_log_linef("[touch] %s: no-op (already on '%s')", gesture_router_gesture_name(gesture),
                    target_key);
    return;
  }

  // The new page slides in from the side this swipe is heading toward (see pages/page_transition.h).
  page_manager_request_page(target_key, swipe_transition_direction(gesture));
}

void gesture_router_dispatch(BoardGesture gesture, uint32_t now_ms) {
  if (gesture != BoardGesture::kNone) {
    debug_log_linef("[touch] gesture: %s", gesture_router_gesture_name(gesture));
  }
  // The System menu and the diagnostics page's X each back out on a swipe right: they take it
  // before anything navigates.
  BoardGesture nav_gesture = gesture;
  if (system_menu_try_consume_gesture(gesture) || diagnostics_exit_try_consume_gesture(gesture)) {
    nav_gesture = BoardGesture::kNone;
  }
  // Long press: opens the System menu (once) where hold_opens_menu_now() allows. A long press never
  // navigates.
  if (gesture == BoardGesture::kLongPress) {
    if (hold_opens_menu_now()) {
      system_menu_open();
    }
    nav_gesture = BoardGesture::kNone;
  }
  // A modal overlay (the System menu, a selectable's picker, the diagnostics page) owns the
  // touchscreen: while one is open, and for a moment after it closes, no gesture navigates
  // (swipes). The flag test is the whole cost while none is. See widgets/page_modal.h.
  if (page_modal_active() && page_modal_suppress_navigation(now_ms)) {
    nav_gesture = BoardGesture::kNone;
  }
  handle_swipe_navigation(nav_gesture);
}
