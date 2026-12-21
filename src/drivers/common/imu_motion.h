#pragma once

#include <cstdint>

// Pure, hardware-free "is the device moving" detection from successive
// accelerometer samples -- no I2C dependency, host-testable on its own (see
// tests/drivers/common/test_imu_motion.cpp). Used with the screen dimmer: a
// picked-up, bumped, carried or DRIVING board counts as moving.
//
// Scale-free on purpose. The QMI8658 samples are raw counts, and the sensor's
// configured range (so counts per g) is not something this code depends on.
// Every threshold is a fraction of the sample's own size (sum of the absolute
// axes: about 1 g at rest, up to 1.7 g tilted), the same trick imu_orientation.h
// uses.
//
// Two rules, either one makes a sample "moving" (the thresholds are the
// constants below):
//
//  1. JUMP. The sample differs from the previous one by at least
//     1/kMotionJumpDivisor of its size (about 0.12-0.2 g). Catches a lift, a
//     knock, a turn at once. This is the original rule, kept so everything it
//     detected still is. It misses a steady drive, whose acceleration is ~0
//     between speed changes and whose vibration is smaller than this.
//
//  2. VIBRATION. Each sample's distance from a slow running mean (the gravity
//     estimate, time constant 2^kVibrationMeanShift samples) is averaged over
//     2^kVibrationLevelShift samples: the "vibration level". It rises above
//     the enter threshold for sustained low-amplitude shaking (a robot driving
//     at constant speed) and ALSO for a slow tilt or carry, because the mean
//     lags behind a changing orientation. With hysteresis: on at 1/kVibrationEnterDivisor
//     of the sample's size, off below 1/kVibrationExitDivisor. A single stray sample is
//     capped (kVibrationCapDivisor) so one bump cannot fake sustained vibration
//     (the jump rule reports the bump itself).
//
// State is three fixed-point means, one level and a few flags: integer only,
// no allocation, no overflow for any 16-bit sample.

// Tuning values for the two rules above. They live here, with the detector
// they tune (docs/internals/gesture-tuning.md "Tuning motion detection"), but
// keep the display_power namespace: the dimmer's board trace line prints the
// enter/exit divisors beside the level each sample reached. The sensor is read
// every 200 ms (5 Hz) from a 1 kHz stream with its own filters off, so each
// sample is an independent snapshot of the vibration.
//
// ASSUMPTIONS to confirm on a robot (see docs/internals/gesture-tuning.md "Tuning motion detection"):
//   * QMI8658 noise at rest: ~2-3 mg RMS per axis, about 0.006-0.008 g on the
//     vibration level (kVibrationNoiseFloorPermille ~ 8). Not from a datasheet
//     in this repo.
//   * A robot driving at constant speed: ~0.01-0.05 g RMS per axis, which is a
//     vibration level of about 0.025-0.12 g.
// The enter threshold sits ~2.5x above the noise floor and below the weakest
// assumed drive; the exit threshold is lower still, so it does not flicker.
namespace display_power {

constexpr int32_t kMotionJumpDivisor = 8;       // rule 1: 1/8 of |a|
constexpr int32_t kVibrationEnterDivisor = 50;  // rule 2 on: level >= 1/50 of |a| (~0.02 g)
constexpr int32_t kVibrationExitDivisor = 80;   // rule 2 off: level < 1/80 of |a| (~0.0125 g)
constexpr int32_t kVibrationNoiseFloorPermille =
    8;  // documentation/trace only: expected still level
// One sample's stray is capped at 1/kVibrationCapDivisor of |a| before it is
// averaged, so a single bump cannot by itself look like sustained vibration.
constexpr int32_t kVibrationCapDivisor = 16;
// Averaging shifts. The mean has time constant 2^shift samples: 8 samples =
// 1.6 s, slow enough that vibration shows against it, fast enough to follow a
// board put down in a new orientation. The level averages over 8 samples too.
constexpr int kVibrationMeanShift = 3;
constexpr int kVibrationLevelShift = 3;

}  // namespace display_power

class ImuMotionDetector {
public:
  // Feeds one accelerometer sample (any consistent unit). Returns true if it
  // counts as motion by either rule. The first sample (or the first after
  // reset()) only establishes a baseline and never reports motion.
  bool update(int32_t ax, int32_t ay, int32_t az) {
    using namespace display_power;
    int32_t magnitude = abs32(ax) + abs32(ay) + abs32(az);
    if (magnitude < 1) {
      magnitude = 1;  // an all-zero sample: any change at all is large
    }
    const int32_t magnitude16 = magnitude * 16;  // the means and the level are x16 fixed point

    bool jumped = false;
    last_jump_permille_ = 0;
    if (has_previous_) {
      const int32_t delta =
          abs32(ax - previous_x_) + abs32(ay - previous_y_) + abs32(az - previous_z_);
      jumped = delta * kMotionJumpDivisor >= magnitude;
      last_jump_permille_ = static_cast<int32_t>(static_cast<int64_t>(delta) * 1000 / magnitude);

      // A mean under a quarter of the sample's size (a baseline of zeros from a glitchy read)
      // is not a gravity estimate: re-seed it instead of crawling toward the real value.
      if (abs32(mean_x_) + abs32(mean_y_) + abs32(mean_z_) < magnitude16 / 4) {
        mean_x_ = ax * 16;
        mean_y_ = ay * 16;
        mean_z_ = az * 16;
      }
      // Distance from the slow mean, capped, then averaged into the level.
      const int32_t stray16 =
          abs32(ax * 16 - mean_x_) + abs32(ay * 16 - mean_y_) + abs32(az * 16 - mean_z_);
      // The cap is a fraction of the gravity estimate, not of this sample, so a big bump
      // sample does not raise its own cap.
      const int32_t cap_base16 = abs32(mean_x_) + abs32(mean_y_) + abs32(mean_z_);
      const int32_t cap16 = cap_base16 / kVibrationCapDivisor;
      const int32_t capped16 = stray16 < cap16 ? stray16 : cap16;
      level16_ += (capped16 - level16_) / (1 << kVibrationLevelShift);
      // The mean follows each axis by at most cap16 / 2^shift a sample, so one bump drags it
      // only a little (and it does not ring afterwards). The price: after the board is put down in
      // a new orientation the mean needs ~10 s to catch up (0.5 g at ~8 mg a sample), during
      // which the vibration rule keeps reporting motion. That only keeps the screen up longer.
      mean_x_ += follow(ax * 16 - mean_x_, cap16);
      mean_y_ += follow(ay * 16 - mean_y_, cap16);
      mean_z_ += follow(az * 16 - mean_z_, cap16);

      // Hysteresis: the compare is against the level's own size, so it is scale-free.
      if (vibrating_) {
        vibrating_ = level16_ * kVibrationExitDivisor >= magnitude16;
      } else {
        vibrating_ = level16_ * kVibrationEnterDivisor >= magnitude16;
      }
      last_level_permille_ =
          static_cast<int32_t>(static_cast<int64_t>(level16_) * 1000 / magnitude16);
    } else {
      mean_x_ = ax * 16;
      mean_y_ = ay * 16;
      mean_z_ = az * 16;
      level16_ = 0;
      vibrating_ = false;
      last_level_permille_ = 0;
    }
    previous_x_ = ax;
    previous_y_ = ay;
    previous_z_ = az;
    has_previous_ = true;
    return jumped || vibrating_;
  }

  // Forget the baseline (e.g. after a sensor error), so a stale reading is
  // not compared against a fresh one.
  void reset() {
    has_previous_ = false;
  }

  // For the tuning trace: the vibration level and the last sample's jump, in
  // thousandths of the sample's own size (about 1/1000 g at rest).
  int32_t vibration_permille() const {
    return last_level_permille_;
  }
  int32_t jump_permille() const {
    return last_jump_permille_;
  }
  bool vibrating() const {
    return vibrating_;
  }

private:
  static int32_t abs32(int32_t v) {
    return v < 0 ? -v : v;
  }
  static int32_t follow(int32_t gap16, int32_t cap16) {
    const int32_t clamped = gap16 > cap16 ? cap16 : (gap16 < -cap16 ? -cap16 : gap16);
    return clamped / (1 << display_power::kVibrationMeanShift);
  }

  bool has_previous_ = false;
  bool vibrating_ = false;
  int32_t previous_x_ = 0;
  int32_t previous_y_ = 0;
  int32_t previous_z_ = 0;
  int32_t mean_x_ = 0;  // x16 fixed point
  int32_t mean_y_ = 0;
  int32_t mean_z_ = 0;
  int32_t level16_ = 0;
  int32_t last_level_permille_ = 0;
  int32_t last_jump_permille_ = 0;
};
