#pragma once

#include <cstddef>

#include "canary_nt4/nt4_topic_names.h"
#include "lvgl.h"
#include "drivers/common/display_pixel_shift.h"
#include "pages/page.h"
#include "page_keys.h"
#include "widgets/page_safe_area.h"
#include "pages/page_transition.h"

// Owns whichever single PageDescriptor is currently on screen: building
// its LVGL widgets and NT4 subscriptions on activation, and tearing both
// down on deactivation before the next page's build. Switching pages
// this way -- rather than keeping every page's widgets/subscriptions
// alive at once -- keeps the live subscription count bounded to one
// page's worth (PAGE_MAX_WIDGETS) instead of the sum across every page
// this firmware knows about, which is the whole point of having pages:
// a user can describe far more topics across all pages than fit in one
// subscription set or on one screen.

// The common NT4 topic a controlling app writes to switch pages: its
// string value is matched against PageDescriptor::key. Only consulted
// while actually connected -- see page_manager_poll(). This board's own
// /Canary/Devices/<id>/ActivePage, when not empty, overrides it, and a swipe holds until what they
// ask for changes (pages/page_request.h, which "the ActivePage request" below means).
#define PAGE_MANAGER_ACTIVE_PAGE_TOPIC NT4_ACTIVE_PAGE_TOPIC

// Shown at boot and any time the NT4 connection isn't up, including
// right after a disconnect that follows a previous connection --
// PAGE_MANAGER_ACTIVE_PAGE_TOPIC's last-known value is deliberately
// ignored in that state (topic values survive a reconnect by design,
// see networktables_ws.c's reset_session(), so it could easily be stale
// from before the disconnect). Page switching is itself an NT4 topic
// write, so there'd be no way to switch away from a wrong default while
// disconnected. The "Connecting" splash says what the board is trying
// (a spinner, the servers, an attempt counter; "Reconnecting" after a
// drop -- widgets/lv_connection_splash.h), and the System menu (a long press)
// opens diagnostics from it, which is where the USB IP, NT4 link status and
// firmware version are.
#define PAGE_MANAGER_CONNECTING_PAGE_KEY PAGE_KEY_CONNECTING

// The detailed device / link state page: opened from the System menu at any
// time (page_manager_show_diagnostics()), closed by its own X
// (page_manager_leave_diagnostics()), never a swipe target. While it is on screen
// (a held page) the NT4 connection coming up or going down does not move the page.
#define PAGE_MANAGER_DIAGNOSTICS_PAGE_KEY PAGE_KEY_DIAGNOSTICS

// Shown right after the NT4 connection comes up, if
// PAGE_MANAGER_ACTIVE_PAGE_TOPIC doesn't yet name a known page (unless it is excluded: see
// swipe_tiers_default_key()).
#define PAGE_MANAGER_DEFAULT_PAGE_KEY PAGE_KEY_DEFAULT

// Widest grid this manager will build a page onto. A PageDescriptor
// whose grid_cols/grid_rows exceeds this is a registry bug (every page
// today is a compile-time const table -- see page_registry.h), not
// something recoverable at runtime, so it's asserted against rather than
// clamped. Columns' limit is the wider of the two because the panel
// itself is landscape (320x172): a custom page built at the recommended
// 8x4 (see docs/nt4-api.md's "Standard widget sizes") needs up to 8 columns,
// not 4 -- see the Tier 1 rollout's grid-orientation correction for why
// this was raised from 4. Rows' limit is left at 8 unchanged (raising
// only columns is enough, and every built-in page -- e.g. "diagnostics"
// at 7 rows, see page_registry.cpp -- already relies on it).
#define PAGE_MANAGER_MAX_GRID_COLS 8
#define PAGE_MANAGER_MAX_GRID_ROWS 8

// kPageBezelClearancePx and PAGE_MANAGER_SAFE_AREA_INSET_PX live in
// widgets/page_safe_area.h, so a widget can use the margin without this header.

// The gap between neighboring grid cells, rows and columns alike (the page container's pad_row and
// pad_column). Equal gaps make a page's cells the same size in both holds, one turned a quarter from
// the other; the page builder's cell geometry (site/src/builder/geometry.ts) uses the same number.
#define PAGE_MANAGER_GRID_GAP_PX 4

// The built-in tier of the Swipe tiers (pages/swipe_tiers.h), which owns the tier table and key
// lookup. pages/page_count must outlive every call made to this module (built-in
// pages are static const arrays; see kBuiltinPages in page_registry.h).
// parent is the LVGL object the active page's widgets are built under --
// typically the active screen itself, since every page (including
// "diagnostics") is built through this same mechanism.
void page_manager_init(lv_obj_t *parent, const PageDescriptor *pages, size_t page_count);

// Registers the set of runtime-built (NT4-published) custom pages --
// called by pages/page_loader.cpp whenever its page set changes (a page added,
// replaced or removed), in the custom tier's swipe order.
// Key lookup (swipe_tiers_find(), used by both PAGE_MANAGER_ACTIVE_PAGE_TOPIC selection and
// the disconnect/default fallbacks) searches this set in addition to the
// built-in table passed to page_manager_init(), so a custom page's key is
// selectable exactly the same way a built-in page's is. pages/page_count
// must outlive this call the same way page_manager_init()'s do -- until
// the next page_manager_register_custom_pages() call replaces them.
void page_manager_register_custom_pages(const PageDescriptor *pages, size_t page_count);

// Registers the set of discovered camera pages -- called by
// camera/camera_pages.cpp whenever its registered-camera set changes (a
// newly-discovered camera resolves a working stream URL). Key lookup
// searches this set too, after the built-in table and custom pages, so a
// camera's key ("Cam:<name>", see camera_discovery_parser.h) is selectable
// exactly the same way. Same lifetime contract as
// page_manager_register_custom_pages() above.
void page_manager_register_camera_pages(const PageDescriptor *pages, size_t page_count);

// Sets which built-in pages are excluded (a swipe_tiers_set_excluded() mask) -- called by
// pages/excluded_pages_feed.cpp when /Canary/ExcludedPages changes. An excluded page leaves the
// swipe order and Status/PageKeys, and a request for it is like one for an unknown key; if
// it is on screen, the first built-in page still allowed replaces it at once.
void page_manager_set_excluded_pages(uint32_t mask);

// Replaces a page's definition in place: `apply()` rewrites what the page's
// descriptor points at (and re-registers its collection). If `key` is the page
// on screen, it is torn down first and built again from the new definition
// afterwards (its subscriptions released and taken again in one batch);
// otherwise `apply` just runs. The page loader's way to change a custom page
// that is showing without its widgets ever pointing at storage being rewritten.
void page_manager_replace_page(const char *key, void (*apply)());

// Call once per main-loop iteration, after nt4_poll(): tracks the NT4 connection's up/down
// transitions, the PAGE_MANAGER_ACTIVE_PAGE_TOPIC value and the page set, and when one changes
// asks the active page decision (pages/active_page_decision.h) which page should be up and
// switches to it -- the Connecting splash on a disconnect; the requested page (else
// PAGE_MANAGER_DEFAULT_PAGE_KEY) on a connect; later requests while connected. A page is
// switched by tearing the previous page's widgets/subscriptions down before the next page's
// build, then every widget on whichever page ends up active is polled so their displayed values
// stay current. While a page is held (page_manager_show_held_page(): diagnostics, opened from the
// System menu) none of that moves the page: a connect, a disconnect and the robot's page requests
// wait until it is left.
void page_manager_poll();

// Opens the diagnostics page (the System menu's Diagnostics row) as a held page, remembering the
// page it opened over. Purely local: nothing is published to NT4, so the robot's own page request
// is left alone. Defined in held_page.cpp (flash), on top of page_manager_show_held_page().
void page_manager_show_diagnostics();

// Leaves the diagnostics page (its X, or a swipe right): back to the page it was opened over if that
// still exists and the connection state is what it was; otherwise the page the robot requests, the
// default page, or the Connecting splash while there is no server (active_page_leave_candidates()).
// A no-op when diagnostics is not on screen. Defined in held_page.cpp.
void page_manager_leave_diagnostics();

// Marks the ActivePage value and the page set as already acted on, so the next poll does not apply
// a request that arrived (or a page set that changed) while a held page was open. For
// page_manager_leave_diagnostics() only.
void page_manager_discard_pending_page_inputs();

// Whether the diagnostics page is on screen (opened from the System menu, or named by the robot).
// The one place that asks: the exit button, the Robot-contact lock and leave_diagnostics() use it.
bool page_manager_diagnostics_open();

// Switches to the page `key` and marks it held: the NT4 connection coming up or going down, and
// the robot's page requests, leave it alone until the next page change (which clears the mark).
// Returns false, holding nothing, if the page is not on screen afterwards (see
// page_manager_show_page()). Used for the diagnostics page.
bool page_manager_show_held_page(const char *key);

// Switches to the page `key` at once (a built-in, custom or camera page). Returns false for an
// unknown key, and for a page whose activation is rejected (a bad grid size): nothing is shown
// either way. Showing the page already on screen is a no-op that returns true.
// Everything else selects pages through the ActivePage topic (see page_manager_poll()), which
// needs a server.
bool page_manager_show_page(const char *key);

// The key of the page currently on screen
// (PAGE_MANAGER_CONNECTING_PAGE_KEY until the first connection to the
// NT4 server).
const char *page_manager_active_page_key();

// How many times a page has become active (any cause: swipe, robot code,
// reconnect, fallback). display_power/display_power_feed.cpp compares it between
// main-loop iterations to treat a page change as activity that wakes a dimmed screen.
uint32_t page_manager_page_change_count();

// The page swipe navigation counts as being on: the page a swipe has just requested through
// page_manager_request_page() even before the poll has switched to it (or if it cannot be
// resolved yet: a custom page whose definition has not arrived), otherwise the page on screen.
// A second swipe fired before the first lands steps from this, not from a stale confirmed page.
// Asking also records the page on screen as the page last shown in its Swipe tier. Defined in
// swipe_navigation.cpp.
const char *page_manager_navigation_key();

// A swipe's page request: asks for `key` through page_request_swipe() (the poll switches to it),
// makes it the navigation key until the next page change, and remembers it as the page last
// shown in its Swipe tier. `direction` is the side the new page slides in from (see
// pages/page_transition.h): used by the next page change if it lands within
// page_transition::kHintValidMs, and then spent; a page change from robot code, a reconnect or a
// fallback has no hint and is instant. Defined in swipe_navigation.cpp.
void page_manager_request_page(const char *key, page_transition::Direction direction);

// True for a page meant to be watched rather than touched -- a live camera
// view, which draws outside LVGL -- so the screen should not dim while it is
// up. Derived from the active page's widgets.
bool page_manager_active_page_keeps_display_awake();

// Whether the last touch (where the touchscreen's pointer last was, which LVGL keeps after the
// finger lifts) landed on a widget on the page of a kind that owns a long press (the third column of
// widget_types.def: one that acts on a touch). A long press there belongs to the widget and must not
// open the System menu (input/hold_decision.h). False when there is no touchscreen.
bool page_manager_last_touch_is_on_long_press_owner();
