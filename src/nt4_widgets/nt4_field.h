#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_bound_topic.h"

#include "widgets/lv_field.h"

// LVField bound to a WPILib "struct:Pose2d" topic (same wire format as
// NT4Pose2d -- see its own header comment: 24 raw bytes, x/y/rotation as
// little-endian float64) plus this fork's "/DriverStation/IsRedAlliance" boolean
// topic (hardcoded, the same way NT4SwerveChassis hardcodes its own
// secondary "/DriveState/Pose" topic) for the robot square's outline
// color.
class NT4Field {
public:
  NT4Field(lv_obj_t *parent, const char *topic);

  // The alliance topic this widget reads besides WidgetDescriptor::topic (the Pose2d topic). The page
  // holds both subscriptions (widget_factory_topics()); the widget only reads them.
  static const char *alliance_topic();

  // Call once per main-loop iteration. Reads the current raw Pose2d and
  // IsRedAlliance values and, if either changed, invalidates the widget
  // -- rate-limited exactly like NT4SwerveChassis::poll() (see its own
  // comment for why): while the robot is driving, Pose2d can change on
  // essentially every NT4 update, and this widget's redraw cost (many
  // lv_draw_rect() calls, see lv_field.cpp) unthrottled starves the main
  // loop badly enough to force an NT4 disconnect.
  void poll();

  lv_obj_t *object() const;

private:
  static constexpr size_t kPoseStructSize = 24;

  LVField field_;
  NT4BoundTopic topic_;  // the Pose2d topic

  uint8_t pose_raw_[kPoseStructSize] = {};
  bool has_pose_ = false;

  // poll() runs every main-loop iteration: the pose and alliance topics are
  // only read when their generation moves (see nt4_value_generation_ref()).
  uint32_t pose_generation_ = 0;
  nt4_topic_ref_t alliance_ref_ = {};
  uint32_t alliance_generation_ = 0;

  bool alliance_known_ = false;
  bool is_red_ = false;

  bool has_drawn_once_ = false;
  uint32_t last_redraw_ms_ = 0;
  bool redraw_pending_ = false;
};
