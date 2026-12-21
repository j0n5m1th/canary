#pragma once

#include "lvgl.h"

// Makes an overlay object take no input: not clickable, not scrollable, and no scroll chaining to its
// parent. For indicators on lv_layer_top() that must never intercept touch.
inline void lv_obj_make_inert(lv_obj_t *obj) {
  lv_obj_remove_flag(
      obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE |
                                      LV_OBJ_FLAG_SCROLL_CHAIN_HOR | LV_OBJ_FLAG_SCROLL_CHAIN_VER));
}
