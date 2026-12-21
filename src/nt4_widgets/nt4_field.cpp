#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_field.h"

#include <cstring>

#include "pico/time.h"

#include "debug_log.h"
#include "nt4/networktables_ws.h"

namespace {

// Same table this fork's built-in "FMS" page already reads (see
// pages/page_registry.cpp's kFmsWidgets) -- hardcoded rather than a
// constructor parameter, same reasoning as NT4SwerveChassis hardcoding
// "/DriveState/Pose": this widget is inherently about "where is MY
// robot," which always means MY alliance color, not a configurable topic.
constexpr const char *kAllianceTopic = "/DriverStation/IsRedAlliance";

// See NT4SwerveChassis::poll()'s own comment for the measurements
// behind this exact value -- this widget's redraw is the same shape of
// cost (many lv_draw_rect() calls per frame, see lv_field.cpp) driven by
// the same kind of topic (Pose2d, which can update at up to ~250Hz),
// so it uses the same cap. Its per-redraw cost is far lower than the
// swerve diagram's (only the robot's box is redrawn, see
// LVField::set_pose()): on the AMOLED board a 50 Hz moving pose kept the
// main loop at ~28k iters/s with no stalls.
// NT4_FIELD_MIN_REDRAW_MS is overridden only by the promo-video renderer (tools/promo), which wants a redraw
// for every 60 fps video frame; the firmware always uses the default.
#ifndef NT4_FIELD_MIN_REDRAW_MS
#define NT4_FIELD_MIN_REDRAW_MS 33
#endif
constexpr uint32_t kMinRedrawIntervalMs =
    NT4_FIELD_MIN_REDRAW_MS;  // ~30 Hz cap; see comment above.

}  // namespace

// ============================================================================
// Constructor
// ============================================================================

NT4Field::NT4Field(lv_obj_t *parent, const char *topic) : field_(parent) {
  topic_.set(topic);
}

const char *NT4Field::alliance_topic() {
  return kAllianceTopic;
}

// ============================================================================
// Poll
// ============================================================================

void NT4Field::poll() {
  // A rotation that changes no size (the two landscape holds, or the two portrait ones)
  // reaches this widget no other way.
  field_.refresh_orientation();

  const uint32_t pose_generation = topic_.generation();
  if (pose_generation != pose_generation_) {
    pose_generation_ = pose_generation;
    uint8_t incoming[kPoseStructSize];
    size_t incoming_len = 0;
    if (topic_.get_raw(incoming, sizeof(incoming), &incoming_len) &&
        incoming_len >= kPoseStructSize &&
        (!has_pose_ || std::memcmp(incoming, pose_raw_, kPoseStructSize) != 0)) {
      std::memcpy(pose_raw_, incoming, kPoseStructSize);
      has_pose_ = true;
      redraw_pending_ = true;
    }
  }

  bool is_red = false;
  const uint32_t alliance_generation = nt4_value_generation_ref(&alliance_ref_, kAllianceTopic);
  const bool alliance_changed = alliance_generation != alliance_generation_;
  alliance_generation_ = alliance_generation;
  if (alliance_changed && nt4_get_bool_ref(&alliance_ref_, kAllianceTopic, &is_red) &&
      (!alliance_known_ || is_red != is_red_)) {
    // Logged (not just applied) because this value can legitimately
    // change at any time -- a team working on/troubleshooting their
    // robot, or re-selecting an alliance station in the DS/sim -- and
    // on screen such a change looks like a stuck/wrong color. The log
    // line tells an upstream IsRedAlliance change apart from this
    // widget failing to track it.
    debug_log_linef("[NT4Field] IsRedAlliance changed: %s -> %s\n", is_red_ ? "red" : "blue",
                    is_red ? "red" : "blue");
    is_red_ = is_red;
    alliance_known_ = true;
    redraw_pending_ = true;
  }

  if (!redraw_pending_) {
    return;
  }

  // See NT4SwerveChassis::poll()'s own comment: redraw_pending_ staying
  // set across a throttled call (rather than clearing it here
  // unconditionally) is what guarantees the last update before a
  // throttled window closes still eventually gets drawn.
  const uint32_t now_ms = uptime_ms();
  if (has_drawn_once_ && now_ms - last_redraw_ms_ < kMinRedrawIntervalMs) {
    return;
  }

  redraw_pending_ = false;
  has_drawn_once_ = true;
  last_redraw_ms_ = now_ms;

  double x_m = 0.0;
  double y_m = 0.0;
  double rotation_rad = 0.0;
  if (has_pose_) {
    std::memcpy(&x_m, pose_raw_ + 0, sizeof(double));
    std::memcpy(&y_m, pose_raw_ + 8, sizeof(double));
    std::memcpy(&rotation_rad, pose_raw_ + 16, sizeof(double));
    field_.set_pose(x_m, y_m, rotation_rad);
  }

  if (alliance_known_) {
    field_.set_alliance_red(is_red_);
  }
}

lv_obj_t *NT4Field::object() const {
  return field_.object();
}
