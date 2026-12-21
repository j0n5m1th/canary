#pragma once

#include "lvgl.h"

#include "lv_field_format.h"

// A full-page, top-down FRC field view: a static background image (see
// img/field26_img.h -- WPILib's 2026 field image) with a small
// square drawn at the robot's current field pose, rotated to match its
// heading, outlined in the current alliance color with a forward-pointing
// arrow at its center. Meant to fill an entire page (see
// pages/page_registry.cpp's "Field" page) rather than share a grid cell
// with other widgets -- there's no key label, unlike every other Tier 1
// widget here.
//
// Pose is always given in WPILib's blue-alliance-origin field coordinates
// (the field's bottom-left corner as drawn is (0, 0), +X toward the red
// alliance wall, +Y "up" on this top-down view, positive rotation CCW --
// see lv_field_format.h's own comment) regardless of which alliance the
// robot is actually on -- WPILib pose estimation has used a single
// always-blue origin since 2023, so there's no field-mirroring to do here,
// only outline-color selection (set_alliance_red()).
//
// Like NT4SwerveChassis (see nt4_widgets/nt4_swerve_chassis.h), the robot
// square/arrow are drawn by hand in a draw event callback rather than as
// child lv_obj shapes -- LVGL has no built-in way to rotate a child
// object's own shape to an arbitrary angle -- using only lv_draw_rect()
// (see that class's header comment for why lv_draw_line()/
// lv_draw_triangle() are avoided on this hardware). The background image
// itself IS a plain lv_image child object (LVGL's normal, tested way to
// show a flash-resident raster image -- see img/field26_img.h), not
// hand-drawn.
class LVField {
public:
  explicit LVField(lv_obj_t *parent);

  ~LVField();

  LVField(const LVField &) = delete;

  LVField &operator=(const LVField &) = delete;

  // x_m/y_m/rotation_rad: WPILib Pose2d, blue-origin field meters/
  // radians (see this class's own header comment). Invalidates just
  // the robot's old and new footprints (not the whole field image) so
  // the next LVGL redraw shows the new pose -- callers that
  // poll a fast-changing topic (e.g. NT4Field) are responsible for
  // their own redraw rate limiting, the same way NT4SwerveChassis
  // limits its own poll()-driven invalidation.
  void set_pose(double x_m, double y_m, double rotation_rad);

  // Colors the robot square/arrow for the given alliance -- red if
  // is_red, blue otherwise. Not called at all (leaving the pending/
  // no-data outline color, see lv_field.cpp) until the caller actually
  // knows the alliance. A no-op if the color is unchanged.
  void set_alliance_red(bool is_red);

  // Re-picks the map's turn if the display has rotated since it was last chosen. A
  // rotation between the two landscape holds, or the two portrait ones, changes
  // no size, so nothing else would tell this widget; call it every poll (it does
  // nothing, quickly, when the rotation is unchanged).
  void refresh_orientation();

  // Draws the map turned this way. Normally chosen from the display's rotation by
  // refresh_orientation(); public so a test can show each turn on any display.
  void apply_map_turn(lv_field::MapTurn turn);

  lv_obj_t *object() const;

private:
  static void draw_event_cb(lv_event_t *e);

  void draw(lv_event_t *e) const;

  // Fired whenever root_'s own size changes (its grid cell resolving
  // for the first time, or a rotation lock/unlock resizing the whole
  // page -- see pages/page_manager.h's page_manager_active_page_wants_
  // landscape()) -- rescales image_ to the largest size, at the
  // background image's own aspect ratio, that still fits inside root_.
  // See update_image_size()'s own comment for why this is done by hand
  // rather than with LV_IMAGE_ALIGN_CONTAIN directly.
  static void size_changed_event_cb(lv_event_t *e);

  void update_image_size() const;
  void fit_image() const;

  // Where the robot's center sits on screen and the current pixel scale,
  // from image_'s current on-screen coords. image_laid_out is false
  // before the grid has given it a real size.
  struct RobotPlacement {
    float center_x_px = 0.0f;
    float center_y_px = 0.0f;
    double pixels_per_meter = 0.0;
    bool image_laid_out = false;
  };

  RobotPlacement robot_placement() const;

  // The screen box draw() paints the robot into; false when there's no
  // pose, no layout yet, or a non-finite pose.
  bool robot_bounds(lv_area_t *out) const;

  // Invalidates the robot box draw() last painted plus the current one.
  void invalidate_robot();

  lv_obj_t *root_ = nullptr;
  lv_obj_t *image_ = nullptr;

  double x_m_ = 0.0;
  double y_m_ = 0.0;
  double rotation_rad_ = 0.0;
  bool has_pose_ = false;

  bool is_red_ = false;
  bool has_alliance_ = false;

  // Recorded by draw() (hence mutable: draw() is const, like every LVGL
  // draw callback here), read by invalidate_robot().
  // How the map is turned in the display's frame (see lv_field_format.h's
  // map_turn_for()), and the display rotation it was last chosen for.
  mutable lv_field::MapTurn turn_ = lv_field::MapTurn::kNone;
  mutable int last_rotation_degrees_ = -1;

  // update_image_size() can be re-entered: resizing the image makes LVGL lay the page out,
  // which can resize this widget and send its size-changed event from inside the call.
  // It re-fits at most kMaxFitPasses times, so a size that never settles ends stale
  // rather than spinning.
  static constexpr uint8_t kMaxFitPasses = 4;
  mutable bool fitting_ = false;
  mutable bool refit_ = false;

  mutable lv_area_t drawn_bounds_{};
  mutable bool has_drawn_bounds_ = false;
};
