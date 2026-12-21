#pragma once

#include "lvgl.h"
#include "widgets/lv_led_row_adapter.h"

// Elastic's "Single Color View"/"Multi Color View" widgets generalized
// into one LVGL-only presentation: an lv_led-based swatch (same flat,
// square look as LVBooleanBox -- see lv_theme_canary::led_style()),
// on the same raised card every Tier 1 widget shares (see
// lv_theme_canary::card_style()), that can show any color, not just
// a fixed true/false pair. See LVBooleanBox for the boolean-specific,
// unboxed version this generalizes, and nt4_widgets/nt4_color_view.h
// for how a color is actually decoded off an NT4 topic.
//
// https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#single-color-view
// https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#multi-color-view
class LVColorView {
public:
  LVColorView(lv_obj_t *parent, const char *key);

  ~LVColorView();

  LVColorView(const LVColorView &) = delete;

  LVColorView &operator=(const LVColorView &) = delete;

  void set_color(lv_color_t color);

  lv_obj_t *object() const;

  lv_obj_t *key_label() const;

  lv_obj_t *led() const;

protected:
  // Forces the next set_color() call to repaint the LED even if the
  // new color matches the cached one -- same purpose as
  // LVBooleanBox::invalidate_cached_value(), for a subclass that
  // paints the LED out-of-band (e.g. NT4ColorView's "no data yet"
  // indicator).
  void invalidate_cached_color();

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *led_slot_ = nullptr;
  lv_obj_t *led_ = nullptr;
  lv_led_row::Adapter adapter_;  // follows the card's size: key + LED, LED alone, or stacked

  lv_color_t color_ = {};
  bool has_color_ = false;

  void create(lv_obj_t *parent, const char *key);
};
