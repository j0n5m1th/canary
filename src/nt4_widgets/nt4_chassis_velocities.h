#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_key_value.h"

// LVKeyValue bound to an NT4 "struct:ChassisVelocities" topic -- WPILib's
// ChassisVelocities struct-encoded value, e.g. CTRE swerve telemetry's
// "/DriveState/Speeds" (see this fork's Telemetry.java). Wire format is
// 24 raw bytes: vx, vy (m/s) then omega (rad/s), each a little-endian
// float64 -- matches ChassisVelocitiesStruct.java (allwpilib's
// org.wpilib.math.kinematics.struct package) and confirmed against a
// live NT4 simulation server's /.schema/struct:ChassisVelocities schema
// ("double vx;double vy;double omega").
//
// Same page_manager-subscribed behavior as NT4Pose2d (see nt4_pose2d.h).
class NT4ChassisVelocities {
public:
  using Options = NT4WidgetOptions;

  NT4ChassisVelocities(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // Call once per main-loop iteration. Reads the current raw value for
  // this widget's topic and, once it's at least a full
  // ChassisVelocities struct's worth of bytes, decodes and displays
  // it. A no-op until then, and a no-op on most calls once gate_'s
  // rate limiter has fired once -- see that member's doc comment
  // (poll_rate_limiter.h) for why.
  void poll();

  lv_obj_t *object() const;

private:
  LVKeyValue value_;

  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
};
