#pragma once

#include <cstdint>

#include "display_power/display_power_policy.h"
#include "drivers/common/imu_motion.h"

// Turns the screen policy's answer (on / dim / off, display_power_policy.h) into
// panel commands, on the AMOLED board. This class holds no rules: WHEN the
// screen dims is decided entirely by display_power::Policy. It does the how:
//   * feeds the policy what the board senses (touch, motion) and what the main
//     loop passes in (robot state, page changes, a held-on page);
//   * darkens in a short ramp and brightens instantly;
//   * at the bottom of the ramp turns the panel itself off, and turns it back
//     on (before raising brightness) on wake;
//   * sends a command only when something changed, and retries if the panel bus
//     was busy;
//   * remembers whether the current touch began on a dark screen, so that touch
//     can wake the screen without also acting on a page nobody could see.
//
// Kept out of board_amoled164.cpp because that file is linked to run from SRAM
// (ld/default_text_excludes.incl -- canary_board_poll() runs every main-loop
// iteration) and SRAM is nearly full; apart from three tiny inline calls this
// runs a few times a second at most, so it stays in flash. The panel is reached
// through a callback, which also lets the host test drive all of it without
// hardware (tests/board/test_board_display_power.cpp).

class BoardDisplayPower {
public:
  // Puts the panel at `percent` brightness with its display on or off. Returns
  // false if it could not (the panel bus was busy); the same state is then simply
  // tried again on the next tick.
  using SetOutputFn = bool (*)(void *context, uint8_t percent, bool panel_on);

  // Optional: receives one line each time the policy's level changes, e.g.
  // "[display] ON -> DIM (enabled+moving, 15 s)", and one each time the situation changes, e.g.
  // "[display] situation other -> disabled+still". For the debug log.
  using LogFn = void (*)(const char *line);

  BoardDisplayPower(SetOutputFn set_output, void *context, LogFn log = nullptr,
                    const display_power::Config &config = display_power::Config());

  // The panel has just been set to full brightness; start every clock.
  void begin(uint32_t now_ms);

  // --- Inline: called every main-loop iteration (compiled into SRAM code) -----

  // A swipe, a page change, anything that means someone is looking.
  void note_activity(uint32_t now_ms) {
    policy_.note_activity(now_ms);
  }

  // Whether a finger is down right now. A touch is activity. The press that
  // starts a touch records whether the screen was dark, see take_dark_touch().
  void note_touch(bool pressed, uint32_t now_ms) {
    if (pressed) {
      if (!touch_down_) {
        touch_began_dark_ = !panel_on_;
      }
      touch_down_ = true;
      policy_.note_activity(now_ms);
    } else {
      touch_down_ = false;
    }
  }

  // True once, if the touch that has just completed began while the panel was
  // off. The caller drops that touch's gesture: it woke the screen, and a swipe
  // on something nobody could see shouldn't also change page.
  bool take_dark_touch() {
    const bool dark = touch_began_dark_;
    touch_began_dark_ = false;
    return dark;
  }

  // Whether the touch in progress (or the one that just ended, until its gesture is taken) began
  // while the panel was off. A peek, unlike take_dark_touch(): LVGL acts on the finger lifting
  // BEFORE the board layer has the gesture (the touch driver completes both in the same read), so
  // a tappable widget asks this at click time to refuse the click of a touch that only woke the
  // screen (widgets/lv_click_guard.h).
  bool touch_began_dark() const {
    return touch_began_dark_;
  }

  // --- Out of line: a few times a second at most (flash) ---------------------

  // One accelerometer sample: a change large enough to mean the board moved is
  // reported to the policy as motion.
  void note_accel(int32_t ax, int32_t ay, int32_t az, uint32_t now_ms);
  void note_accel_failed();

  void set_robot_state(const robot_contact::RobotState &state);

  // True while the active page must stay visible (a live camera view).
  void set_held_on(bool held_on);

  // Evaluates the policy and moves the panel toward what it says. Call at a
  // modest steady rate (every ~50 ms): the ramp advances one step per tick
  // interval.
  void tick(uint32_t now_ms);

  uint8_t applied_percent() const {
    return percent_;
  }
  bool panel_on() const {
    return panel_on_;
  }
  display_power::Level level() const {
    return last_level_;
  }
  display_power::Situation situation() const {
    return last_situation_;
  }

private:
  void log_transition(const display_power::Decision &decision, display_power::Level previous);
  void log_situation(display_power::Situation situation, display_power::Situation previous);
  void trace_motion(bool moving, uint32_t now_ms);

  display_power::Policy policy_;
  ImuMotionDetector motion_;
  SetOutputFn set_output_;
  void *context_;
  LogFn log_;

  uint8_t percent_ = display_power::kOnPercent;  // what the panel is set to
  bool panel_on_ = true;
  uint32_t last_step_ms_ = 0;
  display_power::Level last_level_ = display_power::Level::kOn;
  display_power::Situation last_situation_ = display_power::Situation::kOther;
  bool touch_down_ = false;
  bool touch_began_dark_ = false;

  // The motion tuning trace: what the detector saw since the last line (flash code, tiny state).
  uint32_t trace_start_ms_ = 0;
  uint32_t trace_level_sum_ = 0;
  uint16_t trace_samples_ = 0;
  uint16_t trace_moving_ = 0;
  uint16_t trace_level_peak_ = 0;
  uint16_t trace_jump_peak_ = 0;
};
