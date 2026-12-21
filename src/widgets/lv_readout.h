#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "readout.h"
#include "widgets/lv_pool_allocated.h"
#include "widgets/lv_readout_layout.h"
#include "poll_rate_limiter.h"

// A short list of labelled readings on one card: an optional title over rows of "label ... value", each
// value colored by its level (plain, accent for good, amber for a warning, red for a fault, gray for no
// reading yet). The rows and their levels come from a readout_provider_t, so one widget serves every
// Systemcore readout preset (fault counters, IMU attitude, network throughput, CAN frame rates, robot
// state, motor-controller banks). The card shows as many rows as it has height for
// (widgets/lv_readout_layout.h), and shows "--" until the provider has a reading.
//
// The card is ONE LVGL object that draws its text itself (an LV_EVENT_DRAW_MAIN_END callback drawing
// labels straight from the reading it holds), not a label per cell: a card of eight rows built from
// objects took 11 KB of LVGL's 64 KiB pool (a page of six of them exhausted it), this takes a few hundred
// bytes, whatever the number of rows. It lives in the pool itself (LVPoolAllocated). The colors come from
// the theme's shared styles, read at draw time, so an accent change reaches it with the next redraw.
class LVReadout : public LVPoolAllocated {
public:
  LVReadout(lv_obj_t *parent, const char *title, readout_provider_t provider);
  ~LVReadout();

  LVReadout(const LVReadout &) = delete;
  LVReadout &operator=(const LVReadout &) = delete;

  void poll();
  lv_obj_t *object() const;

  // What the card is showing now, for tests and diagnostics: the arrangement its current size gives the
  // current reading, the reading, and where a visible row sits (screen coordinates; false if row i is not
  // shown).
  lv_readout::Plan plan() const;
  const readout_t &reading() const {
    return reading_;
  }
  bool row_area(size_t index, lv_area_t *out) const;
  bool title_shown() const;  // the plan has room for it and the page gave one

private:
  static constexpr size_t kTitleMax = 32;

  lv_obj_t *root_ = nullptr;
  readout_provider_t provider_ = nullptr;
  PollRateLimiter rate_limiter_{kDefaultPollRateLimitMs};
  readout_t reading_{};
  char title_[kTitleMax] = {};

  struct Geometry {
    lv_area_t inner;      // the card's content box
    int32_t first_row_y;  // top of the first row
    int32_t row_pitch;
    lv_readout::Plan plan;
  };
  Geometry geometry() const;
  void draw(lv_event_t *event) const;
  static void on_draw(lv_event_t *event);
};
