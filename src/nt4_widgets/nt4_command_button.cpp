#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_command_button.h"

#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_publish.h"
#include "nt4_widgets/nt4_tap_gate.h"
#include "widgets/lv_click_guard.h"

// ============================================================================
// Constructor
// ============================================================================

NT4CommandButton::NT4CommandButton(lv_obj_t *parent, const char *key, const char *topic)
    // button_'s click callback is wired to this instance via `this` here,
    // even though the rest of this object (topic_/running_topic_/pubuid_
    // below) isn't set up yet -- safe, since nothing can actually invoke
    // the callback (a real user tap) until well after construction
    // finishes; see this class's own header comment.
    : button_(parent, key, &NT4CommandButton::on_click_trampoline, this) {
  nt4_copy_topic_name(topic_, topic);

  std::snprintf(running_topic_, sizeof(running_topic_), "%s/running", topic_);

  // This widget reads only "<topic>/running", never its descriptor topic: the page subscribes that
  // one (widget_factory_topics()), the widget publishes it.
  pubuid_ = nt4_publish_bool_start(running_topic_);
}

NT4CommandButton::~NT4CommandButton() {
  nt4_publish_bool_stop(pubuid_);
}

// ============================================================================
// Poll
// ============================================================================

void NT4CommandButton::poll() {
  // Runs every main-loop iteration: the generation check is one cheap
  // lookup, and the clock is read only while a pressed hold is pending.
  const uint32_t generation = nt4_value_generation_ref(&running_topic_ref_, running_topic_);
  if (state_.has_new_value(generation)) {
    bool running = false;
    if (nt4_get_bool_ref(&running_topic_ref_, running_topic_, &running)) {
      state_.on_robot_value(generation, running);
    } else {
      state_.skip_value(generation);  // not a boolean: don't re-read it every pass
    }
  }

  const uint32_t now_ms = state_.holding() ? uptime_ms() : 0;
  button_.set_running(state_.displayed_running(now_ms));
}

// ============================================================================
// Tap handling
// ============================================================================

void NT4CommandButton::on_click_trampoline(lv_event_t *e) {
  auto *self = static_cast<NT4CommandButton *>(lv_event_get_user_data(e));
  // A click that is really the end of a swipe started on the button, or of a touch that only woke
  // a dark screen, must not run or cancel a command (see widgets/lv_click_guard.h).
  if (self != nullptr && lv_click_guard_accept(e)) {
    self->on_click();
  }
}

void NT4CommandButton::on_click() {
  // An unsynced timestamp (raw local uptime) would lose "largest
  // timestamp wins" and the robot would ignore the write, so don't act,
  // not even visually, until the clock offset is known. No publisher
  // (pool full) likewise: nothing could be sent.
  // The board is read-only while the robot is enabled (robot_contact::locked()): a tap does nothing.
  if (!nt4_tap_may_publish(logged_ignored_tap_, "CommandButton", running_topic_, pubuid_)) {
    return;
  }

  // Cancel if the command is known to be running, start otherwise (the
  // schedule-if-not-already/cancel-if-scheduled contract Command.java's
  // own running setter implements: tap to run, tap again to cancel).
  const uint32_t now_ms = uptime_ms();
  const bool new_value = state_.tap(now_ms);
  nt4_publish_bool_set(pubuid_, new_value);

  // The local echo is state_.tap() itself: the server will not send this
  // write back to us and the robot's confirmation (if it ever differs
  // from what it already had) may be suppressed, so our own copy is the
  // only thing that knows. A later robot value overrides it (poll()).
  button_.set_running(state_.displayed_running(now_ms));
}

lv_obj_t *NT4CommandButton::object() const {
  return button_.object();
}
