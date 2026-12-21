#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_bound_topic.h"
#include "widgets/lv_bar_gauge.h"
#include "widgets/number_slider_state.h"
#include "widgets/page_modal.h"

// NT4-integrated Number Slider: Elastic's "Number Slider", a writable number.
// `topic` is the double (or int) leaf topic itself (e.g. "/Tunables/Shooter/Rpm"):
// the card shows its value, with the same key / reading / bar look and the same
// adaptive layout as a Number Bar (it IS an LVBarGauge, built around an lv_slider
// instead of an lv_bar), and dragging the bar writes the new number back to the
// same topic as a double. The range comes from the page's MinValue/MaxValue and
// the step from its Decimals (one decimal = steps of 0.1), so the number written is
// exactly the number shown.
//
// Writing: while the finger is down a changed value is published at most every
// NumberSliderState::kSendIntervalMs (the robot follows live without a flood) and
// the release publishes the final value. A press that never moved the value
// publishes nothing. Like every write-back widget it does nothing until NT4 is
// connected and the clock is synced, nor when the publisher pool was full; the
// slider then snaps back to the last known value.
//
// Wire round-trip note: the server never sends a client its own writes, so the
// board's cached copy of the topic does not learn about a drag. The widget keeps
// its own copy (NumberSliderState): the value the drag ends on stays until the
// topic's generation moves, i.e. until the robot (or another client) delivers
// something, which then wins. A robot value that arrives mid-drag does not fight
// the finger.
//
// Navigation: the board's touch tracker is independent of LVGL and calls a
// horizontal drag a page swipe, so while a finger is on the slider (and for the
// hold-off after) this registers with page_modal (widgets/page_modal.h), the same
// gate a selectable's picker uses, and the drag does not change the page. A touch that
// only woke a dark screen never moves the slider.
//
// A topic that is not numeric is never read (the reading stays "--"); the
// board's double publish to it would be refused by the server.
class NT4NumberSlider {
public:
  NT4NumberSlider(lv_obj_t *parent, const char *key, const char *topic, double min_value,
                  double max_value, uint8_t decimals);

  ~NT4NumberSlider();

  NT4NumberSlider(const NT4NumberSlider &) = delete;

  NT4NumberSlider &operator=(const NT4NumberSlider &) = delete;

  // A unit appended (verbatim) to the reading (nullptr or "" = none).
  void set_unit(const char *unit);

  // Call once per main-loop iteration. Takes the topic's value when the robot
  // delivered a new one (generation moved), unless the finger is down.
  void poll();

  lv_obj_t *object() const;

  // For tests: the presentation and the state.
  LVBarGauge &view() {
    return gauge_;
  }
  const NumberSliderState &state() const {
    return state_;
  }
  bool pressed() const {
    return pressed_;
  }

private:
  LVBarGauge gauge_;
  NumberSliderState state_;

  NT4BoundTopic topic_;

  // The finger is on the slider (page_modal was told, and must be told it ended).
  bool pressed_ = false;
  PageModalHold modal_hold_;  // the navigation gate, held while the finger is down
  // This press may not change anything: it woke a dark screen, or nothing could be sent.
  bool press_blocked_ = false;
  // A blocked press was logged; cleared by the next acting press (one line per outage).
  bool logged_blocked_press_ = false;

  // pubuid handle from nt4_publish_double_start(), or NT4_INVALID_PUBUID if the pool was full.
  uint32_t pubuid_;

  static void on_event_trampoline(lv_event_t *e);

  void on_pressed();
  void on_moved();
  void on_released();

  // Redraws the slider and reading from the state's value (or the minimum while unknown).
  void show_state();
  void send(const NumberSliderSend &what);
  bool can_publish() const;
};
