#pragma once

#include "lvgl.h"

// The scaffold both full-screen modal overlays share: the Selectable picker
// (widgets/lv_selectable.*) and the System menu (system_menu/lv_system_menu.*). build() creates
// the opaque overlay on the top layer, its header (the X and the title) and the scrolling list
// under it. It attaches no event callback of its own: each owner attaches its own to the
// returned objects, because what each overlay does with a touch (the picker's last-touch
// tracking, the menu's opening-finger guard, the X, the DELETE cleanup) is the owners' business.
//
// Where the two differ, Config parameterizes: the header's height and the X's width (the picker
// takes them from the display profile, the menu from its own constants), the title text, and
// event_bubble, which decides what a touch on the chrome is for. Anything only one caller needs
// stays at that call site: the menu's invisible tap margin around the X, the picker's compact
// form (header_height 0 -- closing becomes the list's last row), the rows under the list.
//
// Flash-resident (not in ld/default_text_excludes.incl): both overlays open once per user
// action and live for seconds; nothing here runs per main-loop pass.

namespace lv_modal_overlay {

struct Config {
  // The safe-area margin around the overlay's content (pad_all).
  int32_t inset_px = 0;
  // The header strip's height. 0: no header at all -- header, close_button and title_label come
  // back null (the picker's compact form).
  int32_t header_height = 0;
  // The header's close button width; ignored when there is no header.
  int32_t close_width = 0;
  // The header's title (the menu says "System"; the picker shows the selectable's key).
  const char *title_text = "";
  // What a touch on the header, the X or the list is for: true adds LV_OBJ_FLAG_EVENT_BUBBLE so
  // those touches reach the overlay's own handlers; false takes the header's CLICKABLE away (a
  // new lv_obj is clickable) so they fall through to the overlay instead of being swallowed.
  bool event_bubble = false;
};

struct Parts {
  lv_obj_t *overlay = nullptr;
  lv_obj_t *header = nullptr;        // null when header_height is 0
  lv_obj_t *close_button = nullptr;  // null when header_height is 0
  lv_obj_t *title_label = nullptr;   // null when header_height is 0
  lv_obj_t *list = nullptr;
};

// Builds the overlay and everything under it as children of `parent` (both callers pass
// lv_layer_top(), so the modal covers the page and the page indicator alike).
Parts build(lv_obj_t *parent, const Config &cfg);

}  // namespace lv_modal_overlay
