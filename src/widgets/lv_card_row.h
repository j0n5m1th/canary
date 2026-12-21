#pragma once

#include "lvgl.h"

// The card-row scaffold the Tier-1 readout widgets share: a root with no default LVGL styling,
// the raised card every widget on the dashboard uses (lv_theme_canary::card_style()), and its
// key label (key_style()). Used by LVKeyValue, LVBooleanBox and LVColorView, which add their
// own children (the value, the LED slot) under the root. Other card widgets attach
// card_style() too but lay themselves out differently (stacked, SPACE_BETWEEN, tappable as a
// whole), so they do not go through here.
//
// Flash-resident (not in ld/default_text_excludes.incl): one row is built per widget at page
// activation, never per main-loop pass.

namespace lv_card_row {

struct Row {
  lv_obj_t *root;
  lv_obj_t *key_label;
};

// The card with its key label in it (the label reads "" for a null key). Add the card's other
// children to `root` -- they follow the key -- and call apply_row() once they are all in.
Row create(lv_obj_t *parent, const char *key);

// Puts the row's children next to each other: the key left-justified at its own width, the rest
// taking what is left, and the container sizing itself around them.
void apply_row(lv_obj_t *root);

}  // namespace lv_card_row
