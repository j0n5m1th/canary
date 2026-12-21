#include "lv_field.h"

#include <algorithm>
#include <cmath>

#include "lv_field_format.h"
#include "lv_stamped_draw.h"
#include "lv_theme_canary.h"
#include "img/field26_img.h"

namespace {

// A fixed, assumed robot footprint (meters, square) -- NT4 has no topic
// for the robot's actual physical size, and this fork's own swerve
// telemetry doesn't publish one either (see nt4_swerve_chassis.h, which
// sidesteps this by scaling its own square to fill whatever widget space
// it has rather than to a real-world size). 0.9m matches a fairly common
// FRC swerve chassis footprint (roughly a 30in-frame-perimeter robot with
// bumpers) -- close enough for "where is the robot and which way is it
// facing" at this map's scale, where a 16.541m-long field renders across
// only ~283px (see img/field26_img.h's FIELD26_PIXELS_PER_METER).
constexpr double kRobotSideMeters = 0.9;

constexpr int32_t kStrokeWidth = 2;

// The pre-turned map image for each turn (scripts/convert-field-image.py).
const lv_image_dsc_t *image_for(lv_field::MapTurn turn) {
  switch (turn) {
    case lv_field::MapTurn::kClockwise:
      return &field26_image_cw;
    case lv_field::MapTurn::kHalfTurn:
      return &field26_image_half;
    case lv_field::MapTurn::kCounterclockwise:
      return &field26_image_acw;
    case lv_field::MapTurn::kNone:
      break;
  }
  return &field26_image;
}

int rotation_degrees(lv_display_rotation_t rotation) {
  switch (rotation) {
    case LV_DISPLAY_ROTATION_90:
      return 90;
    case LV_DISPLAY_ROTATION_180:
      return 180;
    case LV_DISPLAY_ROTATION_270:
      return 270;
    case LV_DISPLAY_ROTATION_0:
      break;
  }
  return 0;
}

// Margin added around the robot's corner-to-corner box when invalidating
// it: half the stroke width, plus up to a pixel of lround() in the stamp and
// scanline math below, plus one spare. Too small leaves a sliver of the old
// outline on screen after the robot moves; test_lv_field.cpp catches that.
constexpr int32_t kRobotBoundsPadPx = kStrokeWidth + 1;

// Every shape below is built entirely out of lv_draw_rect() calls --
// deliberately never lv_draw_line()/lv_draw_triangle(). See the shared
// stamped-drawing helper's header and the swerve widget's hardware history:
// on this project's actual RP2350 target, those two draw units rendered
// badly wrong colors (confirmed only on real hardware, never reproduced in
// the host preview), while lv_draw_rect() was always correct.
using lv_stamped_draw::draw_thick_line;
using lv_stamped_draw::fill_triangle;
using lv_stamped_draw::Point;

// Draws a thick line from `from` to `to` plus a small arrowhead triangle
// at `to`, entirely in screen pixel space -- unlike
// nt4_swerve_chassis.cpp's draw_arrow() (angle + length in its own
// screen-relative "0 = up" convention), this takes two already-computed
// pixel points, so it never needs to know about lv_field_format.h's
// WPILib field-rotation convention at all: the shaft direction (and so the
// arrowhead's spread) is just this segment's own on-screen angle.
void draw_arrow_between(lv_layer_t *layer, Point from, Point to, lv_color_t color) {
  const float dx = to.x - from.x;
  const float dy = to.y - from.y;
  const float length = std::sqrt(dx * dx + dy * dy);
  if (!(length > 0.0f)) {
    return;
  }

  draw_thick_line(layer, from, to, static_cast<float>(kStrokeWidth), color);

  constexpr double kHeadSpreadRad = 0.4;   // ~23 degrees each side
  constexpr float kHeadLengthFrac = 0.4f;  // fraction of arrow length

  const double shaft_angle = static_cast<double>(std::atan2(dy, dx));
  const float head_length = length * kHeadLengthFrac;
  constexpr double kPi = 3.14159265358979323846;

  const double back_left_angle = shaft_angle + kPi - kHeadSpreadRad;
  const double back_right_angle = shaft_angle + kPi + kHeadSpreadRad;
  const float left = static_cast<float>(back_left_angle);
  const float right = static_cast<float>(back_right_angle);
  const Point back_left{to.x + head_length * std::cos(left), to.y + head_length * std::sin(left)};
  const Point back_right{to.x + head_length * std::cos(right),
                         to.y + head_length * std::sin(right)};

  fill_triangle(layer, to, back_left, back_right, color);
}

}  // namespace

// ============================================================================
// Constructor
// ============================================================================

LVField::LVField(lv_obj_t *parent) {
  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  // Sized by its grid cell -- see mounted_page.cpp's mount(), which
  // gives this widget type LV_GRID_ALIGN_STRETCH for both column and
  // row (same special-case as NT4SwerveChassis) so it fills the whole
  // page rather than sitting at its own natural content size.
  lv_obj_add_event_cb(root_, draw_event_cb, LV_EVENT_DRAW_POST_END, this);
  // Rescales image_ (see update_image_size()) whenever root_'s own size
  // changes -- covers both its grid cell resolving for the first time
  // (0x0 until mounted_page.cpp's grid layout runs) and any later
  // resize, e.g. an IMU-driven rotation change (which also re-picks the map's
  // turn, see refresh_orientation()).
  lv_obj_add_event_cb(root_, size_changed_event_cb, LV_EVENT_SIZE_CHANGED, this);

  // On the AMOLED board's landscape Field page that fitted size is exactly
  // field26_image's own size (the asset is converted to it -- see
  // scripts/convert-field-image.py and the guard in test_page_activation_memory),
  // so the stretch below is a scale of exactly 1.0: a plain copy, with no
  // per-frame software scaling. Another size (a smaller panel) still scales.
  //
  // The field image as a plain lv_image child. LV_IMAGE_ALIGN_STRETCH
  // makes it scale its raw field26_image content to exactly whatever
  // pixel size update_image_size() below sets it to (rather than always
  // drawing at field26_image's own native FIELD26_IMAGE_WIDTH_PX x
  // FIELD26_IMAGE_HEIGHT_PX and just centering that within extra room --
  // the previous behavior, which left most of a page much larger than
  // this image's native resolution empty). Centered within however much
  // room root_ ends up with -- LVGL keeps it centered across resizes on
  // its own (lv_obj_center() adds a real alignment, not a one-shot
  // position), so draw() below only ever needs to read the image's
  // *current* on-screen coords (lv_obj_get_coords()), never recompute
  // them.
  image_ = lv_image_create(root_);
  lv_image_set_src(image_, &field26_image);
  lv_image_set_inner_align(image_, LV_IMAGE_ALIGN_STRETCH);
  lv_obj_center(image_);
  refresh_orientation();
}

LVField::~LVField() {
  if (root_ != nullptr) {
    lv_obj_delete(root_);
    root_ = nullptr;
    image_ = nullptr;
  }
}

// ============================================================================
// Pose / alliance
// ============================================================================

void LVField::set_pose(double x_m, double y_m, double rotation_rad) {
  x_m_ = x_m;
  y_m_ = y_m;
  rotation_rad_ = rotation_rad;
  has_pose_ = true;
  invalidate_robot();
}

void LVField::set_alliance_red(bool is_red) {
  if (has_alliance_ && is_red == is_red_) {
    return;
  }
  is_red_ = is_red;
  has_alliance_ = true;
  invalidate_robot();
}

// Invalidates only the robot's old and new footprints rather than the whole
// widget: a full invalidation re-blits the stretched field image across the
// entire page (and pushes all of it to the panel) for a marker a few dozen
// pixels across. The same approach as NT4SwerveChassis::poll().
//
// The old footprint is the one draw() last painted (drawn_bounds_), not the
// one this last invalidated: an update can arrive before the grid layout has
// run (no box to compute yet), and the robot is then first drawn somewhere
// this never saw. Two updates before one render are fine too: the first
// one's box was never painted, so it needs no erasing. A layout change
// (resize, rotation) moves the image, which invalidates the whole widget.
void LVField::invalidate_robot() {
  if (has_drawn_bounds_) {
    lv_obj_invalidate_area(root_, &drawn_bounds_);
  }

  lv_area_t bounds;
  if (!robot_bounds(&bounds)) {
    // No pose yet, not laid out yet, or a non-finite pose: no box to
    // aim at, so fall back to redrawing everything.
    lv_obj_invalidate(root_);
    return;
  }
  lv_obj_invalidate_area(root_, &bounds);
}

// ============================================================================
// Draw
// ============================================================================

void LVField::draw_event_cb(lv_event_t *e) {
  auto *self = static_cast<LVField *>(lv_event_get_user_data(e));
  self->draw(e);
}

void LVField::draw(lv_event_t *e) const {
  if (!has_pose_) {
    // Nothing to draw yet -- the background field image (a normal
    // child object, drawn on its own regardless of this callback)
    // still shows on its own.
    return;
  }

  lv_layer_t *layer = lv_event_get_layer(e);

  const RobotPlacement placement = robot_placement();
  // Remembered so the next pose change can erase exactly this footprint
  // (see invalidate_robot()). draw() runs once per render chunk, always
  // with the same pose, so every call records the same box.
  has_drawn_bounds_ = robot_bounds(&drawn_bounds_);
  if (!has_drawn_bounds_) {
    // Not laid out yet, or a non-finite pose. Drawing anyway would
    // stamp garbage (lround() of NaN) that nothing would ever erase.
    return;
  }
  const double pixels_per_meter = placement.pixels_per_meter;
  // A pose offset is computed for the unturned map; on a turned one it is turned with it.
  const auto turn_with_map = [this](lv_field::PixelOffset offset) {
    return lv_field::turn_offset(turn_, offset);
  };
  const double rotation_rad = lv_field::safe_rotation_rad(rotation_rad_);
  const Point center{placement.center_x_px, placement.center_y_px};

  const lv_color_t color = !has_alliance_ ? lv_theme_canary::pending()
                           : is_red_      ? lv_theme_canary::alliance_red()
                                          : lv_theme_canary::alliance_blue();

  // ------------------------------------------------------------------------
  // Robot square outline -- 4 corners, each a body-frame offset (see
  // lv_field_format.h's body_offset_to_px()) rotated by the robot's
  // current field rotation, connected edge to edge.
  // ------------------------------------------------------------------------

  const double half_side = kRobotSideMeters / 2.0;
  // (forward, left) body-frame signs for each corner, walked in cycle
  // order so consecutive entries are the square's actual edges --
  // front-left, front-right, back-right, back-left.
  struct CornerSign {
    double forward;
    double left;
  };
  constexpr CornerSign kCorners[4] = {{1.0, 1.0}, {1.0, -1.0}, {-1.0, -1.0}, {-1.0, 1.0}};

  Point corners[4];
  for (size_t i = 0; i < 4; ++i) {
    const lv_field::PixelOffset offset = turn_with_map(
        lv_field::body_offset_to_px(kCorners[i].forward * half_side, kCorners[i].left * half_side,
                                    rotation_rad, pixels_per_meter));
    corners[i] = Point{center.x + offset.dx, center.y + offset.dy};
  }

  for (size_t i = 0; i < 4; ++i) {
    draw_thick_line(layer, corners[i], corners[(i + 1) % 4], static_cast<float>(kStrokeWidth),
                    color);
  }

  // ------------------------------------------------------------------------
  // Forward arrow -- from the robot's center to its front edge's
  // midpoint.
  // ------------------------------------------------------------------------

  const lv_field::PixelOffset front_offset =
      turn_with_map(lv_field::body_offset_to_px(half_side, 0.0, rotation_rad, pixels_per_meter));
  const Point front{center.x + front_offset.dx, center.y + front_offset.dy};
  draw_arrow_between(layer, center, front, color);
}

// ============================================================================
// Geometry
// ============================================================================

// Shared by draw() and robot_bounds(), so the invalidated box always matches
// what draw() actually paints.
LVField::RobotPlacement LVField::robot_placement() const {
  lv_area_t image_area;
  lv_obj_get_coords(image_, &image_area);
  const double image_left = image_area.x1;
  const double image_top = image_area.y1;
  const double image_width = lv_area_get_width(&image_area);
  const double image_height = lv_area_get_height(&image_area);

  // FIELD26_MARGIN_PX/FIELD26_PIXELS_PER_METER (field26_img.h) are both
  // defined against the unturned image's native FIELD26_IMAGE_HEIGHT_PX --
  // which is the drawn width of a quarter-turned map -- and
  // update_image_size() below scales image_ to fit the page, so both need
  // scaling by that same factor here or every pose would draw as if the
  // image were still at its native size.
  const double unturned_height = lv_field::map_turn_is_sideways(turn_) ? image_width : image_height;
  const double image_scale = unturned_height / static_cast<double>(FIELD26_IMAGE_HEIGHT_PX);
  const double margin_px = FIELD26_MARGIN_PX * image_scale;

  RobotPlacement placement;
  placement.pixels_per_meter = FIELD26_PIXELS_PER_METER * image_scale;
  const lv_field::PixelOffset center =
      lv_field::field_point_to_px_turned(turn_, image_left, image_top, image_width, image_height,
                                         margin_px, placement.pixels_per_meter, x_m_, y_m_);
  placement.center_x_px = center.dx;
  placement.center_y_px = center.dy;
  placement.image_laid_out = image_width > 1 && image_height > 1;
  return placement;
}

bool LVField::robot_bounds(lv_area_t *out) const {
  if (!has_pose_) {
    return false;
  }
  const RobotPlacement placement = robot_placement();
  lv_field::PixelBounds bounds;
  if (!placement.image_laid_out ||
      !lv_field::robot_bounds_px(placement.center_x_px, placement.center_y_px,
                                 kRobotSideMeters / 2.0, lv_field::safe_rotation_rad(rotation_rad_),
                                 placement.pixels_per_meter, kRobotBoundsPadPx, &bounds)) {
    return false;
  }
  *out = lv_area_t{bounds.x1, bounds.y1, bounds.x2, bounds.y2};
  return true;
}

// ============================================================================
// Resize
// ============================================================================

void LVField::size_changed_event_cb(lv_event_t *e) {
  auto *self = static_cast<LVField *>(lv_event_get_user_data(e));
  self->refresh_orientation();
  self->update_image_size();
}

// Fits the map image to the widget. Re-entrancy-safe: resizing the image below makes LVGL
// lay the page out, which can resize this widget and deliver its size-changed event right
// here, from inside the call. If the nested call set the size, the outer call, still holding the
// size it had read before the layout ran, would overwrite it with a stale one; so a nested call
// just asks for another pass once the outer one is done.
void LVField::update_image_size() const {
  if (fitting_) {
    refit_ = true;
    return;
  }
  fitting_ = true;
  // Bounded: a size that never settles must leave a stale size, not spin here until the
  // watchdog reboots the board (no RTOS). Today the size settles in two passes.
  uint8_t passes = 0;
  do {
    refit_ = false;
    fit_image();
  } while (refit_ && ++passes < kMaxFitPasses);
  refit_ = false;
  fitting_ = false;
}

void LVField::fit_image() const {
  const int32_t root_width = lv_obj_get_width(root_);
  const int32_t root_height = lv_obj_get_height(root_);
  if (root_width <= 0 || root_height <= 0) {
    // Not laid out yet -- root_ still reports its pre-grid-layout
    // size (see the constructor's own update_image_size() call,
    // fired before mounted_page.cpp's grid has resolved a real size
    // for it). The real LV_EVENT_SIZE_CHANGED once it does will call
    // back in here.
    return;
  }

  // The map is drawn turned however cancels the display's rotation (see
  // lv_field_format.h's map_turn_for()), so it sits in the same place on the
  // panel whichever way the board is held; a quarter-turn is a pre-turned
  // image whose long axis runs along the portrait page's long side.
  const lv_image_dsc_t *source = image_for(turn_);
  if (lv_image_get_src(image_) != source) {
    lv_image_set_src(image_, source);
  }
  const int32_t source_width = static_cast<int32_t>(source->header.w);
  const int32_t source_height = static_cast<int32_t>(source->header.h);

  // The largest size, at the image's own aspect ratio, that fits inside
  // root_ -- the same fit LV_IMAGE_ALIGN_CONTAIN would compute internally,
  // done by hand here (rather than just setting that inner_align and sizing
  // image_ to 100% of root_) so image_'s own lv_obj_get_coords() -- what
  // draw() above measures every pose against -- reports the actual fitted
  // box, not root_'s full, un-letterboxed one.
  const float scale = std::min(static_cast<float>(root_width) / static_cast<float>(source_width),
                               static_cast<float>(root_height) / static_cast<float>(source_height));

  const int32_t fitted_width = static_cast<int32_t>(std::lround(source_width * scale));
  const int32_t fitted_height = static_cast<int32_t>(std::lround(source_height * scale));

  // A no-op (LVGL's own image widget skips the rescale) if this matches
  // image_'s current size already -- e.g. a SIZE_CHANGED on root_ that
  // didn't actually change the fitted result, such as its inset padding
  // moving content without changing its net content box.
  lv_obj_set_size(image_, fitted_width, fitted_height);
}

// ============================================================================
// Orientation
// ============================================================================

void LVField::refresh_orientation() {
  lv_display_t *display = lv_obj_get_display(root_);
  const int rotation = rotation_degrees(lv_display_get_rotation(display));
  if (rotation == last_rotation_degrees_) {
    return;
  }
  last_rotation_degrees_ = rotation;
  const bool native_portrait = lv_display_get_original_vertical_resolution(display) >
                               lv_display_get_original_horizontal_resolution(display);
  apply_map_turn(lv_field::map_turn_for(rotation, native_portrait));
}

void LVField::apply_map_turn(lv_field::MapTurn turn) {
  turn_ = turn;
  update_image_size();
  // The robot moves with the map: redraw everything.
  lv_obj_invalidate(root_);
}

lv_obj_t *LVField::object() const {
  return root_;
}
