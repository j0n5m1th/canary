#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "lvgl.h"
#include "nt4/nt4_topics.h"

// A self-drawn, top-down (bird's-eye) diagram of a swerve
// drivetrain, bound to a WPILib "struct:SwerveModuleVelocity[]" topic --
// e.g. "/DriveState/ModuleStates" -- plus the sibling "struct:Pose2d"
// topic of the active swerve source (swerve/swerve_source.h) for the
// chassis's field-relative heading. Renders:
//
//  - a square outline representing the chassis frame, with a static
//    arrow at its center pointing toward the square's front edge --
//    the WHOLE assembly (square, center arrow, wheel circles and their
//    arrows) rotates together around its own center to match the
//    robot's current Pose2d rotation, zero rotation rendering with the
//    front edge "up" on screen, same as this fork's Telemetry.java's own
//    Mechanism2d convention;
//  - one circle at each of the square's four corners representing a
//    wheel, in module-index order (0 = FrontLeft, 1 = FrontRight,
//    2 = BackLeft, 3 = BackRight -- matches this fork's
//    TunerConstants.java module ordering, confirmed against a live NT4
//    simulation server), each with an arrow whose length is scaled by
//    that module's current |velocity| (clamped to [0, 5] m/s -> [circle
//    radius, circle diameter] in length) and whose direction is the
//    module's current steer angle (chassis-frame, 0 = forward, positive
//    = CCW/toward the robot's left) plus the chassis's own field
//    rotation -- flipped 180 degrees whenever velocity is negative, so
//    the arrow always shows the wheel's true direction of travel rather
//    than just its steer angle.
//
// Everything is drawn by hand in one LV_EVENT_DRAW_MAIN_END callback on
// a single plain lv_obj sized to fill its grid cell -- no lv_canvas
// pixel buffer (which at this display's color depth would cost tens of
// KB out of LVGL's fixed heap, see lv_conf.h's LV_MEM_SIZE) and no
// per-shape child lv_obj (LVGL has no built-in way to rotate a child
// object's own line/arrow shape to an arbitrary angle) -- so the layout
// math is recomputed from the object's own current size on every
// redraw, and the diagram simply scales to however much room its grid
// cell actually gives it.
//
// The page holds both subscriptions (widget_factory_topics()); the widget only reads them.
class NT4SwerveChassis {
public:
  NT4SwerveChassis(lv_obj_t *parent, const char *topic);

  // Out of line: DrawCache is incomplete here.
  ~NT4SwerveChassis();

  // Call once per main-loop iteration. Reads the current raw values for
  // this widget's ModuleStates and Pose topics and, if either changed
  // (and is at least a full struct's worth of bytes), invalidates just
  // the region the next redraw will actually touch (see cache_ below)
  // so LVGL redraws it with the new values -- except that
  // redraws are rate-limited (see kMinRedrawIntervalMs in the .cpp)
  // rather than firing on every single change: while the robot is
  // actually driving, these topics can change on essentially every
  // ~4ms NT4 update, and each redraw here costs many lv_draw_rect()
  // calls (see draw()'s header comment); unthrottled, that starves
  // src/main.cpp's single-threaded main loop of time to service NT4's
  // TCP receive buffer and forces a disconnect. A no-op before the
  // first well-formed value arrives, or between throttled redraws --
  // in the former case the widget still shows the static chassis
  // square/arrow (unrotated, as if at zero rotation), just no wheel
  // arrows.
  void poll();

  lv_obj_t *object() const;

private:
  static constexpr size_t kTopicNameMax = 64;

  // FRC swerve drivetrains always have exactly 4 modules -- matches
  // this fork's Telemetry.java, which sizes its own module arrays the
  // same way.
  static constexpr size_t kModuleCount = 4;
  static constexpr size_t kModuleStructSize = 16;
  static constexpr size_t kArraySize = kModuleCount * kModuleStructSize;

  // Translation2d (x, y) + Rotation2d (value) -- only the rotation
  // (offset 16) is actually read; see draw().
  static constexpr size_t kPoseStructSize = 24;

  static void draw_event_cb(lv_event_t *e);

  void draw(lv_event_t *e) const;

  lv_obj_t *object_ = nullptr;
  char topic_[kTopicNameMax];
  char pose_topic_[kTopicNameMax];

  // Last-received raw ModuleVelocity[]/Pose2d bytes, decoded fresh
  // inside draw() rather than cached as parsed doubles -- decoding a
  // handful of doubles is trivial next to the draw calls themselves,
  // and this way there's exactly one copy of "what poll() last saw" to
  // keep in sync instead of two.
  uint8_t raw_[kArraySize] = {};
  bool has_value_ = false;
  uint8_t pose_raw_[kPoseStructSize] = {};
  bool has_pose_ = false;

  // poll() runs every main-loop iteration (~20k/s) and the topics update
  // at most a few hundred times a second: each topic is only looked up,
  // copied and compared when its generation moves (see
  // nt4_value_generation_ref()).
  nt4_topic_ref_t ref_ = {};
  uint32_t generation_ = 0;
  nt4_topic_ref_t pose_ref_ = {};
  uint32_t pose_generation_ = 0;

  // Separate from has_value_/has_pose_ (either of which can legitimately
  // arrive before the other) -- this only tracks whether this widget has
  // ever actually invalidated once, which is what decides whether
  // poll()'s rate limit applies yet. See poll()'s .cpp comment: redraws
  // are rate-limited independently of how often the underlying NT4
  // values actually change.
  bool has_drawn_once_ = false;
  uint32_t last_redraw_ms_ = 0;

  // Set whenever raw_/pose_raw_ pick up a change poll() hasn't
  // redrawn for yet, cleared only once that redraw actually happens --
  // see poll()'s .cpp comment for why this can't just be "did anything
  // change this call", which would drop an update that arrived during
  // a throttled window and was never followed by another one.
  bool redraw_pending_ = false;

  // The diagram layout draw() paints (defined in the .cpp): set by
  // poll() whenever it invalidates, after unioning the previous one's
  // bounds into the invalidated region so a shape that moves or shrinks
  // doesn't leave its old pixels behind. See draw() for why it paints
  // this rather than recomputing from raw_/pose_raw_.
  struct DrawCache;
  std::unique_ptr<DrawCache> cache_;

  // Running minimum of (this board's clock - the ModuleStates topic's
  // source timestamp, i.e. the publishing robot/sim's own clock -- see
  // nt4_get_source_timestamp_us()), updated on every sample, not just
  // the first. poll()'s "drift_ms" trace log reports each sample's
  // raw offset minus this best-ever-seen baseline -- i.e. how much
  // *worse than the best offset observed so far* this sample is,
  // which is always >= 0 and trends upward only if this board's
  // receive cadence is genuinely falling behind the source over time,
  // not just how fresh the latest value happens to be at redraw time
  // (the other number logged next to it, age_ms, only answers the
  // latter).
  //
  // Deliberately NOT a single anchor locked from the first sample --
  // that was tried first and found to be fragile: nt4_topics.c keeps a
  // topic's last value across a reconnect by design (see
  // nt4_topics_reset()'s own doc comment), so this widget's very first
  // read after being (re)constructed can catch an already-stale
  // leftover value from before this session even started, poisoning a
  // fixed anchor with a one-time bad sample for the rest of the
  // session. A running minimum self-corrects the moment a better
  // (lower-offset) sample arrives instead.
  bool has_min_offset_ms_ = false;
  double min_offset_ms_ = 0.0;
};
