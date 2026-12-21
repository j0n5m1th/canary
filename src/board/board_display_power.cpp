#include "board/board_display_power.h"

#include <cstdio>

#include "release_build.h"

using namespace display_power;

namespace {

uint8_t percent_for(Level level) {
  switch (level) {
    case Level::kOn:
      return kOnPercent;
    case Level::kDim:
      return kDimPercent;
    case Level::kOff:
      return 0;
  }
  return kOnPercent;
}

}  // namespace

BoardDisplayPower::BoardDisplayPower(SetOutputFn set_output, void *context, LogFn log,
                                     const Config &config)
    : policy_(config), set_output_(set_output), context_(context), log_(log) {}

void BoardDisplayPower::begin(uint32_t now_ms) {
  policy_.begin(now_ms);
  percent_ = kOnPercent;
  panel_on_ = true;
  last_step_ms_ = now_ms;
  last_level_ = Level::kOn;
  last_situation_ = Situation::kOther;
  trace_start_ms_ = now_ms;
}

void BoardDisplayPower::note_accel(int32_t ax, int32_t ay, int32_t az, uint32_t now_ms) {
  const bool moving = motion_.update(ax, ay, az);
  if (moving) {
    policy_.note_motion(now_ms);
  }
  trace_motion(moving, now_ms);
}

// One line every kMotionTraceIntervalMs on the (UDP-only) trace channel, so a drive can be tuned
// from scripts/udp-log-listen.py: the vibration level (mean and peak) and the biggest jump seen,
// in 1/1000 of the sample's size (~1 mg at rest), the number of samples that counted as moving,
// and the two thresholds they are judged against.
void BoardDisplayPower::trace_motion(bool moving, uint32_t now_ms) {
  const uint32_t level = static_cast<uint32_t>(motion_.vibration_permille());
  const uint32_t jump = static_cast<uint32_t>(motion_.jump_permille());
  ++trace_samples_;
  trace_moving_ += moving ? 1 : 0;
  trace_level_sum_ += level;
  trace_level_peak_ = level > trace_level_peak_ ? static_cast<uint16_t>(level) : trace_level_peak_;
  trace_jump_peak_ = jump > trace_jump_peak_ ? static_cast<uint16_t>(jump) : trace_jump_peak_;
  if (now_ms - trace_start_ms_ < kMotionTraceIntervalMs) {
    return;
  }
  if (log_ != nullptr) {
    char line[112];
    std::snprintf(
        line, sizeof(line),
        "[imu] %lu s: vib mean=%lu peak=%u jump peak=%u (/1000) moving=%u/%u enter=%d exit=%d",
        static_cast<unsigned long>((now_ms - trace_start_ms_) / 1000),
        static_cast<unsigned long>(trace_level_sum_ / trace_samples_),
        static_cast<unsigned>(trace_level_peak_), static_cast<unsigned>(trace_jump_peak_),
        static_cast<unsigned>(trace_moving_), static_cast<unsigned>(trace_samples_),
        static_cast<int>(1000 / kVibrationEnterDivisor),
        static_cast<int>(1000 / kVibrationExitDivisor));
    log_(line);
  }
  trace_start_ms_ = now_ms;
  trace_samples_ = 0;
  trace_moving_ = 0;
  trace_level_sum_ = 0;
  trace_level_peak_ = 0;
  trace_jump_peak_ = 0;
}

void BoardDisplayPower::note_accel_failed() {
  motion_.reset();
}

void BoardDisplayPower::set_robot_state(const robot_contact::RobotState &state) {
  policy_.set_robot_state(state);
}

void BoardDisplayPower::set_held_on(bool held_on) {
  policy_.set_held_on(held_on);
}

void BoardDisplayPower::log_transition(const Decision &decision, Level previous) {
  if (CANARY_RELEASE || log_ == nullptr) {  // a release image carries no log text (release_build.h)
    return;
  }
  char line[96];
  std::snprintf(line, sizeof(line), "[display] %s -> %s (%s, %lu s)", level_name(previous),
                level_name(decision.level), rule_for(decision.situation).name,
                static_cast<unsigned long>(decision.in_situation_ms / 1000));
  log_(line);
}

// A situation change is the inputs changing (robot state, motion, held-on page); logging it is
// what lets a bench run show WHY the screen is or is not stepping down.
void BoardDisplayPower::log_situation(Situation situation, Situation previous) {
  if (CANARY_RELEASE || log_ == nullptr) {
    return;
  }
  char line[96];
  std::snprintf(line, sizeof(line), "[display] situation %s -> %s", rule_for(previous).name,
                rule_for(situation).name);
  log_(line);
}

void BoardDisplayPower::tick(uint32_t now_ms) {
  const Decision decision = policy_.evaluate(now_ms);
  if (decision.situation != last_situation_) {
    log_situation(decision.situation, last_situation_);
  }
  last_situation_ = decision.situation;
  if (decision.level != last_level_) {
    log_transition(decision, last_level_);
    last_level_ = decision.level;
  }
  if (set_output_ == nullptr) {
    return;
  }

  const uint8_t target = percent_for(decision.level);
  uint8_t next = percent_;
  if (target >= percent_) {
    next = target;  // brighter (or the same): immediately, so a wake is never delayed
  } else if (now_ms - last_step_ms_ >= kRampStepIntervalMs) {
    next = (percent_ - target > kRampStepPercent)
               ? static_cast<uint8_t>(percent_ - kRampStepPercent)
               : target;
  } else {
    return;  // mid-ramp, waiting for the next step
  }

  // The panel itself is off exactly when brightness reaches zero.
  const bool next_panel_on = next > 0;
  if (next == percent_ && next_panel_on == panel_on_) {
    return;
  }
  // If the panel bus is busy this fails and the same step is retried next tick.
  if (set_output_(context_, next, next_panel_on)) {
    percent_ = next;
    panel_on_ = next_panel_on;
    last_step_ms_ = now_ms;
  }
}
