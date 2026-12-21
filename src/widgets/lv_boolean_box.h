#pragma once

#include "lvgl.h"
#include "widgets/lv_led_row_adapter.h"
#include "lv_theme_canary.h"

// Elastic's "Boolean Box" widget -- the simplest FRC dashboard widget:
// shows one of two solid colors depending on a boolean value (green for
// true, red for false, by default -- both configurable), plus a label
// describing what the value means.
//
// https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#boolean-box
//
// Built on lv_led: the LED's color carries the true/false state, always
// shown at full brightness. lv_led_on()/lv_led_off()'s built-in
// brightness toggle isn't used here, since Elastic's Boolean Box always
// shows one of two distinct hues rather than one color dimming on/off.
// On the same raised card_style() card every widget on the dashboard
// shares (see lv_theme_canary.h).
class LVBooleanBox {
public:
  LVBooleanBox(lv_obj_t *parent, const char *key, bool initial_value = false);

  ~LVBooleanBox();

  LVBooleanBox(const LVBooleanBox &) = delete;

  LVBooleanBox &operator=(const LVBooleanBox &) = delete;

  void set_value(bool value);

  bool value() const;

  // Elastic's Boolean Box defaults to green/red and allows overriding
  // both per-widget; these default to the theme's success (green) and
  // danger (red) colors -- neither follows the customizable accent --
  // and can be overridden the same way.
  void set_true_color(lv_color_t color);

  void set_false_color(lv_color_t color);

  lv_obj_t *object() const;

  lv_obj_t *key_label() const;

  lv_obj_t *led() const;

  void set_key_font(const lv_font_t *font);

  // Re-apply theme colors when the accent color changes.
  void refresh_theme();

  // Check if the accent theme generation has moved since the last refresh.
  bool theme_changed() const {
    return theme_generation_ != lv_theme_canary::generation();
  }

protected:
  // Forces the next set_value() call to repaint the LED even if the
  // new value matches the cached one. For subclasses that paint the
  // LED out-of-band (e.g. a "no data yet" indicator that isn't
  // true_color_/false_color_) and need normal true/false coloring to
  // resume correctly afterward -- without this, set_value() could
  // see a value matching what was cached from before the out-of-band
  // paint and skip repainting entirely.
  void invalidate_cached_value();

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *led_slot_ = nullptr;
  lv_obj_t *led_ = nullptr;
  lv_led_row::Adapter adapter_;  // follows the card's size: key + LED, LED alone, or stacked

  lv_color_t true_color_;
  lv_color_t false_color_;

  bool value_ = false;
  bool has_value_ = false;

  uint32_t theme_generation_ = 0;

  void create(lv_obj_t *parent, const char *key);
};
