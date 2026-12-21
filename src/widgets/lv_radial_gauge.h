#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "lv_radial_gauge_format.h"

// Elastic's "Radial Gauge" widget: a key label above a non-interactive
// lv_arc swept over 270 degrees (a gap centered at the bottom, the
// standard gauge look), with a numeric readout of the current value
// centered inside the arc itself -- not stacked below it as a separate
// row, which is what keeps this widget's overall footprint close to
// square instead of narrow and tall. On the same raised card every
// Tier 1 widget shares (see lv_theme_canary::card_style()) -- for a
// bounded measurement like an arm/elevator position or a heading, not a
// draggable input (this project's gauges/bars are display-only for now).
//
// https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#radial-gauge
class LVRadialGauge {
public:
  // span is this gauge's page-grid column/row span -- 2 (the default),
  // 3, or 4 -- and sizes the square arc accordingly (see
  // lv_radial_gauge::arc_diameter_for_span()). The card fills its full
  // grid cell while the arc remains centered inside it.
  LVRadialGauge(lv_obj_t *parent, const char *key, double min_value, double max_value,
                uint8_t decimals = 1, uint8_t span = 2);

  ~LVRadialGauge();

  LVRadialGauge(const LVRadialGauge &) = delete;

  LVRadialGauge &operator=(const LVRadialGauge &) = delete;

  void set_value(double value);

  // A unit appended (verbatim) to the reading; at most 7 characters, nullptr or "" clears it.
  void set_unit(const char *unit);

  lv_obj_t *object() const;

private:
  void update_layout();
  void fit_reading();
  char unit_[8] = {};
  bool reading_owned_ = false;  // the label holds its own copy of the text (so "..." can cut it)
  static void on_size_changed(lv_event_t *event);
  lv_radial_gauge::Plan plan_{};
  bool has_plan_ = false;

  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *arc_ = nullptr;
  lv_obj_t *value_label_ = nullptr;

  double min_value_;
  double max_value_;
  uint8_t decimals_;

  static constexpr size_t kValueTextMax = 32;
  char value_text_[kValueTextMax] = {};

  void create(lv_obj_t *parent, const char *key, int32_t arc_size);
};
