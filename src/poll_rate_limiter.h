#pragma once

#include <cstdint>

// At src/ root on purpose: a pure timing helper -- no LVGL, no NT4 -- whose users span widgets/,
// nt4_widgets/, display_power and the board code, so none of them has to reach into another's
// directory for it. Sibling of the other cross-cutting src/ root headers.

// Default poll/redraw rate cap for widgets that aren't the animated
// swerve diagram (NT4SwerveChassis keeps its own, separately-tuned
// 33ms limit) -- 200ms (~5Hz). Empirically chosen, not arbitrary: capping the
// swerve page's other widgets at this rate, rather than leaving them
// unthrottled, cuts main-loop stall-event frequency by roughly 16x
// (254 -> 16 events over a comparable drive test) with no
// observed visual downside -- comfortably faster than a human can
// perceive on a text/gauge/LED widget. Every widget constructor in this
// file's "family" (see each class's own poll_rate_limit_ms parameter)
// defaults to this, but a specific instance can pass its own interval
// instead when it genuinely needs a different cadence.
constexpr uint32_t kDefaultPollRateLimitMs = 200;

// Gates how often a widget's poll() actually does its work (an NT4/
// provider lookup, string formatting, and an LVGL label update), rather
// than doing all of that on every single call -- poll() itself still
// runs once per main-loop iteration regardless (as fast as NT4 delivers
// new values, e.g. CTRE swerve telemetry's ~250Hz), but most simple
// text-value widgets have no reason to actually reformat/redraw that
// often: a human can't perceive updates faster than a few tens of
// milliseconds anyway, so coalescing them costs nothing visible, while
// skipping the redundant work on every other call reduces how much CPU
// time competes with everything else the main loop has to do (NT4
// socket servicing, other widgets' own polling) each iteration.
//
// Pulled out once more than one widget class needed the identical
// pattern NT4SwerveChassis already used by hand for its own (tighter,
// 33ms) redraw throttle -- see that class's poll() for the original.
// This class only tracks *whether* to act, not *what*; a caller still
// owns its own NT4 lookup/formatting/set_value() logic and only needs
// to guard it with one `if (rate_limiter_.ready(now_ms))`.
class PollRateLimiter {
public:
  explicit PollRateLimiter(uint32_t interval_ms) : interval_ms_(interval_ms) {}

  // Returns true (and records now_ms as the new baseline) if this is
  // the very first call, or if at least interval_ms has passed since
  // the last call that returned true. Always true on the first call
  // so a widget shows its first real value immediately rather than
  // waiting out one interval before ever displaying anything.
  bool ready(uint32_t now_ms) {
    if (!has_fired_ || now_ms - last_ms_ >= interval_ms_) {
      has_fired_ = true;
      last_ms_ = now_ms;
      return true;
    }
    return false;
  }

  // How long a change-driven widget goes without a refresh when its value
  // hasn't changed (a state the value alone doesn't capture, e.g. a
  // reconnect, still gets repainted within this).
  static constexpr uint32_t kIdleRefreshMs = 1000;

  // For a widget that displays ONE value: `generation` is that value's
  // store counter (nt4_value_generation_ref(); 0 = no value yet). Fires
  //  - on the very first call;
  //  - when the first value arrives (generation leaves 0): at once;
  //  - when the value changed AND interval_ms has passed since the last
  //    change-driven fire. A change after a quiet spell therefore shows
  //    immediately (the old fixed-phase timer made it wait 0..interval,
  //    mean interval/2), while a topic updating faster than interval_ms
  //    is still coalesced to one repaint per interval, so the CPU cost
  //    the limiter exists to cap is unchanged;
  //  - every kIdleRefreshMs regardless, as a slow safety refresh. That
  //    refresh does not move the change-driven baseline, so it can't
  //    delay the next real change.
  bool ready_on_change(uint32_t now_ms, uint32_t generation) {
    if (!has_fired_) {
      has_fired_ = true;
      last_ms_ = now_ms;
      last_change_ms_ = now_ms;
      last_generation_ = generation;
      return true;
    }
    if (generation != last_generation_ &&
        (last_generation_ == 0 || now_ms - last_change_ms_ >= interval_ms_)) {
      last_generation_ = generation;
      last_ms_ = now_ms;
      last_change_ms_ = now_ms;
      return true;
    }
    if (now_ms - last_ms_ >= kIdleRefreshMs) {
      last_generation_ = generation;
      last_ms_ = now_ms;
      return true;
    }
    return false;
  }

private:
  uint32_t interval_ms_;
  uint32_t last_change_ms_ = 0;
  uint32_t last_generation_ = 0;
  bool has_fired_ = false;
  uint32_t last_ms_ = 0;
};
