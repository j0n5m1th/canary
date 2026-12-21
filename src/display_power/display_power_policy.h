#pragma once

#include <cstddef>
#include <cstdint>

#include "display_power/display_power_config.h"
#include "robot_contact/robot_state.h"

// WHEN THE SCREEN IS ON, DIMMED OR OFF.
//
// Pure, hardware-free, clock-free (the caller supplies the time), so every rule
// below is host-tested (tests/display_power/test_display_power_policy.cpp).
// Hardware lives elsewhere: board/board_display_power.{h,cpp} turns the answer
// into panel commands.
//
// THE PRINCIPLE: the screen is on. The only reason to dim it or turn it off is
// to protect the AMOLED from burn-in, so the rules below are exceptions to "on",
// and anything they don't mention leaves it on. When in doubt, on.
//
// HOW IT READS. The board is always in exactly one SITUATION (below). Each
// situation has a SCHEDULE: how long it must have gone unchanged and
// uninterrupted before the screen steps to a darker level. A situation that is
// not in the table is "on".
//
//   Situation              True when                              Schedule
//   ---------------------  -------------------------------------  ---------------------
//   kHeldOn                the active page must stay visible      on (never dims)
//                          (a live camera view)
//   kEnabledFmsMoving      robot enabled + attached to the FMS    dim after 15 s,
//                          + the board is moving                  then OFF after 60 s
//   kEnabledMoving         robot enabled + the board is moving    dim after 15 s
//                          (not attached to the FMS)
//   kDisabledStill         robot disabled + the                   dim after 60 s,
//                          board is still                         then OFF after 600 s
//   kOther                 everything else, e.g. robot enabled    on
//                          and sitting still; robot disabled
//                          and being carried; robot not known
//                          (no NT4 connection yet)
//
// (The times are the constants in display_power_config.h.)
//
// WHAT RESTARTS A SCHEDULE. Both of these put the screen back on at once and
// start the clock again from zero:
//   1. The situation changing (e.g. the robot enables, or the board starts or
//      stops moving).
//   2. Any ACTIVITY: a touch, a swipe, or the page changing -- by swipe or
//      because robot code selected it. Someone is looking, or something
//      happened that deserves a look.
// Time spent in a situation is measured from whichever of those happened last.
//
// ADDING A SCENARIO (e.g. "robot e-stopped: keep the screen on"):
//   1. Add an enumerator to Situation.
//   2. Add its row to the table in rule_for(): its schedule, or an empty one to
//      mean "stay on".
//   3. Add a line to classify() in the position that gives it the right
//      precedence (first match wins), and an input to it if it needs one.
//   4. Add tests in tests/display_power/test_display_power_policy.cpp: one that
//      pins the new rule, and one that pins what it must not affect. The
//      exhaustive classification test will fail until you extend it, which is
//      the point.
//
// DECISIONS WORTH KNOWING ABOUT (each is one line to change):
//   * "Disabled and the page unchanged for 600 s -> off" is implemented as
//     "disabled, board still (no motion), and no activity for 600 s". Motion or
//     a touch within that time keeps it on, in line with "when in doubt, on".
//     Page changes are activity, so the page is by definition unchanged.
//   * An unknown robot (no NT4 connection, no ControlWord) keeps the screen on. With nothing
//     known about the robot there is no rule to apply, and a board being watched with no robot
//     attached (on a bench, reading the diagnostics page) must not go dark.
//   * Turning off after 60 s in kEnabledFmsMoving is a default, not a given.

namespace display_power {

enum class Level : uint8_t { kOn, kDim, kOff };

enum class Situation : uint8_t {
  kOther,  // not in the table: stays on
  kHeldOn,
  kEnabledFmsMoving,
  kEnabledMoving,
  kDisabledStill,
};

// One step of a schedule: once the situation has lasted `after_ms`, go to `level`.
struct Step {
  uint32_t after_ms;
  Level level;
};

struct Rule {
  Situation situation;
  const char *name;  // for logs
  uint8_t step_count;
  Step steps[2];  // in ascending after_ms; add entries here to add steps
};

// ===========================================================================
// THE TABLE. This is the policy. To change a time, edit display_power_config.h;
// to add a situation, add an enumerator above, a row here, and a line in
// classify() below.
// ===========================================================================
inline const Rule &rule_for(Situation situation) {
  static constexpr Rule kRules[] = {
      {Situation::kOther, "other", 0, {}},
      {Situation::kHeldOn, "held-on", 0, {}},
      {Situation::kEnabledFmsMoving,
       "enabled+FMS+moving",
       2,
       {{kEnabledMovingDimAfterMs, Level::kDim}, {kEnabledFmsMovingOffAfterMs, Level::kOff}}},
      {Situation::kEnabledMoving, "enabled+moving", 1, {{kEnabledMovingDimAfterMs, Level::kDim}}},
      {Situation::kDisabledStill,
       "disabled+still",
       2,
       {{kDisabledStillDimAfterMs, Level::kDim}, {kDisabledStillOffAfterMs, Level::kOff}}},
  };
  for (const Rule &rule : kRules) {
    if (rule.situation == situation) {
      return rule;
    }
  }
  return kRules[0];
}

inline const char *level_name(Level level) {
  switch (level) {
    case Level::kOn:
      return "ON";
    case Level::kDim:
      return "DIM";
    case Level::kOff:
      return "OFF";
  }
  return "?";
}

// Which situation the board is in. First match wins, so the order is the
// precedence: keeping the screen on beats everything.
inline Situation classify(bool held_on, bool robot_known, bool robot_enabled, bool fms_attached,
                          bool moving) {
  if (held_on) {
    return Situation::kHeldOn;
  }
  if (!robot_known) {
    return Situation::kOther;  // nothing is known about the robot: no rule applies, stay on
  }
  if (robot_enabled && fms_attached && moving) {
    return Situation::kEnabledFmsMoving;
  }
  if (robot_enabled && moving) {
    return Situation::kEnabledMoving;
  }
  if (!robot_enabled && !moving) {
    return Situation::kDisabledStill;
  }
  return Situation::kOther;
}

struct Config {
  bool enabled = kManagementEnabled;  // false: always on
  bool allow_dim = kAllowDim;
  bool allow_off = kAllowOff;
  uint32_t motion_hold_ms = kMotionHoldMs;
};

struct Decision {
  Level level = Level::kOn;
  Situation situation = Situation::kOther;
  uint32_t in_situation_ms = 0;  // time since the situation began or activity
};

class Policy {
public:
  explicit Policy(const Config &config = Config()) : config_(config) {}

  // Starts every clock at now_ms (call once the display is up).
  void begin(uint32_t now_ms) {
    since_ms_ = now_ms;
    last_activity_ms_ = now_ms;
    situation_ = Situation::kOther;
  }

  // A touch, a swipe, a page change: wakes the screen and restarts the clock.
  void note_activity(uint32_t now_ms) {
    last_activity_ms_ = now_ms;
  }

  // A sample of the accelerometer showed the board moving.
  void note_motion(uint32_t now_ms) {
    last_motion_ms_ = now_ms;
    has_motion_ = true;
  }

  void set_robot_state(const robot_contact::RobotState &state) {
    robot_ = state;
  }

  // True while the active page must stay visible (a live camera view).
  void set_held_on(bool held_on) {
    held_on_ = held_on;
  }

  // Works out what the screen should be doing at now_ms. Not const: it tracks
  // when the situation last changed.
  Decision evaluate(uint32_t now_ms) {
    // Unsigned subtraction throughout keeps this right across a counter wrap.
    const bool moving = has_motion_ && (now_ms - last_motion_ms_) < config_.motion_hold_ms;
    const Situation situation =
        classify(held_on_, robot_.known, robot_.enabled, robot_.fms_attached, moving);
    if (situation != situation_) {
      situation_ = situation;
      since_ms_ = now_ms;
    }

    // Time in the situation runs from the later of "it began" and "last
    // activity", i.e. the smaller of the two elapsed times.
    const uint32_t since_began = now_ms - since_ms_;
    const uint32_t since_activity = now_ms - last_activity_ms_;
    const uint32_t in_situation = since_began < since_activity ? since_began : since_activity;

    Decision decision;
    decision.situation = situation;
    decision.in_situation_ms = in_situation;
    if (!config_.enabled) {
      return decision;  // management off: always on
    }
    const Rule &rule = rule_for(situation);
    for (uint8_t i = 0; i < rule.step_count; ++i) {
      const Step &step = rule.steps[i];
      if (in_situation < step.after_ms) {
        break;
      }
      const bool allowed = step.level == Level::kDim ? config_.allow_dim : config_.allow_off;
      if (allowed) {
        decision.level = step.level;
      }
    }
    return decision;
  }

  const Config &config() const {
    return config_;
  }

private:
  Config config_;
  robot_contact::RobotState robot_;
  bool held_on_ = false;
  bool has_motion_ = false;
  uint32_t last_motion_ms_ = 0;
  uint32_t last_activity_ms_ = 0;
  uint32_t since_ms_ = 0;
  Situation situation_ = Situation::kOther;
};

}  // namespace display_power
