#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_bound_topic.h"
#include "widgets/lv_toggle_switch.h"
#include "widgets/toggle_switch_state.h"

// NT4-integrated Toggle Switch: Elastic's "Toggle Switch", a writable boolean.
// `topic` is the boolean leaf topic itself (e.g. "/Tunables/Shooter/Enabled"):
// the widget shows its value and a tap writes the opposite back to the same
// topic, so unlike NT4CommandButton (which derives "<base>/running") it binds
// to the one leaf like every readout, and page_manager subscribes it the usual
// way. It also declares a boolean publisher on that topic (the dynamic pool,
// nt4_publish_bool_start()) for the writes.
//
// Wire round-trip note: the server never sends a client its own writes, so the
// board's cached copy of the topic does not learn about a tap. The widget keeps
// its own copy of the value (ToggleSwitchState): a tap sets it (the local echo)
// and the topic is read only when its generation moves, i.e. when the robot (or
// another client) actually delivered something, which then wins. Until a value
// has arrived the switch is drawn dimmed. Taps are ignored until NT4 is
// connected and the clock is synced (an unsynced timestamp would lose "largest
// timestamp wins" and the robot would ignore the write), and when the publisher
// pool was full.
//
// A topic that is not a boolean is never read (so the switch stays dimmed); the
// board's boolean publish to it would be refused by the server.
class NT4ToggleSwitch {
public:
  NT4ToggleSwitch(lv_obj_t *parent, const char *key, const char *topic);

  ~NT4ToggleSwitch();

  NT4ToggleSwitch(const NT4ToggleSwitch &) = delete;

  NT4ToggleSwitch &operator=(const NT4ToggleSwitch &) = delete;

  // Call once per main-loop iteration. Takes the topic's value when the robot
  // delivered a new one (generation moved) and keeps the switch in step.
  void poll();

  lv_obj_t *object() const;

  // For tests: the presentation and the state.
  LVToggleSwitch &view() {
    return switch_;
  }
  const ToggleSwitchState &state() const {
    return state_;
  }

private:
  LVToggleSwitch switch_;
  ToggleSwitchState state_;

  NT4BoundTopic topic_;

  // A tap was ignored (not synced / not connected) and logged; cleared by the next tap that
  // acts, so a long outage logs once, not per tap.
  bool logged_ignored_tap_ = false;

  // pubuid handle from nt4_publish_bool_start(), or NT4_INVALID_PUBUID if the pool was full.
  uint32_t pubuid_;

  static void on_click_trampoline(lv_event_t *e);

  void on_click();
};
