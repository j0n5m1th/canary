#include "nt4_widgets/nt4_bound_topic.h"
#include "nt4_toggle_switch.h"

#include <cstring>

#include "debug_log.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_publish.h"
#include "nt4_widgets/nt4_tap_gate.h"
#include "widgets/lv_click_guard.h"

// ============================================================================
// Constructor / destructor
// ============================================================================

NT4ToggleSwitch::NT4ToggleSwitch(lv_obj_t *parent, const char *key, const char *topic)
    // The click callback is wired to this instance here although the rest of the object is not
    // set up yet: nothing can invoke it (a real tap) until well after construction finishes.
    : switch_(parent, key, &NT4ToggleSwitch::on_click_trampoline, this) {
  topic_.set(topic);

  // page_manager owns the subscription to `topic` (WidgetDescriptor::topic); this widget only
  // owns its publisher.
  pubuid_ = nt4_publish_bool_start(topic_.name());
  switch_.set_state(false, false);
}

NT4ToggleSwitch::~NT4ToggleSwitch() {
  nt4_publish_bool_stop(pubuid_);
}

// ============================================================================
// Poll
// ============================================================================

void NT4ToggleSwitch::poll() {
  // Runs every main-loop iteration: the generation check is one cheap lookup.
  const uint32_t generation = topic_.generation();
  if (state_.has_new_value(generation)) {
    bool on = false;
    if (topic_.get_bool(&on)) {
      state_.on_robot_value(generation, on);
    } else {
      state_.skip_value(generation);  // not a boolean: don't re-read it every pass
    }
  }
  switch_.set_state(state_.known(), state_.on());
}

// ============================================================================
// Tap handling
// ============================================================================

void NT4ToggleSwitch::on_click_trampoline(lv_event_t *e) {
  auto *self = static_cast<NT4ToggleSwitch *>(lv_event_get_user_data(e));
  // A click that is really the end of a swipe started on the card, or of a touch that only woke
  // a dark screen, must not flip the switch (see widgets/lv_click_guard.h).
  if (self != nullptr && lv_click_guard_accept(e)) {
    self->on_click();
  }
}

void NT4ToggleSwitch::on_click() {
  // An unsynced timestamp would lose "largest timestamp wins", so don't act, not even
  // visually, until the clock offset is known. No publisher (pool full) likewise.
  // The board is read-only while the robot is enabled (robot_contact::locked()): a tap does nothing.
  if (!nt4_tap_may_publish(logged_ignored_tap_, "ToggleSwitch", topic_.name(), pubuid_)) {
    return;
  }

  nt4_publish_bool_set(pubuid_, state_.tap());

  // The local echo is state_.tap() itself (the server will not send this write back); a later
  // robot value overrides it (poll()).
  switch_.set_state(state_.known(), state_.on());
}

lv_obj_t *NT4ToggleSwitch::object() const {
  return switch_.object();
}
