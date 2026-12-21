#pragma once

#include <cstdint>

#include "robot_contact/robot_state.h"

namespace robot_contact {

// While the robot is enabled the board is read-only: its touchscreen is off (input/robot_contact_touch.h,
// so nobody can make it write), and it starts no request to the robot or Systemcore (a control
// request, a reboot of the board itself; may_contact_robot()). The board's own NT4 topics keep
// publishing, and everything that only reads is unaffected.
//
// This is the one decision of when that is, pure (every time is passed in) and host-tested
// (tests/robot_contact/test_robot_contact_lock.cpp). It fails safe: a robot that cannot be seen is treated
// as enabled for a while, so a board that boots, or reconnects, in the middle of a match takes no touch
// before it has learned the robot's state.
//
//   - ControlWord known: locked exactly while the robot is enabled.
//   - Connected, ControlWord not seen (yet): locked for kUnknownGraceMs after connecting, which is far
//     longer than the announce burst takes. Past that the topic is plainly not being published (a
//     test server, a robot program without a driver station), and nothing can be enabled that we
//     could tell about, so the board unlocks.
//   - NT4 down: locked for kHoldAfterEnabledMs after the robot was last seen enabled (a dropped
//     connection during a match is not a disabled robot), unlocked otherwise. A board that has never
//     seen an enabled robot, and has no connection, is unlocked: that is when the robot code has crashed,
//     which is what "Restart Robot Code" is for.
constexpr uint32_t kUnknownGraceMs = 5000;
constexpr uint32_t kHoldAfterEnabledMs = 10000;

class RobotContactLock {
public:
  // Feed it every poll. `state.known` already implies a connection (the feed reports an unknown
  // robot while NT4 is down). Returns whether the board is locked.
  bool update(uint32_t now_ms, bool nt4_connected, const RobotState &state) {
    if (nt4_connected && !was_connected_) {
      connected_since_ms_ = now_ms;
    }
    was_connected_ = nt4_connected;

    if (nt4_connected && state.known) {
      seen_enabled_ = state.enabled;
      if (state.enabled) {
        last_enabled_ms_ = now_ms;
      }
      locked_ = state.enabled;
      return locked_;
    }

    const bool holding = seen_enabled_ && now_ms - last_enabled_ms_ < kHoldAfterEnabledMs;
    const bool waiting = nt4_connected && now_ms - connected_since_ms_ < kUnknownGraceMs;
    locked_ = holding || waiting;
    return locked_;
  }

  bool locked() const {
    return locked_;
  }

private:
  bool locked_ = false;
  bool was_connected_ = false;
  bool seen_enabled_ = false;
  uint32_t connected_since_ms_ = 0;
  uint32_t last_enabled_ms_ = 0;
};

}  // namespace robot_contact
