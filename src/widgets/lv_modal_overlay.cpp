#include "widgets/lv_modal_overlay.h"

#include "widgets/lv_click_guard.h"
#include "widgets/lv_theme_canary.h"

namespace lv_modal_overlay {
namespace theme = lv_theme_canary;

Parts build(lv_obj_t *parent, const Config &cfg) {
  Parts parts;

  // The overlay: opaque and full-screen on the top layer, created after (so above) the page and
  // the page indicator, so nothing of the page or the indicator shows through, and every touch
  // lands on it instead of on a card underneath.
  parts.overlay = lv_obj_create(parent);
  lv_obj_remove_style_all(parts.overlay);
  lv_obj_remove_flag(parts.overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(parts.overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_size(parts.overlay, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(parts.overlay, theme::background(), 0);
  lv_obj_set_style_bg_opa(parts.overlay, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(parts.overlay, cfg.inset_px, 0);
  lv_obj_set_style_pad_row(parts.overlay, 4, 0);  // a little air between the header and the list
  lv_obj_set_flex_flow(parts.overlay, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(parts.overlay, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START,
                        LV_FLEX_ALIGN_START);

  if (cfg.header_height > 0) {
    // Header: the close button, then the title.
    parts.header = lv_obj_create(parts.overlay);
    lv_obj_remove_style_all(parts.header);
    lv_obj_remove_flag(parts.header, LV_OBJ_FLAG_SCROLLABLE);
    if (cfg.event_bubble) {
      lv_obj_add_flag(parts.header, LV_OBJ_FLAG_EVENT_BUBBLE);
    } else {
      // Not a touch target at all: a new lv_obj starts out clickable, and a clickable header
      // would swallow the touches that belong to the overlay.
      lv_obj_remove_flag(parts.header, LV_OBJ_FLAG_CLICKABLE);
    }
    lv_obj_set_size(parts.header, LV_PCT(100), cfg.header_height);
    lv_obj_set_flex_flow(parts.header, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(parts.header, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(parts.header, 12, 0);

    // The X: a surface chip that dips to the divider color under the finger. The click guard
    // records where each press began, so a swipe or a waking touch that ends on it is not a
    // close -- the owner's CLICKED handler asks lv_click_guard_accept(); the owner adds that
    // handler, and any tap margin of its own.
    parts.close_button = lv_obj_create(parts.header);
    lv_obj_remove_style_all(parts.close_button);
    lv_obj_remove_flag(parts.close_button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(parts.close_button, cfg.close_width, cfg.header_height);
    lv_obj_set_style_bg_color(parts.close_button, theme::surface(), 0);
    lv_obj_set_style_bg_opa(parts.close_button, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(parts.close_button, theme::divider(), LV_STATE_PRESSED);
    lv_obj_set_style_radius(parts.close_button, 6, 0);
    if (cfg.event_bubble) {
      lv_obj_add_flag(parts.close_button,
                      static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_EVENT_BUBBLE));
    }
    lv_click_guard_attach(parts.close_button);

    lv_obj_t *cross = lv_label_create(parts.close_button);
    lv_label_set_text(cross, LV_SYMBOL_CLOSE);
    lv_obj_set_style_text_font(cross, theme::font_prominent(), 0);
    lv_obj_set_style_text_color(cross, theme::text_primary(), 0);
    lv_obj_center(cross);

    // The title: the same key look every card's key uses, one line ending in "..." beyond the
    // header's width (both callers cap it to font_normal()'s line, and it takes what the X
    // leaves over).
    parts.title_label = lv_label_create(parts.header);
    lv_label_set_text(parts.title_label, cfg.title_text != nullptr ? cfg.title_text : "");
    lv_obj_add_style(parts.title_label, &theme::key_style(), 0);
    lv_label_set_long_mode(parts.title_label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_flex_grow(parts.title_label, 1);
    lv_obj_set_height(parts.title_label, lv_font_get_line_height(theme::font_normal()));
  }

  // The list: takes everything under the header, scrolls vertically only. No momentum and no
  // elastic bounce, and the scroll never chains to the overlay: a finger that lifts stops the
  // list where it is, so a tap right after a drag is never mistaken for the tap that stops a
  // glide, and the list never overshoots.
  parts.list = lv_obj_create(parts.overlay);
  lv_obj_remove_style_all(parts.list);
  if (cfg.event_bubble) {
    lv_obj_add_flag(parts.list, LV_OBJ_FLAG_EVENT_BUBBLE);
  }
  const lv_obj_flag_t no_glide = static_cast<lv_obj_flag_t>(
      LV_OBJ_FLAG_SCROLL_MOMENTUM | LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_CHAIN);
  lv_obj_remove_flag(parts.list, no_glide);
  lv_obj_set_scroll_dir(parts.list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(parts.list, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_width(parts.list, LV_PCT(100));
  lv_obj_set_flex_grow(parts.list, 1);
  lv_obj_set_flex_flow(parts.list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(parts.list, 0, 0);
  // A thin scrollbar in the divider color.
  lv_obj_set_style_width(parts.list, 3, LV_PART_SCROLLBAR);
  lv_obj_set_style_radius(parts.list, 2, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(parts.list, theme::divider(), LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(parts.list, LV_OPA_COVER, LV_PART_SCROLLBAR);

  return parts;
}

}  // namespace lv_modal_overlay
