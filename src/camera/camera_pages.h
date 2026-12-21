#pragma once

#include <cstddef>

#include "pages/page.h"

// Discovers cameras served by the robot's own WPILib CameraServer (see
// camera_discovery_parser.h) and turns each one into a one-widget
// PageDescriptor -- the "cameras" swipe tier, alongside the built-in and
// custom-page tiers (kBuiltinPages / pages/page_loader.h). It has a
// permanent discovery subscription, a revision-gated scan, a small fixed
// pool and registration with page_manager. Unlike custom-page definitions,
// a camera's stream URL can change without a new topic announcement, so
// each poll checks tracked cameras' value generations and only re-reads
// streams[] when a value changes -- see camera_pages.cpp.

// Up to this many distinct cameras are tracked at once; discovering a
// further one while all slots are in use is dropped (logged once). Small
// on purpose: a robot realistically runs a handful of cameras (this
// firmware's stated CameraServer-first scope, plus a Limelight fast-follow
// later), not dozens.
#define CAMERA_PAGE_MAX_COUNT 8

void camera_pages_init();

// Call once per main-loop iteration (alongside page_loader_poll()).
void camera_pages_poll();

// The current set of registered (URL-resolved) camera pages, same shape
// as page_loader_pages().
const PageDescriptor *camera_pages_get(size_t *out_count);
