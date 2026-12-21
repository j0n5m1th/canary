#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_number_slider.h"

#include <cstring>

#include "pico/time.h"

#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_publish.h"
#include "nt4_numeric_value.h"
#include "nt4_widgets/nt4_tap_gate.h"
#include "widgets/page_modal.h"
#include "widgets/lv_click_guard.h"

// ============================================================================
// Constructor / destructor
// ============================================================================

NT4NumberSlider::NT4NumberSlider(lv_obj_t *parent, const char *key, const char *topic,
                                 double min_value, double max_value, uint8_t decimals)
    : gauge_(parent, key, min_value, max_value, decimals, /*interactive=*/true),
      state_(min_value, max_value, decimals) {
  topic_.set(topic);

  // page_manager owns the subscription to `topic` (WidgetDescriptor::topic); this widget only
  // owns its publisher.
  pubuid_ = nt4_publish_double_start(topic_.name());

  lv_obj_t *bar = gauge_.bar();
  lv_obj_add_event_cb(bar, on_event_trampoline, LV_EVENT_PRESSED, this);
  lv_obj_add_event_cb(bar, on_event_trampoline, LV_EVENT_VALUE_CHANGED, this);
  lv_obj_add_event_cb(bar, on_event_trampoline, LV_EVENT_RELEASED, this);
  lv_obj_add_event_cb(bar, on_event_trampoline, LV_EVENT_PRESS_LOST, this);
}

NT4NumberSlider::~NT4NumberSlider() {
  // (modal_hold_ releases the gate if a page change interrupted the press)
  nt4_publish_double_stop(pubuid_);
}

void NT4NumberSlider::set_unit(const char *unit) {
  gauge_.set_unit(unit);
}

// ============================================================================
// Poll
// ============================================================================

void NT4NumberSlider::poll() {
  // Runs every main-loop iteration: the generation check is one cheap lookup, the read happens
  // only when the robot actually delivered a value.
  const uint32_t generation = topic_.generation();
  if (!state_.has_new_value(generation)) {
    return;
  }

  NT4NumericValue numeric;
  if (!nt4_read_numeric_value(topic_, &numeric)) {
    state_.skip_value(generation);  // not a number: don't re-read it every pass
    return;
  }
  const double value = numeric.type == NT4NumericValueType::kDouble
                           ? numeric.as_double
                           : static_cast<double>(numeric.as_int);
  if (state_.on_robot_value(generation, value)) {
    show_state();
  }
}

// ============================================================================
// Touch handling
// ============================================================================

void NT4NumberSlider::on_event_trampoline(lv_event_t *e) {
  auto *self = static_cast<NT4NumberSlider *>(lv_event_get_user_data(e));
  if (self == nullptr) {
    return;
  }
  switch (lv_event_get_code(e)) {
    case LV_EVENT_PRESSED:
      self->on_pressed();
      break;
    case LV_EVENT_VALUE_CHANGED:
      self->on_moved();
      break;
    case LV_EVENT_RELEASED:
    case LV_EVENT_PRESS_LOST:
      self->on_released();
      break;
    default:
      break;
  }
}

bool NT4NumberSlider::can_publish() const {
  // The shared widget write gate (src/nt4_widgets/nt4_tap_gate.h): while it is closed, a touch
  // does nothing, not even visually.
  return nt4_link_allows_publish(pubuid_);
}

void NT4NumberSlider::on_pressed() {
  if (pressed_) {
    return;
  }
  pressed_ = true;
  // The board's touch tracker calls a horizontal drag a page swipe: keep navigation off while the
  // finger is on the slider and for the gate's hold-off after (ended in on_released()).
  modal_hold_.acquire();

  press_blocked_ = lv_click_guard_touch_is_dark() || !can_publish();
  if (press_blocked_) {
    if (!logged_blocked_press_) {
      logged_blocked_press_ = true;
      debug_log_trace_linef(
          "[NumberSlider] %s: touch ignored (connected=%d synced=%d publisher=%d)", topic_.name(),
          nt4_is_connected() ? 1 : 0, nt4_clock_sync_has_offset() ? 1 : 0,
          pubuid_ != NT4_INVALID_PUBUID ? 1 : 0);
    }
    return;
  }
  logged_blocked_press_ = false;
  state_.begin_drag();
}

void NT4NumberSlider::on_moved() {
  if (!pressed_) {
    return;
  }
  // The dark flag is only certain a moment after the press: a drag that turns out to belong to a
  // touch that woke the screen is blocked from there on.
  if (!press_blocked_ && lv_click_guard_touch_is_dark()) {
    press_blocked_ = true;
    state_.end_drag(0);
  }
  if (press_blocked_) {
    show_state();  // snap back: the slider ignores this touch
    return;
  }
  // The gate can close mid-drag (the robot becomes enabled): same treatment as the dark touch --
  // end the drag, snap back, and require a fresh press. The write siblings re-check
  // nt4_link_allows_publish() at their sends too (src/nt4_widgets/nt4_selectable.cpp).
  if (!can_publish()) {
    press_blocked_ = true;
    state_.end_drag(0);
    show_state();
    return;
  }

  const int32_t position = lv_bar_get_value(gauge_.bar());
  const NumberSliderSend what = state_.drag_to(position, uptime_ms());
  show_state();
  send(what);
}

void NT4NumberSlider::on_released() {
  if (!pressed_) {
    return;
  }
  pressed_ = false;
  modal_hold_.release();

  if (press_blocked_) {
    press_blocked_ = false;
    show_state();
    return;
  }
  // The gate may have closed since the last move: discard the final value and snap back, the same
  // way the dark touch discards the whole drag; only a fresh gesture publishes (nt4_tap_gate.h).
  if (!can_publish()) {
    state_.end_drag(0);
    show_state();
    return;
  }
  const NumberSliderSend what = state_.end_drag(uptime_ms());
  show_state();
  send(what);
}

void NT4NumberSlider::send(const NumberSliderSend &what) {
  if (what.send) {
    nt4_publish_double_set(pubuid_, what.value);
  }
}

void NT4NumberSlider::show_state() {
  if (state_.known()) {
    gauge_.set_value(state_.value());
  } else {
    // Nothing seen yet: the reading stays "--" and the handle goes back to the start.
    lv_bar_set_value(gauge_.bar(), 0, LV_ANIM_OFF);
  }
}

lv_obj_t *NT4NumberSlider::object() const {
  return gauge_.object();
}
