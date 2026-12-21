#include "lv_boolean_box.h"

#include "lv_theme_canary.h"
#include "widgets/lv_card_row.h"

namespace {

// Small enough to sit comfortably next to a label in a compact row.
constexpr int32_t kLedDiameter = 16;

// Width of the LED's own slot at the right edge of the row. Deliberately
// not derived from this widget's own actual column span: LVBooleanBox
// has no way to know the page grid's real column count (a built-in page
// like "FMS" uses a totally different, single-column grid -- see
// page_registry.cpp), so a fixed slot is the one convention that looks
// right on both. Kept narrow enough that even this kind's narrowest
// allowed custom-page card (see pages/widget_min_sizes.h) still leaves comfortable room for a
// short key label beside it.
constexpr int32_t kLedSlotWidth = 28;

}  // namespace

LVBooleanBox::LVBooleanBox(lv_obj_t *parent, const char *key, bool initial_value)
    : true_color_(lv_theme_canary::success()),
      false_color_(lv_theme_canary::danger()),
      theme_generation_(lv_theme_canary::generation()) {
  create(parent, key);

  set_value(initial_value);
}

LVBooleanBox::~LVBooleanBox() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);

    root_ = nullptr;
    key_label_ = nullptr;
    led_slot_ = nullptr;
    led_ = nullptr;
  }
}

void LVBooleanBox::create(lv_obj_t *parent, const char *key) {
  // ------------------------------------------------------------------------
  // Root container: the shared card and key label every Tier-1 readout
  // row starts from (see widgets/lv_card_row.h).
  // ------------------------------------------------------------------------

  const lv_card_row::Row row = lv_card_row::create(parent, key);
  root_ = row.root;
  key_label_ = row.key_label;

  // ------------------------------------------------------------------------
  // LED slot -- a fixed-width column at the row's right edge (see
  // kLedSlotWidth) that centers the LED both ways within it, so the
  // LED reads as sitting in "the right-most column" instead of flush
  // against the card's own edge.
  // ------------------------------------------------------------------------

  led_slot_ = lv_obj_create(root_);

  lv_obj_remove_style_all(led_slot_);

  lv_obj_set_size(led_slot_, kLedSlotWidth, LV_PCT(100));

  lv_obj_set_flex_flow(led_slot_, LV_FLEX_FLOW_ROW);

  lv_obj_set_flex_align(led_slot_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  led_ = lv_led_create(led_slot_);

  lv_obj_add_style(led_, &lv_theme_canary::led_style(), 0);

  lv_obj_set_size(led_, kLedDiameter, kLedDiameter);

  // Always fully lit -- the color (set in set_value()) carries the
  // true/false state, not the LED's brightness.
  lv_led_set_brightness(led_, 255);

  // ------------------------------------------------------------------------
  // Put key and LED slot next to each other: the key stays left-
  // justified at its own natural width, and flex-grow lets it claim
  // whatever space is left once root_ is stretched to its full grid
  // cell width (see mounted_page.cpp's mount()) -- the LED slot's
  // own fixed width is never touched by that growth.
  // ------------------------------------------------------------------------

  lv_card_row::apply_row(root_);

  lv_obj_set_flex_grow(key_label_, 1);

  // At this kind's narrowest allowed width (2 columns on a custom
  // page), key_label_'s share of the row can be too tight for a
  // longer label to fit on one line -- clamp it to a single line and
  // let LV_LABEL_LONG_MODE_DOTS truncate instead of wrapping (which
  // would otherwise grow the row taller than every other row on the
  // page). Same fixed-line-height trick LVKeyValue's
  // kKeyLeftValueRight layout uses, and the same reason: an
  // LV_SIZE_CONTENT height would just grow to fit wrapped text instead
  // of ever counting as "overflowed" enough to truncate.
  const lv_font_t *key_font = lv_obj_get_style_text_font(key_label_, LV_PART_MAIN);
  lv_obj_set_height(key_label_, lv_font_get_line_height(key_font));
  lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);

  adapter_.attach(root_, key_label_, led_slot_, led_);
}

void LVBooleanBox::set_value(bool value) {
  if (has_value_ && value_ == value) {
    return;
  }

  value_ = value;
  has_value_ = true;

  lv_led_set_color(led_, value_ ? true_color_ : false_color_);
}

bool LVBooleanBox::value() const {
  return value_;
}

void LVBooleanBox::invalidate_cached_value() {
  has_value_ = false;
}

// ============================================================================
// Colors
// ============================================================================

void LVBooleanBox::set_true_color(lv_color_t color) {
  true_color_ = color;

  if (has_value_ && value_) {
    lv_led_set_color(led_, true_color_);
  }
}

void LVBooleanBox::set_false_color(lv_color_t color) {
  false_color_ = color;

  if (has_value_ && !value_) {
    lv_led_set_color(led_, false_color_);
  }
}

void LVBooleanBox::refresh_theme() {
  // The true/false colors are fixed (green/red), not accent-derived, so a
  // theme change has nothing to re-resolve here beyond the generation stamp.
  theme_generation_ = lv_theme_canary::generation();
}

lv_obj_t *LVBooleanBox::object() const {
  return root_;
}

lv_obj_t *LVBooleanBox::key_label() const {
  return key_label_;
}

lv_obj_t *LVBooleanBox::led() const {
  return led_;
}

void LVBooleanBox::set_key_font(const lv_font_t *font) {
  lv_obj_set_style_text_font(key_label_, font, 0);
}
