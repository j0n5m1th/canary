#pragma once

#include <cstddef>

#include "lvgl.h"
#include "widgets/lv_text_fit.h"

// Elastic's "Match Time" widget: a prominent countdown card, colored
// normal/warning/critical as time runs low (see lv_match_time_format.h
// for the exact thresholds), on the same raised surface-colored card
// every Tier 1 widget uses (see lv_theme_canary::card_style()) --
// this is the one that motivated adding it in the first place, since a
// driver needs to spot the match clock at a glance without reading a
// label first.
//
// https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#match-time
class LVMatchTime {
public:
  LVMatchTime(lv_obj_t *parent, const char *key);

  ~LVMatchTime();

  LVMatchTime(const LVMatchTime &) = delete;

  LVMatchTime &operator=(const LVMatchTime &) = delete;

  // seconds_remaining follows FRC's own convention: negative means "no
  // match clock running right now" (shown as "--:--"), not an error --
  // see lv_match_time_format.h.
  void set_seconds_remaining(double seconds_remaining);

  lv_obj_t *object() const;

private:
  lv_obj_t *root_ = nullptr;
  lv_obj_t *key_label_ = nullptr;
  lv_obj_t *value_label_ = nullptr;

  // The clock follows the card's size: the largest font that fits, the key above it when there is room.
  void update_layout();
  static void on_size_changed(lv_event_t *event);
  int32_t laid_out_w_ = 0;
  int32_t laid_out_len_ = 0;  // length of the reading the font was last fitted to
  int32_t laid_out_h_ = 0;

  int last_band_ = -1;  // -1 == not yet painted, forces the first repaint

  static constexpr size_t kValueTextMax = 16;
  char value_text_[kValueTextMax] = {};

  void create(lv_obj_t *parent, const char *key);
};
