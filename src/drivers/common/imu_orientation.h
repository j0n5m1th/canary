#pragma once

#include <cstdint>

// Pure, hardware-free "which way is up" classification -- no I2C dependency,
// so host-testable on its own (see tests/drivers/common/test_imu_orientation.cpp).
// Used by QMI8658Imu's caller (board_amoled164.cpp) to turn a raw
// accelerometer sample into a display Rotation.
//
// Axis-to-rotation mapping is a BEST GUESS, not yet confirmed on hardware --
// the QMI8658's axes are fixed to the PCB, but which way the PCB is glued to
// the panel (and therefore which axis/sign corresponds to which visual
// rotation) isn't documented anywhere in the vendor reference (its own demo
// never exercises orientation at all -- see the project plan). If the panel
// ends up upside-down or sideways relative to what this reports, the fix is
// to swap/negate the axis assignments below, not to touch the dominance
// logic itself.

enum class ImuOrientation {
  // Board is roughly flat (Z dominates gravity) or the reading is
  // ambiguous between axes -- no reliable "which side is up" in the
  // display's own plane. Caller should keep whatever rotation is
  // already active rather than guess.
  kUnknown,

  kLandscape,
  kLandscapeFlipped,
  kPortrait,
  kPortraitFlipped,
};

// How much more the dominant axis's gravity component must exceed both
// other axes for a reading to be trusted -- prevents flickering between
// two rotations while the board sits near a 45-degree tilt or is actively
// being turned. Same shape as touch_gesture.h's swipe dominance ratio.
constexpr int32_t kOrientationDominanceRatioNumerator = 3;
constexpr int32_t kOrientationDominanceRatioDenominator = 2;

// Classifies a raw (ax, ay, az) accelerometer sample (any consistent unit --
// raw LSB counts are fine, no g/m/s^2 conversion needed since only relative
// magnitude and sign matter here) into which of the 4 rotations should be
// showing "up". Returns kUnknown if the board is roughly flat or the
// reading doesn't clearly favor one axis over the other two.
inline ImuOrientation classify_imu_orientation(int32_t ax, int32_t ay, int32_t az) {
  const int32_t abs_ax = ax < 0 ? -ax : ax;
  const int32_t abs_ay = ay < 0 ? -ay : ay;
  const int32_t abs_az = az < 0 ? -az : az;

  // Z dominant means the panel is lying flat (screen facing up or down) --
  // ambiguous, not a rotation-in-the-display's-plane at all.
  if (abs_az >= abs_ax && abs_az >= abs_ay) {
    return ImuOrientation::kUnknown;
  }

  if (abs_ax >= abs_ay) {
    if (abs_ax * kOrientationDominanceRatioDenominator <
        abs_ay * kOrientationDominanceRatioNumerator) {
      return ImuOrientation::kUnknown;
    }
    return ax > 0 ? ImuOrientation::kLandscape : ImuOrientation::kLandscapeFlipped;
  }

  if (abs_ay * kOrientationDominanceRatioDenominator <
      abs_ax * kOrientationDominanceRatioNumerator) {
    return ImuOrientation::kUnknown;
  }
  return ay > 0 ? ImuOrientation::kPortrait : ImuOrientation::kPortraitFlipped;
}

// The debounce between a classified reading and a rotation change: a new orientation must read
// consistently for kDebounceMs before it is committed, so the display does not flip mid-transition
// while the board is being picked up or on a transient near-45-degree tilt. Board-neutral: it knows
// nothing of panels or rotations; the Board keeps the sensor read, the orientation-to-rotation
// mapping and the panel command. Header-inline because the Board's poll runs it every read.
class ImuOrientationSettler {
public:
  static constexpr uint32_t kDebounceMs = 500;

  // Feeds one sample: the classified orientation, or kUnknown when it is flat, ambiguous or the
  // read failed (that resets the wait, so a stale pending orientation cannot commit late). Returns
  // the orientation to commit, or kUnknown for nothing. While pinned (a /Canary/RenderOrientation
  // override) readings still track but nothing commits.
  ImuOrientation feed(ImuOrientation orientation, uint32_t now_ms) {
    if (orientation == ImuOrientation::kUnknown) {
      pending_ = ImuOrientation::kUnknown;
    } else if (orientation != pending_) {
      pending_ = orientation;
      since_ms_ = now_ms;
    } else if (!pinned_ && now_ms - since_ms_ >= kDebounceMs) {
      return orientation;
    }
    return ImuOrientation::kUnknown;
  }

  // Told when the override changes. Returning to the sensor (pinned false) restarts the wait from
  // scratch.
  void set_pinned(bool pinned) {
    pinned_ = pinned;
    if (!pinned) {
      pending_ = ImuOrientation::kUnknown;
    }
  }

private:
  ImuOrientation pending_ = ImuOrientation::kUnknown;
  uint32_t since_ms_ = 0;
  bool pinned_ = false;
};
