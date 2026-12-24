#pragma once

#include <cstddef>
#include <cstdint>

#include "pages/page.h"

// The Swipe tiers (CONTEXT.md): the Pages a swipe can reach, in three groups -- built-in, custom
// (published by the Robot program) and cameras (the Board's own discovery). This module owns the
// tier table and every rule about it, so no caller assembles the three arrays itself:
//
//  - the table: each tier's descriptors (a borrowed array, set by its owner and replaced in place
//    as pages come and go), in swipe order;
//  - lookup by key (built-in, then custom, then cameras) and the collision rule for a new key;
//  - where a key sits (tier and position) -- what the page indicator draws;
//  - what a swipe lands on: left/right within a tier, up/down between tiers, with the page last
//    shown in each tier remembered;
//  - which pages a swipe can reach at all: every page that is not hidden (PageDescriptor::hidden:
//    the diagnostics page, the calibration page and the connecting splash among the built-ins);
//  - which built-in pages the Robot program has excluded (swipe_tiers_set_excluded()). An excluded
//    page is as good as absent: not looked up by key, not a swipe target, not counted.
//
// Pure logic (no LVGL, no NT4), host-tested in tests/pages/test_swipe_tiers.cpp, and flash-resident:
// it runs per page change or per swipe, not per poll. The page manager (page_manager.h) registers
// the tiers as their owners publish them: the built-in table at init, pages/page_loader.cpp's
// custom pages and camera/camera_pages.cpp's cameras through page_manager_register_*(), so
// `pages` never includes `camera/` (ADR 0009). Navigation is driven by input/gesture_router.cpp,
// which publishes the resolved key to NT4 and lets page_manager_poll() pick it up.

enum SwipeTier : size_t {
  kSwipeTierBuiltin,
  kSwipeTierCustom,
  kSwipeTierCameras,
  kSwipeTierCount,
};

// Sets the pages of `tier`, in swipe order. The array is borrowed: it must outlive the call and stay
// valid until the next call for the same tier. Owners rewrite their descriptors in place, so anyone
// holding a descriptor across a set() looks the page up again by key. An unknown tier is ignored.
void swipe_tiers_set(size_t tier, const PageDescriptor *pages, size_t count);

// The pages of one tier in swipe order, hidden ones included, and their count (nullptr and 0 for an
// empty or unknown tier).
const PageDescriptor *swipe_tiers_pages(size_t tier, size_t *count);

// The page named `key` in any tier that has been set, searched built-in, then custom, then cameras (hidden pages
// included, excluded ones not); nullptr if there is none or `key` is null or empty.
const PageDescriptor *swipe_tiers_find(const char *key);

// Whether `key` already names a page in a tier before `tier` -- a key that tier's owner must refuse
// because lookup would find the earlier page first. (For custom pages that is a built-in key; a
// camera's key cannot equal a custom page's because they start with the reserved "Cam:" prefix.)
// Like swipe_tiers_find(), it sees only tiers that have been set: the built-in tier is set by
// page_manager_init(), so a caller before it gets "no collision".
bool swipe_tiers_key_collides(size_t tier, const char *key);

// The bit that stands for the built-in page `key` in swipe_tiers_set_excluded()'s mask: 0 if no
// built-in page is named `key`, or it is a hidden one (those cannot be excluded). The built-in tier
// must have been set.
uint32_t swipe_tiers_exclusion_bit(const char *key);

// Replaces the set of excluded built-in pages (an OR of swipe_tiers_exclusion_bit(); 0 excludes
// none). One exception keeps the screen from having nothing to show: the default page
// (PAGE_KEY_DEFAULT) stays while no other page in any tier is a swipe target.
void swipe_tiers_set_excluded(uint32_t mask);
uint32_t swipe_tiers_excluded();

// Whether a swipe can land on page `index` of `tier`: it is neither hidden nor excluded.
bool swipe_tiers_is_target(size_t tier, size_t index);

// The page to show when nothing else is asked for: PAGE_KEY_DEFAULT, or, if that is excluded, the
// first swipe target of the first tier that has one.
const char *swipe_tiers_default_key();

// Where a page sits among the swipe targets: its tier and its position among that tier's swipe
// targets, which is what the page indicator draws and what left/right swipes step through.
struct SwipeLocation {
  size_t tier;
  size_t index;  // position among that tier's swipe targets
  size_t count;  // that tier's swipe target count
};

// Fills *out and returns true if `key` names a swipe target. Returns false (leaving *out untouched)
// for a null argument, an unknown key or a hidden page, which is never a position in any tier.
bool swipe_tiers_locate(const char *key, SwipeLocation *out);

// How many pages of `tier` a swipe can land on (0 for an unknown tier).
size_t swipe_tiers_target_count(size_t tier);

// The key of the first swipe target of `tier`, or nullptr if it has none. Where to land when the
// page showing has just vanished from that tier.
const char *swipe_tiers_first_key(size_t tier);

// What a left/right swipe lands on: the next (direction > 0) or previous (direction < 0) swipe
// target in the tier that holds `current_key` (the built-in tier if no tier does, e.g. a null key),
// wrapping at either end. If `current_key` is not itself a swipe target there (still on
// "diagnostics"), the first target for direction > 0, the last for direction < 0. nullptr if that
// tier has no swipe target or direction is 0.
const char *swipe_tiers_step(const char *current_key, int direction);

// What an up/down swipe lands on: the page to show in the next tier in `direction` (> 0 up, < 0
// down) from the page now showing, or nullptr if there is none.
//
// Stepping is cyclic and skips any tier with no swipe target (an empty tier, or one holding only
// hidden pages): there is nowhere to land in it. The ends wrap round, the same as left/right do
// within a tier, so repeated swipes in one direction never dead-end. If the page now showing is
// the only populated tier, the result is that tier's own remembered page, i.e. the caller finds it
// is already there. From a page in no tier (still on "diagnostics"), up starts at the first
// populated tier and down at the last.
//
// A tier is entered at the page last remembered in it (swipe_tiers_remember()) if that is still a
// swipe target there, otherwise at its first. nullptr for a zero direction or when no tier has any
// swipe target.
const char *swipe_tiers_step_vertical(const char *current_key, int direction);

// Records `key` as the page last shown in its tier, for swipe_tiers_step_vertical() to return to.
// Ignored for a null key, the diagnostics page or a key in no tier.
void swipe_tiers_remember(const char *key);
