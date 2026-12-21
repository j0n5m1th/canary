#include "lv_color_view.h"

#include "lv_theme_canary.h"
#include "widgets/lv_card_row.h"

namespace {

// Same size as LVBooleanBox's LED -- these two widgets are visually
// interchangeable rows on a page, just with a different color rule.
constexpr int32_t kLedDiameter = 16;

// See LVBooleanBox's own kLedSlotWidth comment -- same reasoning,
// same value, kept as its own local constant rather than shared since
// each widget's create() is otherwise fully self-contained.
constexpr int32_t kLedSlotWidth = 28;

}  // namespace

LVColorView::LVColorView(lv_obj_t *parent, const char *key) {
  create(parent, key);
}

LVColorView::~LVColorView() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);

    root_ = nullptr;
    key_label_ = nullptr;
    led_slot_ = nullptr;
    led_ = nullptr;
  }
}

void LVColorView::create(lv_obj_t *parent, const char *key) {
  // Root container: the shared card and key label every Tier-1 readout row starts
  // from (see widgets/lv_card_row.h).
  const lv_card_row::Row row = lv_card_row::create(parent, key);
  root_ = row.root;
  key_label_ = row.key_label;

  // ------------------------------------------------------------------------
  // LED slot -- a fixed-width column at the row's right edge that
  // centers the LED both ways within it, matching LVBooleanBox (see
  // its own kLedSlotWidth comment for why this isn't derived from the
  // widget's actual column span).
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

  lv_led_set_brightness(led_, 255);

  lv_led_set_color(led_, lv_theme_canary::pending());

  // ------------------------------------------------------------------------
  // Put key and LED slot next to each other: the key stays left-
  // justified at its own natural width, and flex-grow lets it claim
  // whatever space is left once root_ is stretched to its full grid
  // cell width (see mounted_page.cpp's mount()), matching
  // LVBooleanBox.
  // ------------------------------------------------------------------------

  lv_card_row::apply_row(root_);

  lv_obj_set_flex_grow(key_label_, 1);

  // See LVBooleanBox's matching comment -- clamps key_label_ to a
  // single line with ellipsis truncation instead of wrapping at this
  // kind's narrowest allowed width.
  const lv_font_t *key_font = lv_obj_get_style_text_font(key_label_, LV_PART_MAIN);
  lv_obj_set_height(key_label_, lv_font_get_line_height(key_font));
  lv_label_set_long_mode(key_label_, LV_LABEL_LONG_MODE_DOTS);

  adapter_.attach(root_, key_label_, led_slot_, led_);
}

void LVColorView::set_color(lv_color_t color) {
  if (has_color_ && color.red == color_.red && color.green == color_.green &&
      color.blue == color_.blue) {
    return;
  }

  color_ = color;
  has_color_ = true;

  lv_led_set_color(led_, color_);
}

void LVColorView::invalidate_cached_color() {
  has_color_ = false;
}

lv_obj_t *LVColorView::object() const {
  return root_;
}

lv_obj_t *LVColorView::key_label() const {
  return key_label_;
}

lv_obj_t *LVColorView::led() const {
  return led_;
}
