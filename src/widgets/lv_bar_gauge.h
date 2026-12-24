#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "widgets/lv_bar_gauge_layout.h"

// Elastic's "Number Bar" widget, generalized to also cover "Voltage
// View" (which is the same shape with a fixed range and threshold
// colors baked in by its NT4 wrapper -- see nt4_widgets/nt4_voltage_view.h):
// a key label, a live numeric readout, and an lv_bar filling the row,
// with an optional two-threshold good/warning/danger indicator color --
// all on the raised card every Tier 1 widget shares (see
// lv_theme_canary::card_style()).
//
// https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#number-bar
// https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#voltage-view
class LVBarGauge {
public:
  LVBarGauge(lv_obj_t *parent, const char *key, double min_value, double max_value,
             uint8_t decimals = 1, bool interactive = false);

  ~LVBarGauge();

  LVBarGauge(const LVBarGauge &) = delete;

  LVBarGauge &operator=(const LVBarGauge &) = delete;

  void set_value(double value);

  // No reading: "--" and an empty bar, until the next set_value().
  void clear();

  // Enables good/warning/danger banding on the bar's indicator color:
  // value >= warn_below is accent (good), [danger_below, warn_below)
  // is warning, below danger_below is danger. The indicator stays a
  // fixed accent color (no banding) until this is called -- a generic
  // Number Bar has no inherent "high is bad" or "low is bad" meaning,
  // so banding is opt-in rather than guessed at from min/max.
  void set_thresholds(double warn_below, double danger_below);

  // The mirror-image banding for a value where HIGH is the bad
  // direction (e.g. radio bandwidth against a ~5 Mbps budget -- see
  // nt4_widgets/nt4_bandwidth_view.h): value >= danger_above is danger,
  // [warn_above, danger_above) is warning, below warn_above is good.
  // Mutually exclusive with set_thresholds() -- the last one called wins.
  void set_thresholds_high_is_bad(double warn_above, double danger_above);

  // A unit appended (verbatim) to the reading; at most 7 characters, nullptr or "" clears it.
  void set_unit(const char *unit);

  lv_obj_t *object() const;

  // The bar object: an lv_slider (a bar the finger can drag; see the constructor's
  // `interactive`) or a plain lv_bar. Its range is [0, lv_bar_gauge::kBarResolution].
  lv_obj_t *bar() const {
    return bar_;
  }

  bool interactive() const {
    return interactive_;
  }

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *value_label_ = nullptr;
  lv_obj_t *bar_ = nullptr;
  lv_obj_t *header_ = nullptr;
  char unit_[8] = {};

  // Follows the card's size (lv_bar_gauge_layout.h).
  lv_bar_gauge_layout::Plan plan_{};
  bool has_plan_ = false;
  void update_layout();
  void show_value_text(const char *text);
  void apply_layout(const lv_bar_gauge_layout::Plan &plan);
  static void on_size_changed(lv_event_t *event);

  double min_value_;
  double max_value_;
  uint8_t decimals_;
  bool interactive_;

  bool has_band_ = false;
  bool high_is_bad_ = false;
  double warn_below_ = 0.0;
  double danger_below_ = 0.0;
  double warn_above_ = 0.0;
  double danger_above_ = 0.0;
  int last_band_ = -1;                        // -1 == not yet painted, forces the first repaint
  lv_style_t *current_band_style_ = nullptr;  // Track which style is currently applied to the bar

  static constexpr size_t kValueTextMax = 32;
  char value_text_[kValueTextMax] = {};

  void create(lv_obj_t *parent, const char *key);

  void repaint_band(double value);
};
