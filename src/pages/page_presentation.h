#pragma once

#include <cstddef>
#include <cstdint>

#include "pages/page.h"
#include "pages/page_transition.h"
#include "widgets/lv_page_indicator.h"

// Presentation of a page change: the page indicator's contents, the burn-in pixel
// shift and the slide transition. Lives apart
// from page_manager.cpp on purpose: page_manager.cpp is linked to run from SRAM
// (ld/default_text_excludes.incl) because it polls every main-loop iteration,
// and SRAM is nearly full. This runs once per page change, so it stays in
// flash.

// Whether `page` draws outside LVGL. A camera page's frames are blitted to the
// panel by core1, bypassing LVGL (camera/camera_stream.cpp), so an LVGL overlay
// on it would be overwritten by the next frame -- flickering rather than
// informing -- and the screen should not dim while it is watched.
bool page_draws_outside_lvgl(const PageDescriptor *page);

// Whether a swipe may slide `page` in. Not a page drawn outside LVGL (a camera
// view: its frames bypass LVGL, so there is nothing for a slide to move).
//
// This is also where to exempt a page that proves too expensive to redraw: each
// animation frame redraws the whole screen. The Field page was exempt for that
// reason while its map was a small image LVGL re-scaled in software on every frame;
// the map is now converted to the exact size it is drawn at (see PAGE-016), so it
// slides like the rest.
bool page_can_slide_in(const PageDescriptor *page);

// Whether the last touch -- where the touchscreen's pointer last was, which LVGL keeps after the finger
// lifts -- landed on a widget of a kind that owns a long press (widget_types.def: a command button, a
// selectable, a switch, a slider, the alert count): widgets[i] is of type types[i] and has root
// object objects[i]. Kept here, in flash, rather than in the SRAM-resident page manager; see
// page_manager_last_touch_is_on_long_press_owner().
bool page_last_touch_is_on_long_press_owner(lv_obj_t *const *objects, const WidgetType *types,
                                            size_t count);

// Places the page container at the burn-in orbit position for `step` (see
// drivers/common/display_pixel_shift.h), plus -- while a swipe animation is
// running on it -- the animation's current offset. The two share the container's
// translate, so this is the one place that sets it. Cold -- once per page build,
// once per shift interval, and once per animation frame -- so it lives here
// rather than in page_manager.cpp.
void page_apply_pixel_shift(lv_obj_t *container, uint32_t step);

// Starts the swipe animation on `container` (the page that was just built): it
// begins offset toward the side the swipe came from and glides to rest. See
// page_transition.h. A no-op if `direction` is kNone or transitions are compiled
// out. Replaces any animation already running on the same container.
void page_transition_start(lv_obj_t *container, page_transition::Direction direction);

// Shows `indicator` for `page`: its name, its position among its Swipe tier's pages
// (pages/swipe_tiers.h), and which tier that is. Hides it instead for a page that is
// not a swipe target ("diagnostics", the calibration page) or that draws outside LVGL.
void page_indicator_update(LVPageIndicator &indicator, const PageDescriptor *page, uint32_t now_ms);
