#pragma once

#include <cstddef>
#include <cstdint>

// Finds the robot's autonomous-routine selectable at runtime for the Pre-Match page:
// the first "/Tunables/<...>" Selectable (its "<base>/.type" is "Selectable")
// whose name contains "auto" in any case. Rules: auto_selectable/auto_selectable_match.h.
//
// While the Pre-Match page is on screen and nothing has been found, this holds one
// subscription to the "/Tunables/" prefix (that is what makes the server announce
// the Tunables and send each one's ".type") and rescans the topic table, every
// 5 s and shortly after a new topic appears. The first match is LATCHED: the base
// is kept for the rest of the session, the search subscription is released, and
// the widget's own "<base>/" subscription carries the selectable from then on.
//
// Cold code (a few scans a second at most), so it lives in its own translation
// unit, outside the SRAM-resident objects (see CLAUDE.md).

// Call once per main-loop iteration while the active page has an auto
// selectable. A no-op (releasing anything held) once one is latched.
void auto_selectable_discovery_poll(uint32_t now_ms);

// Call when a page with an auto selectable leaves the screen: releases the
// search subscription. A no-op while nothing is held.
void auto_selectable_discovery_release();

// The latched selectable's base path ("/Tunables/Auto Selectable"), or nullptr while none
// has been found.
const char *auto_selectable_base();

// Bumps whenever auto_selectable_base() changes (found, or reset), so a page showing it
// knows to rebuild.
uint32_t auto_selectable_generation();

// The page manager's per-iteration call while the Pre-Match page is on screen: runs the
// search while no selectable is known, and returns true when the page has to be rebuilt
// because the selectable it was built against (seen_generation, from
// auto_selectable_generation()) is no longer the latest.
bool auto_selectable_page_poll(uint32_t seen_generation, uint32_t now_ms);

// An LVPolledKeyValueProvider for the card shown in place of the selectable until one
// is found: always available, says so.
bool auto_selectable_provide_status(char *out, size_t out_size);

// Forgets the latch and any held subscription (boot, and tests).
void auto_selectable_discovery_reset();
