#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "widgets/command_button_state.h"
#include "widgets/lv_command_button.h"

// NT4-integrated Command Tunable Button: Elastic's "Command" widget
// (https://frc-elastic.gitbook.io/docs/additional-features-and-references/widgets-list-and-properties-reference#command),
// bound to a WPILib 2027 Tunables `Command` published via
// `Tunables.publish("<name>", myCommand)` (see the Command class's own
// `publishTunable()`, which is what puts these two sub-topics on the
// wire). This is this project's first *actionable* (write-back) widget.
//
// `topic` here is the ComplexTunable's own base path (e.g. "/Tunables/hi"
// for a robot-side `Tunables.publish("hi", myCommand)`) -- unlike every
// other NT4 widget kind, which binds directly to one leaf topic, a
// Command has no value AT that exact path; this class derives the one
// leaf sub-topic it actually needs ("<topic>/running", a plain mutable
// boolean per Command.java -- "name" isn't read at all, since this
// widget's own label is `key`, matching the custom-pages wire format's
// existing "default label = topic's last path segment" convention, which
// already produces the entry key -- "hi" -- for free when `topic` is the
// base path). Tapping the button toggles "running": publishes `true` to
// request scheduling if this widget last saw it not running, `false` to
// request cancellation if it last saw it running -- exactly the
// schedule-if-not-already/cancel-if-scheduled contract Command.java's own
// `running` setter implements, so this behaves as a toggle (tap to run,
// tap again while running to cancel), not a one-shot fire button.
//
// Wire round-trip note (verified against a real ntcore server and robot):
// the server never sends a client its own writes, and the robot's own
// confirming `running = true` is dropped by ntcore's duplicate suppression
// (its last network value already is true). So this board's cached
// `<topic>/running` never learns about a tap; this widget keeps its own
// copy of the state instead (CommandButtonState, widgets/
// command_button_state.h): a tap sets it (the local echo), and the topic
// is read only when its generation moves, i.e. when the robot actually
// delivered something, which then wins. The button shows the pressed color
// while the command is running (and for a short minimum after a start, so
// an instant command is visible), and a tap while it is running cancels.
// Taps are ignored until the NT4 clock is synced: an unsynced timestamp
// would lose "largest timestamp wins" and the robot would ignore the write.
class NT4CommandButton {
public:
  NT4CommandButton(lv_obj_t *parent, const char *key, const char *topic);

  ~NT4CommandButton();

  // The one topic this widget reads ("<topic>/running"). The page holds its subscription for as long
  // as the widget is up (widget_factory_topics()); the widget only reads it.
  const char *running_topic() const {
    return running_topic_;
  }

  NT4CommandButton(const NT4CommandButton &) = delete;

  NT4CommandButton &operator=(const NT4CommandButton &) = delete;

  // Call once per main-loop iteration. Takes "<topic>/running" when the
  // robot delivered a new value (generation moved), and keeps the
  // button's color in step with the known state and the pressed hold.
  void poll();

  lv_obj_t *object() const;

private:
  // Fits a schema topic name: PAGE_DEF_TOPIC_MAX (63) + NUL; deliberately
  // shorter than the topic table's NT4_TOPIC_NAME_MAX (68).
  static constexpr size_t kTopicNameMax = 64;
  static constexpr size_t kRunningTopicMax = 80;  // topic + "/running" + NUL, with headroom

  LVCommandButton button_;
  CommandButtonState state_;

  char topic_[kTopicNameMax] = {};
  char running_topic_[kRunningTopicMax] = {};
  nt4_topic_ref_t running_topic_ref_ = {};

  // A tap was ignored (not synced / not connected) and logged; cleared
  // by the next tap that acts, so a long outage logs once, not per tap.
  bool logged_ignored_tap_ = false;

  // pubuid handle from nt4_publish_bool_start() (nt4_publish.h), or
  // NT4_INVALID_PUBUID if the dynamic-publisher pool was full at
  // construction time -- on_click() no-ops in that case (checked by
  // nt4_publish_bool_set() itself).
  uint32_t pubuid_;

  static void on_click_trampoline(lv_event_t *e);

  void on_click();
};
