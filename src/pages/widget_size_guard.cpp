#include "pages/widget_size_guard.h"

#include <cstdint>
#include <cstdio>

#include "pages/widget_min_sizes.h"
#include "widgets/lv_text_fit.h"
#include "widgets/lv_theme_canary.h"

namespace {

// Marks the overlay among the card's children (compared by address).
char kOverlayMarker = 0;  // non-const: only its address is used, as a user_data tag

lv_obj_t *find_overlay(lv_obj_t *root) {
  const uint32_t count = lv_obj_get_child_count(root);
  for (uint32_t i = count; i > 0; --i) {  // it is added last
    lv_obj_t *child = lv_obj_get_child(root, static_cast<int32_t>(i - 1));
    if (lv_obj_get_user_data(child) == &kOverlayMarker) {
      return child;
    }
  }
  return nullptr;
}

lv_obj_t *make_overlay(lv_obj_t *root) {
  lv_obj_t *overlay = lv_obj_create(root);
  lv_obj_remove_style_all(overlay);
  lv_obj_set_user_data(overlay, &kOverlayMarker);
  lv_obj_add_style(overlay, &lv_theme_canary::card_style(), 0);
  // Over the card's content, outside its flex flow, absorbing taps (clickable, no handler: the click
  // does not bubble to the card's own handler).
  lv_obj_add_flag(overlay,
                  static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_FLOATING | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_remove_flag(overlay, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *label = lv_label_create(overlay);
  lv_obj_add_style(label, &lv_theme_canary::value_warning_style(), 0);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
  return overlay;
}

void on_size_changed(lv_event_t *event) {
  lv_obj_t *root = static_cast<lv_obj_t *>(lv_event_get_target(event));
  const WidgetMinSize *min = widget_min_size(
      static_cast<WidgetType>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event))));
  if (min == nullptr) {
    return;
  }
  const int32_t w = lv_obj_get_width(root);
  const int32_t h = lv_obj_get_height(root);
  lv_obj_t *overlay = find_overlay(root);
  if (!widget_too_small(*min, w, h)) {
    if (overlay != nullptr) {
      lv_obj_add_flag(overlay, LV_OBJ_FLAG_HIDDEN);
    }
    return;
  }

  if (overlay == nullptr) {
    overlay = make_overlay(root);
  }
  lv_obj_remove_flag(overlay, LV_OBJ_FLAG_HIDDEN);
  // Over the whole card: a floating child is placed from the content box, so step back out by the padding
  // (a selectable's card has extra side padding that would otherwise leave a sliver nothing to draw in).
  const int32_t cw = w;
  const int32_t ch = h;
  lv_obj_set_pos(overlay,
                 -(lv_obj_get_style_pad_left(root, LV_PART_MAIN) +
                   lv_obj_get_style_border_width(root, LV_PART_MAIN)),
                 -(lv_obj_get_style_pad_top(root, LV_PART_MAIN) +
                   lv_obj_get_style_border_width(root, LV_PART_MAIN)));
  lv_obj_set_size(overlay, cw, ch);

  // As much of the message as fits: symbol + "Too small" + the minimum, then the symbol and "Too small",
  // then the symbol alone, then (a sliver) just the filled card.
  char full[48];
  std::snprintf(full, sizeof(full), LV_SYMBOL_WARNING " Too small\nmin %dx%d",
                static_cast<int>(min->min_w), static_cast<int>(min->min_h));
  const char *candidates[] = {full, LV_SYMBOL_WARNING " Too small", LV_SYMBOL_WARNING};
  const lv_font_t *const fonts[] = {lv_theme_canary::font_small(), &lv_font_montserrat_14};
  lv_obj_t *label = lv_obj_get_child(overlay, 0);
  bool placed = false;
  for (const char *text : candidates) {
    bool fits = false;
    const lv_font_t *font = lv_text_fit::largest_fitting(text, cw, ch, fonts, 2, true, &fits);
    if (fits) {
      lv_label_set_text(label, text);
      lv_obj_set_style_text_font(label, font, 0);
      lv_obj_set_width(label, cw);
      lv_obj_center(label);
      lv_obj_remove_flag(label, LV_OBJ_FLAG_HIDDEN);
      placed = true;
      break;
    }
  }
  if (!placed) {
    lv_obj_add_flag(label, LV_OBJ_FLAG_HIDDEN);
  }
}

}  // namespace

void widget_size_guard_attach(lv_obj_t *root, WidgetType type) {
  if (root == nullptr || widget_min_size(type) == nullptr) {
    return;
  }
  lv_obj_add_event_cb(root, on_size_changed, LV_EVENT_SIZE_CHANGED,
                      reinterpret_cast<void *>(static_cast<uintptr_t>(type)));
}

lv_obj_t *widget_size_guard_overlay(lv_obj_t *root) {
  return root == nullptr ? nullptr : find_overlay(root);
}

bool widget_size_guard_showing(lv_obj_t *root) {
  lv_obj_t *overlay = widget_size_guard_overlay(root);
  return overlay != nullptr && !lv_obj_has_flag(overlay, LV_OBJ_FLAG_HIDDEN);
}
