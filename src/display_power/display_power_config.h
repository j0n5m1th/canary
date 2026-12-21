#pragma once

#include <cstdint>

// Every number and switch behind the AMOLED screen's dim / turn-off behavior.
// If you want to change WHEN the screen dims or turns off, this is the only
// file to edit for a timing; the rules themselves (which situation gets which
// schedule) are the table at the top of display_power_policy.h.
//
// THE PRINCIPLE. The screen should be visible as much as possible. The only
// reason to dim or turn it off is to protect the AMOLED panel from burn-in. So
// every rule below is an exception to "the screen is on", and anything not
// named in the table leaves it on.

// ---------------------------------------------------------------------------
// MASTER SWITCH (compile time).
//
//   cmake -DCANARY_DISPLAY_POWER_MANAGEMENT=OFF ...   then rebuild and reflash
//
// OFF means the screen is never dimmed or turned off: the policy always says
// "on", and no brightness or panel-power command is ever sent after boot. The
// default is ON. (CMakeLists.txt turns the option into the macro below.)
// ---------------------------------------------------------------------------
#ifndef CANARY_DISPLAY_POWER_MANAGEMENT
#define CANARY_DISPLAY_POWER_MANAGEMENT 1
#endif

namespace display_power {

constexpr bool kManagementEnabled = CANARY_DISPLAY_POWER_MANAGEMENT != 0;

// Finer switches, for when the master switch is too blunt. Turning one off
// removes that level everywhere: with kAllowOff = false, a situation that would
// turn the screen off dims it instead; with kAllowDim = false, a situation that
// would dim it leaves it on (and, if kAllowOff is still true, still turns it off
// when its turn-off time comes).
constexpr bool kAllowDim = true;
constexpr bool kAllowOff = true;

// ---------------------------------------------------------------------------
// WHAT COUNTS AS "MOTION".
//
// The accelerometer is sampled a few times a second (see ImuMotionDetector).
// The board counts as moving for this long after the last sample that showed
// movement. Long enough that a robot driving over a bumpy floor reads as
// continuously moving rather than flickering between moving and still; short
// enough that it is "still" a few seconds after it actually stops.
// ---------------------------------------------------------------------------
constexpr uint32_t kMotionHoldMs = 5000;

// What makes a single sample count as motion -- the jump and vibration rules,
// their thresholds and the tuning assumptions -- lives with the detector
// itself: drivers/common/imu_motion.h. The motion trace line in
// src/board/board_display_power.cpp prints the detector's enter/exit divisors.

// How often the board writes one line to the debug-log trace channel (UDP only,
// no UART) with the vibration level, jump size and verdict seen in that window,
// for tuning on a robot.
constexpr uint32_t kMotionTraceIntervalMs = 10 * 1000;

// ---------------------------------------------------------------------------
// THE SCHEDULES. Each time is "how long the situation has gone unchanged and
// uninterrupted" before the screen steps to that level. The situations are
// defined in display_power_policy.h.
// ---------------------------------------------------------------------------

// Robot ENABLED and the board is MOVING (it is driving; nobody is reading the
// dashboard closely).
constexpr uint32_t kEnabledMovingDimAfterMs = 15 * 1000;

// Robot ENABLED, attached to the FMS (a real match) and MOVING: the strongest
// case for removing a static image from the panel. Dims first, as above, then
// turns off completely.
constexpr uint32_t kEnabledFmsMovingOffAfterMs = 60 * 1000;

// Robot DISABLED and the board is STILL (sitting on the bench or in the pit).
constexpr uint32_t kDisabledStillDimAfterMs = 60 * 1000;
constexpr uint32_t kDisabledStillOffAfterMs = 600 * 1000;

// ---------------------------------------------------------------------------
// HOW THE LEVELS LOOK.
// ---------------------------------------------------------------------------
constexpr uint8_t kOnPercent = 100;
constexpr uint8_t kDimPercent = 30;

// Going darker is a short ramp so it reads as the screen settling, not a glitch:
// down one step every interval (100% to 30% in 14 steps is about 0.7 s). Going
// brighter is always instant.
constexpr uint8_t kRampStepPercent = 5;
constexpr uint32_t kRampStepIntervalMs = 50;

}  // namespace display_power
