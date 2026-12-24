#pragma once

#include <stdbool.h>
#include <string.h>

// The page keys the firmware itself refers to by name, defined once. Plain
// macros with no dependencies, so the pure modules (swipe_tiers, the
// custom-page and camera key checks) and the LVGL/NT4 glue (page_manager)
// share one definition instead of each keeping its own copy of the string.
//
// At src/ root on purpose: pages/ and camera/ both produce these keys (and
// robots publish them over NT4), so the shared page-identity vocabulary sits
// with the other cross-cutting src/ root headers, not inside one producer.
//
// Which built-in pages are hidden from swiping is NOT decided by these keys:
// it is PageDescriptor::hidden, set in page_registry.cpp.

// The connecting/reconnecting splash, shown at boot and whenever NT4 is down
// (see page_manager.h).
#define PAGE_KEY_CONNECTING "Connecting"

// The device / link state page the System menu opens (see page_manager.h).
#define PAGE_KEY_DIAGNOSTICS "diagnostics"

// The page shown once NT4 connects, if no ActivePage request names a known page.
#define PAGE_KEY_DEFAULT "Pre-Match"

// The bezel-clearance bench tool (page_registry.cpp).
#define PAGE_KEY_CALIBRATION "SafeAreaCalib"

// The full-page alert list the Pre-Match Alert Count card opens.
#define PAGE_KEY_ALERTS "Alerts"

// Every discovered camera page's key starts with this (camera_discovery_parser.h
// builds them); no other page may use it.
#define PAGE_KEY_CAMERA_PREFIX "Cam:"

// Room for any page key held in a char buffer, terminator included (a custom page's key is at most
// 31 bytes, a camera's "Cam:<name>" is cut to fit): the page manager's active key, the gesture
// router's requests, the diagnostics return key and the Swipe tiers' remembered keys all use it.
#define PAGE_KEY_BUFFER_SIZE 32

// Whether `key` is the Held page (CONTEXT.md): the diagnostics page, which only the user opens (from
// the System menu) and leaves, and which no swipe reaches, remembers or is moved off by the NT4
// connection. The one predicate every module asks (the active page decision, the Swipe tiers and
// the page manager's page_manager_diagnostics_open()).
static inline bool page_key_is_held(const char *key) {
  return strcmp(key, PAGE_KEY_DIAGNOSTICS) == 0;
}
