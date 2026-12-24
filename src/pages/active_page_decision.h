#pragma once

#include <cstddef>

#include "page_keys.h"

// Which Page is on screen, decided in one place (CONTEXT.md: Page, Held page).
// The page manager (page_manager.h) carries a decision out -- building and destroying the page
// (ADR 0008) -- and keeps only the cheap per-iteration check in its SRAM-resident poll: it asks
// here only when an input has changed, so this cold code stays in flash. Pure logic (no LVGL, no
// NT4 reads): the page manager hands in what it read, and the answer is a page key or "no change".
// Host-tested in tests/pages/test_active_page_decision.cpp through the functions below, against the
// real Swipe tiers (pages/swipe_tiers.h) that say which keys exist.
//
// The rules, one place each:
//  - connection down: the Connecting splash (the Robot program's last request is stale after a
//    drop); connection up: the page the Robot program's ActivePage request names, else the default
//    page (active_page_decide()). "The default page" is swipe_tiers_default_key(), which steps past
//    a default page the Robot program has excluded;
//  - while connected, a later request moves the page, a new page set gets a request that did not
//    resolve a second look, and a request that cannot be resolved leaves the page alone and is
//    reported once (active_page_decide());
//  - a Held page (the diagnostics page, opened by the user on purpose) is not moved by any of that:
//    the page manager does not ask while one is open, and where to go is decided once the user
//    leaves it (active_page_leave_candidates());
//  - a page that vanished from its tier gives way to that tier's first swipe target
//    (active_page_vanished_fallback()).

// What the decision remembers between calls: the last request that named no page.
struct ActivePageMemory {
  char unresolved_key[PAGE_KEY_BUFFER_SIZE];
};

// What the page manager knows when something has changed. Asked only while no Held page is open.
struct ActivePageInputs {
  bool just_connected;
  bool just_disconnected;
  // A tier's owner replaced its pages since the request was last looked at, so a request that named
  // no page may name one now.
  bool page_set_changed;
  // The ActivePage value, or nullptr if there is none (or it was not read: disconnected).
  const char *requested;
  // The key of the page on screen.
  const char *active_key;
};

// The key of the page to switch to (one the Swipe tiers resolve), or nullptr to leave the page on
// screen. The key is valid only until `inputs.requested` is. Logs a request that names no page,
// once per distinct key.
const char *active_page_decide(ActivePageMemory &memory, const ActivePageInputs &inputs);

// Where leaving the Held page goes, in order of preference: the first the page manager can show
// wins, and the Connecting splash is always last so the list never runs out.
struct ActivePageLeaveCandidates {
  const char *keys[4];
  size_t count;
};

// connected: whether a server is up now. return_key: the page the held page was opened over
// ("" if none). requested: the ActivePage value or nullptr. Disconnected, that is the splash
// alone. Connected, it is the page it was opened over (unless that was the splash: a connection
// has come up since), then what the Robot program requests, then the default page. The held page
// itself is never a candidate.
ActivePageLeaveCandidates active_page_leave_candidates(bool connected, const char *return_key,
                                                       const char *requested);

// The page on screen, `vanished_key`, has just disappeared from Swipe tier `tier` (already
// replaced without it): the key to show instead -- that tier's first swipe target (a driver
// watching a camera that is unplugged lands on a live camera), else the default page. Logs it. The
// caller switches to it locally; the ActivePage topic is left naming the vanished page, so it is
// returned to if it comes back.
const char *active_page_vanished_fallback(size_t tier, const char *vanished_key);
