#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "pages/page.h"
#include "pages/widget_factory.h"

// The Mounted page (CONTEXT.md): the Page on screen as built -- its container, its widgets, the
// Page subscriptions taken for them and the grid layout they sit in. This module owns all of it as
// one unit: mount() builds a PageDescriptor, unmount() gives back exactly what mount() was granted
// and destroys it, and swap() is the batched change from one page to the next. Which Page should be
// up, and when to change it, is page_manager.cpp's; it asks this module only to carry the change out.
//
// Cold code that runs once per page change or rotation, so mounted_page.cpp lives in flash, not in the
// SRAM-resident page_manager.cpp. What page_manager_poll() reads tens of thousands of times a second
// -- the widget inventory -- is the plain aggregate below, in the open, so a poll pays no function
// call per widget.

// Everything derived from the page on screen, put back to the defaults below by one assignment when
// it is unmounted, so no flag can outlive the page it described. Plain scalars and fixed arrays: no
// indirection, no heap, nothing non-POD. Written only by this module (and by page_manager.cpp
// pointing `descriptor` at a tier's rebuilt copy of the same page, see resync_active_page()).
struct MountedPage {
  // The page on screen; nullptr while nothing is mounted.
  const PageDescriptor *descriptor = nullptr;

  // The page's widget container, built by mount() and deleted by unmount().
  lv_obj_t *container = nullptr;

  // Whether the page has a portrait layout (PageDescriptor), and which layout is on screen;
  // page_manager_poll() re-places the widgets when the display rotates.
  bool has_portrait = false;
  bool layout_is_portrait = false;

  // Whether the page draws outside LVGL (a camera view): the screen must not dim, and the burn-in
  // shift must not repaint it. Worked out once per mount, not per query.
  bool keeps_display_awake = false;

  // Whether a swipe may slide the page in -- see page_can_slide_in(). Slidable unless said otherwise.
  bool can_slide = true;

  // Whether the page has a kNT4AutoSelectable widget, and which auto_selectable_ generation it was
  // built against: when discovery latches a selectable, the page is rebuilt once.
  bool has_auto_selectable = false;
  uint32_t auto_selectable_seen = 0;

  // Whether a widget names a swerve source role ("@swerve/pose"), and which swerve_source_
  // generation the page was built on: when detection finds another library, the page is rebuilt.
  bool has_swerve_source = false;
  uint32_t swerve_source_seen = 0;

  // The widgets, in descriptor order. Each concrete type is erased to void* alongside the WidgetType
  // tag that made it; page_manager.cpp's poll table and widget_factory_destroy() turn it back.
  size_t widget_count = 0;
  WidgetType widget_types[PAGE_MAX_WIDGETS] = {};
  void *widget_instances[PAGE_MAX_WIDGETS] = {};
  // Each widget's root object, which the grid places.
  lv_obj_t *widget_objects[PAGE_MAX_WIDGETS] = {};

  // Per widget, the topic names whose nt4_subscribe() was granted (nullptr: refused, or none): what
  // unmount() gives back, nothing more (docs/internals/gotchas.md#nt4-subscriptions-are-refcounted).
  // The names point into the page's descriptor strings or into the widget itself (a command button's
  // "/running" topic, a selectable's prefix), so unmount() releases them before it destroys the widget.
  // The descriptor strings must outlive the mount: a custom page's slot storage is rewritten while its
  // page is on screen only through page_manager_replace_page(), which unmounts first, and a page that
  // leaves the set is unmounted by resync_active_page() when the tier re-registers (a discovered
  // camera's widget names no topic at all, it reads its URL from the slot).
  const char *granted_topics[PAGE_MAX_WIDGETS][kMaxWidgetTopics] = {};
};

namespace mounted_page {

// Read by page_manager_poll() every iteration; mutated only through this module. Constant
// initialized, so it costs no static-init guard.
inline MountedPage g_page;

// True when the display `obj` sits on is taller than it is wide. LVGL reports the resolution after
// rotation, so this follows the board's IMU-driven auto-rotate (see board/board.h). False for null.
inline bool display_is_portrait(const lv_obj_t *obj) {
  lv_display_t *display = obj != nullptr ? lv_obj_get_display(obj) : nullptr;
  if (display == nullptr) {
    return false;
  }
  return lv_display_get_vertical_resolution(display) >
         lv_display_get_horizontal_resolution(display);
}

// Builds `page` under `parent` (the uninset screen the page's container fills): checks the grid,
// creates the container at the burn-in `shift_step`, creates each widget, takes the Page
// subscriptions for it and places it in the grid for the display's current orientation. Nothing may
// be mounted (swap() unmounts first). Returns false and mounts nothing for a null page or one whose
// grid exceeds PAGE_MANAGER_MAX_GRID_*.
bool mount(const PageDescriptor *page, lv_obj_t *parent, uint32_t shift_step);

// Gives back exactly the subscriptions mount() was granted, destroys the widgets, deletes the
// container and resets everything to the defaults. A no-op when nothing is mounted.
void unmount();

// Re-places the widgets on the page's portrait grid (`portrait` true, if it has one) or its landscape
// grid. Only moves existing widgets: state and subscriptions carry over. Needs a mounted page.
void relayout(bool portrait);

// Names the page to mount once the old one is down: swap() calls it between unmount() and mount(),
// so a caller can rewrite what its descriptor points at in that window (page_manager_replace_page()).
using NextPage = const PageDescriptor *(*)(const void *ctx);

// The one batched page change: the unsubscribes of unmount() and the subscribes of mount() reach the
// server as one flush (docs/internals/pages.md, "Switching pages"). Unmounts, calls `next(ctx)`, mounts
// what it names. Returns whether a page is mounted afterwards.
bool swap(lv_obj_t *parent, uint32_t shift_step, NextPage next, const void *ctx);

// swap() to a page that is already known.
bool swap(lv_obj_t *parent, uint32_t shift_step, const PageDescriptor *page);

}  // namespace mounted_page
