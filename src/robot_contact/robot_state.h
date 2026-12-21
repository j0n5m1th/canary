#pragma once

#include <cstdint>
#include <cstring>

#include "wpilib/control_word.h"

namespace robot_contact {

// What the Board needs to know about the Robot: the display-power policy, the Robot-contact lock and
// the System menu read it. Pure data plus one decode function: no NT4, no hardware, so host-tested
// (tests/robot_contact/test_robot_state.cpp).
struct RobotState {
  // False when the ControlWord can't be read (NT4 not connected, or the topic
  // has no value yet). The policy applies no rule to an unknown robot and keeps the
  // screen on.
  bool known = false;
  bool enabled = false;
  bool fms_attached = false;
  // A Driver Station is attached (the ControlWord's dsAttached bit). The System menu's robot actions
  // use port 1740, the Driver Station's own channel, so they are refused while one is.
  bool ds_attached = false;
};

// Size of WPILib's packed ControlWord struct value: one little-endian uint64.
constexpr size_t kControlWordBytes = 8;

// Decodes the "/DriverStation/ControlWord" raw value. `raw` is null or shorter
// than kControlWordBytes when there is no usable value, which yields an unknown
// (and therefore not-enabled) robot.
//
// "Enabled" follows WPILib's own ControlWord.isEnabled-with-DS rule (see
// wpilib/control_word.h): the enable bit counts only while a driver station is
// attached, because an enable bit without one is meaningless. An e-stopped robot
// is never enabled.
inline RobotState robot_state_from_control_word(const uint8_t *raw, size_t length) {
  RobotState state;
  if (raw == nullptr || length < kControlWordBytes) {
    return state;
  }
  uint64_t word = 0;
  std::memcpy(&word, raw, sizeof(word));
  state.known = true;
  state.enabled = control_word_is_enabled(word) && control_word_is_ds_attached(word) &&
                  !control_word_is_estopped(word);
  state.fms_attached = control_word_is_fms_attached(word);
  state.ds_attached = control_word_is_ds_attached(word);
  return state;
}

}  // namespace robot_contact
