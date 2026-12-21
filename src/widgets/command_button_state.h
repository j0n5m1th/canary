#pragma once

#include <cstdint>

// Pure decision logic behind NT4CommandButton (no LVGL, no NT4): what a
// tap publishes, and what the button shows, from what the widget knows
// about the command's `running` state.
//
// Why the widget can't just show the topic's cached value: a real ntcore
// server never sends a client its own writes back, and the robot's own
// confirming `running = true` is swallowed by ntcore's duplicate
// suppression (its last network value already equals true). So after a
// tap the board's cached `running` stays at its stale value, and a poll
// that re-reads it would revert the button and make the next tap send
// `true` again (the robot ignores it, so cancel never happens). This
// object therefore holds the widget's own idea of `running`: set by a tap
// (the local echo) and by every value the robot actually delivers, which
// the caller detects by the topic's generation counter moving -- so a
// stale cached value is never re-read, and a later robot update always
// wins over an earlier echo.
//
// Separately, a command that ends in a few milliseconds (an
// InstantCommand) would flash the pressed color for less than a frame, so
// a tap that STARTS a command keeps the pressed color for at least
// kPressedHoldMs, whatever the robot reports meanwhile.
class CommandButtonState {
public:
  // Minimum time the pressed color stays up after a tap that started
  // the command.
  static constexpr uint32_t kPressedHoldMs = 250;

  // What a tap sends: cancel (false) if the command is known to be
  // running, start (true) otherwise -- from the known state, not from
  // what is on screen (the hold may still be painting a command that
  // already ended, and a tap then must start it again). Records the
  // local echo and, for a start, begins the hold.
  bool tap(uint32_t now_ms) {
    const bool value = !known_running_;
    known_running_ = value;
    holding_ = value;
    hold_until_ms_ = now_ms + kPressedHoldMs;
    return value;
  }

  // True when `generation` (nt4_value_generation_ref(); 0 = no value
  // yet) is a value this object has not taken yet, i.e. the caller
  // should read the topic and pass it to on_robot_value(). Cheap enough
  // for every main-loop iteration.
  bool has_new_value(uint32_t generation) const {
    return generation != 0 && generation != seen_generation_;
  }

  // A generation whose value could not be read as a boolean: remembered
  // so the caller does not retry it on every pass.
  void skip_value(uint32_t generation) {
    seen_generation_ = generation;
  }

  // A value the robot delivered; overrides any earlier tap's echo.
  void on_robot_value(uint32_t generation, bool running) {
    seen_generation_ = generation;
    known_running_ = running;
  }

  // Whether the pressed color should be showing at now_ms.
  bool displayed_running(uint32_t now_ms) {
    if (holding_ && static_cast<int32_t>(now_ms - hold_until_ms_) >= 0) {
      holding_ = false;
    }
    return known_running_ || holding_;
  }

  // True while a hold is pending, i.e. while displayed_running() needs
  // a current time to know when to end it (so callers can skip reading
  // the clock the rest of the time).
  bool holding() const {
    return holding_;
  }

  bool known_running() const {
    return known_running_;
  }

private:
  bool known_running_ = false;
  bool holding_ = false;
  uint32_t hold_until_ms_ = 0;
  uint32_t seen_generation_ = 0;
};
