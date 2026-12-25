#pragma once

// Custom pages from NT4: each /Canary/Pages/<key> topic is one page, its string
// value the page's JSON definition (page_def_json.h). Pages are added, replaced
// and removed live, and every key's load result is published as
// /Canary/Devices/<id>/Status/Pages -- the only feedback a release build gives.
//
//   - A board also loads /Canary/Devices/<id>/Pages/<key>, addressed to it alone
//     (identity/device_identity.h). Where both define a key, its own is shown;
//     where two different keys share an `order`, its own wins. Both kinds share
//     the PAGE_LOADER_MAX_PAGES slots.
//
//   - The topics never enter the topic table: page_loader_init() registers an
//     NT4 router (nt4/nt4_router.h) that claims them, so a page definition of
//     any length up to 8,000 bytes arrives whole and a full table can never
//     crowd one out.
//   - A value is parsed and validated as it arrives (in nt4_poll()'s receive
//     path; no LVGL or lwIP calls there). A good definition is stored parsed;
//     a bad one leaves the previous good version in place. An identical
//     republish changes nothing. Everything that touches the page manager
//     (registering the page set, rebuilding the page on screen, removals)
//     happens in page_loader_poll(), on the main loop.
//   - The page on screen is rebuilt in place when its definition changes, at
//     most every PAGE_LOADER_REBUILD_INTERVAL_MS (the latest definition wins).
//   - A page goes away when its topic is published as "" (at once), or
//     unannounced (after PAGE_LOADER_UNANNOUNCE_GRACE_MS, so a quick republish
//     keeps it), or not announced again after a reconnect (once no new page
//     topic has appeared for PAGE_LOADER_SWEEP_QUIET_MS, and never sooner than
//     PAGE_LOADER_SWEEP_MIN_MS after the connection opened). On Systemcore a
//     robot-code restart restarts the NT4 server itself, so the reconnect is
//     the common path; pages survive the disconnect and an unchanged republish
//     rebuilds nothing.
//
// Flash-resident (not in ld/default_text_excludes.incl): nothing here runs per
// main-loop iteration except page_loader_poll()'s few flag checks.

#include <cstddef>
#include <cstdint>

#include "canary_nt4/nt4_topic_names.h"
#include "nt4/nt4_router.h"
#include "pages/page.h"
#include "pages/page_def_json.h"

#define PAGE_LOADER_TOPIC_PREFIX NT4_PAGES_TOPIC_PREFIX

// Pages held at once. Each costs its parsed definition and descriptors from the C heap, about 1.9 KB:
// going from 4 to 8 took the main-SRAM headroom from 32,340 B to 24,788 B (scripts/report-memory.py).
// A soak build can override it with -DCANARY_PAGE_LOADER_MAX_PAGES=N (scripts/dev/page-soak.py).
#ifndef PAGE_LOADER_MAX_PAGES
#define PAGE_LOADER_MAX_PAGES 8
#endif
// Page definition topics tracked at once, valid or not (each has a status line):
// room for every page plus two broken or spare ones.
#define PAGE_LOADER_MAX_KEYS (PAGE_LOADER_MAX_PAGES + 2)

#define PAGE_LOADER_REBUILD_INTERVAL_MS 500u
#define PAGE_LOADER_UNANNOUNCE_GRACE_MS 2000u
#define PAGE_LOADER_SWEEP_QUIET_MS 2000u
#define PAGE_LOADER_SWEEP_MIN_MS 3000u

// One key's status line in the Status/Pages topic, at most this long.
#define PAGE_LOADER_STATUS_TEXT_MAX 96

// The board widget a custom-page kind is drawn with (the page builder reads its minimum size from it).
WidgetType page_loader_widget_type(page_def_kind_t kind);

// Registers the router and resets every page. Call once, before nt4_start().
void page_loader_init();

// Call once per main-loop iteration with the current time.
void page_loader_poll(uint32_t now_ms);

// The custom pages, in the custom tier's swipe order (by `order`, then key).
const PageDescriptor *page_loader_pages(size_t *count);

// Writes the Status/Pages JSON into out (NUL-terminated):
// {"pages":{"<key>":"ok"|"<problem>",...},"notes":["...",...]}.
// Returns its length (0 if out_size is too small for even "{}").
size_t page_loader_format_status(char *out, size_t out_size);

// The router page_loader_init() registers (for tests that drive it directly).
const nt4_router_t *page_loader_router();
