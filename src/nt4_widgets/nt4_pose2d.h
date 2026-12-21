#pragma once

#include <cstddef>
#include <cstdint>

#include "lvgl.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_poll_gate.h"
#include "nt4_widgets/nt4_widget_options.h"
#include "widgets/lv_key_value.h"
#include "widgets/lv_pose_layout.h"

// LVKeyValue bound to an NT4 "struct:Pose2d" topic -- WPILib's Pose2d
// struct-encoded value, e.g. CTRE swerve telemetry's
// "/DriveState/Pose" (see Phoenix6-Examples' Telemetry.java). Wire
// format is 24 raw bytes: x, y (meters) then rotation (radians), each a
// little-endian float64 -- matches this target's native byte order, so
// no byte-swapping is needed to reinterpret them. Displayed as two
// right-justified lines (LVKeyValue::Layout::kKeyLeftValueRightMultiline,
// the same right-justified placement NT4NumericKeyValue/
// NT4StringKeyValue use, just without their single-line truncation,
// since this value's shape is fixed): a labeled "x: ...  y: ..." line,
// then "rot: ...°" below it -- see poll()'s own comment for the UTF-8
// degree-sign encoding, and for why this is two explicit lines rather
// than one (all three values together don't fit this widget's row
// width). It follows its own card size (widgets/lv_pose_layout.h): the three
// lines, or two, or one, in the largest font that fits, the key beside the
// reading, above it, or dropped -- the standard look is the first thing that
// fits, so it is unchanged at the footprints it was designed for.
//
// Same page_manager-subscribed behavior as NT4BooleanBox (see
// nt4_boolean_box.h), but there's no "pending" LED color to fall back
// on for a text display -- shows "--" until the first well-formed value
// arrives.
class NT4Pose2d {
public:
  using Options = NT4WidgetOptions;

  NT4Pose2d(lv_obj_t *parent, const char *key, const char *topic, Options opts = {});

  // Call once per main-loop iteration. Reads the current raw value
  // for this widget's topic and, once it's at least a full Pose2d
  // struct's worth of bytes, decodes and displays it. A no-op until
  // then, and a no-op on most calls once gate_'s rate limiter has
  // fired once -- see that member's doc comment (poll_rate_limiter.h)
  // for why: this isn't an animated widget like NT4SwerveChassis, so
  // it has no reason to reformat/redraw anywhere near as often as NT4
  // can deliver new Pose values.
  void poll();

  lv_obj_t *object() const;

private:
  LVKeyValue value_;

  // Layout. The decoded pose is kept so the reading can be re-shaped (three lines, two or one) when the
  // card is resized, without waiting for the next NT4 value.
  bool has_pose_ = false;
  double x_m_ = 0.0;
  double y_m_ = 0.0;
  double rotation_deg_ = 0.0;
  lv_pose_layout::Plan plan_{};
  bool has_plan_ = false;
  int32_t laid_out_w_ = 0;
  int32_t laid_out_h_ = 0;
  void format(lv_pose_layout::Variant variant, char *out, size_t out_size) const;
  void relayout(bool force);
  void apply(const lv_pose_layout::Plan &plan);
  static void on_size_changed(lv_event_t *event);
  // The topic + rate limiter pair and the poll() generation check, shared with the other
  // single-value NT4 widgets -- see nt4_poll_gate.h.
  NT4PollGate gate_;
};
