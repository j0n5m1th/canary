#pragma once

#include <cstdint>

// Pure decision logic behind NT4ToggleSwitch (no LVGL, no NT4): what a tap
// publishes, and what the switch shows, from what the widget knows about the
// boolean it is bound to.
//
// The same reasoning as CommandButtonState applies. A real ntcore server never
// sends a client its own writes back, so after a tap the board's cached copy of
// the topic stays at its old value; a poll that re-read it would flip the
// switch straight back and the next tap would send the same value again. The
// widget therefore holds its own idea of the value: set by a tap (the local
// echo) and by every value the robot actually delivers, which the caller
// detects by the topic's generation counter moving, so a stale cached value is
// never re-read and a later robot update always wins over an earlier echo.
//
// Unlike a command, a toggle has no "pressed hold": the switch simply shows the
// value. Until the robot has delivered one (or a tap has set one) the value is
// unknown, and the switch shows that rather than a guessed "off"; a tap on an
// unknown switch sends `true` (a switch that has never been seen on is off).
class ToggleSwitchState {
public:
  // What a tap sends: the opposite of the known value (true while unknown).
  // Records the local echo.
  bool tap() {
    known_ = true;
    on_ = !on_;
    return on_;
  }

  // True when `generation` (nt4_value_generation_ref(); 0 = no value yet) is
  // a value this object has not taken yet, i.e. the caller should read the
  // topic and pass it to on_robot_value(). Cheap enough for every main-loop
  // iteration.
  bool has_new_value(uint32_t generation) const {
    return generation != 0 && generation != seen_generation_;
  }

  // A generation whose value could not be read as a boolean: remembered so
  // the caller does not retry it on every pass.
  void skip_value(uint32_t generation) {
    seen_generation_ = generation;
  }

  // A value the robot delivered; overrides any earlier tap's echo.
  void on_robot_value(uint32_t generation, bool on) {
    seen_generation_ = generation;
    known_ = true;
    on_ = on;
  }

  // Whether any value (the robot's, or a tap's echo) has been seen.
  bool known() const {
    return known_;
  }

  // The value to show. false while unknown.
  bool on() const {
    return on_;
  }

private:
  bool known_ = false;
  bool on_ = false;
  uint32_t seen_generation_ = 0;
};
