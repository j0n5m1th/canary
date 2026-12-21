#pragma once

// Pure, LVGL-free coordinate math for LVField (see lv_field.h): turning a
// WPILib Pose2d (meters, always blue-alliance-origin -- see lv_field.h's
// own comment) into pixel offsets against a field background image. Kept
// separate so it's unit-testable without a running LVGL context -- see
// tests/widgets/test_lv_field_format.cpp.
//
// WPILib's field coordinate convention (matching Rotation2d and this
// project's field26_img.h-generated background): the field's blue-alliance
// origin is its bottom-left corner as drawn (see field26_img.h's own
// comment); +X runs along the field's long axis away from the blue
// alliance wall, +Y runs "up" on a top-down view (left of the blue driver
// station), and a positive rotation is counter-clockwise from +X -- the
// same right-handed, Y-up convention as ordinary 2D math, NOT the
// arbitrary "0 = up on screen" convention nt4_swerve_chassis.cpp's
// abstract (no field backdrop) diagram uses. Screen/image pixel space has
// Y growing downward, so every transform below negates the Y component
// once to go from field meters to screen pixels.

#include <cmath>
#include <cstdint>

namespace lv_field {

struct PixelOffset {
  float dx;
  float dy;
};

// A body-frame offset (bx_m along the robot's own forward axis, by_m along
// its own left axis -- e.g. a robot-square corner or the forward arrow's
// tip, always given as if the robot were at zero rotation) rotated by the
// robot's actual field rotation and scaled to a pixel offset. Used both for
// the robot-square outline's 4 corners and the center forward arrow -- see
// lv_field.h's draw().
inline PixelOffset body_offset_to_px(double bx_m, double by_m, double rotation_rad,
                                     double pixels_per_meter) {
  // Single-precision trig: the result is a pixel offset (meters here stay double).
  const float angle = static_cast<float>(rotation_rad);
  const double c = static_cast<double>(std::cos(angle));
  const double s = static_cast<double>(std::sin(angle));
  const double field_x = bx_m * c - by_m * s;
  const double field_y = bx_m * s + by_m * c;
  return PixelOffset{
      static_cast<float>(field_x * pixels_per_meter),
      static_cast<float>(-field_y * pixels_per_meter),
  };
}

// A field-absolute point (x_m, y_m, meters from the blue origin) placed
// against a background image whose top-left corner is at screen pixel
// (image_left_px, image_top_px), image_height_px tall, with margin_px of
// letterboxing between the image's own edge and the playing field's
// boundary on every side (see field26_img.h) at pixels_per_meter scale.
inline PixelOffset field_point_to_px(double image_left_px, double image_top_px,
                                     double image_height_px, double margin_px,
                                     double pixels_per_meter, double x_m, double y_m) {
  return PixelOffset{
      static_cast<float>(image_left_px + margin_px + x_m * pixels_per_meter),
      static_cast<float>(image_top_px + (image_height_px - margin_px) - y_m * pixels_per_meter),
  };
}

// ---- the map turned to stay put on the panel ----------------------------------------
//
// The display rotates with the board (so the UI stays upright for whoever holds it), but
// the field map is meant to sit in exactly the same place on the panel whichever way the
// board is held, so it must not turn with the display. LVField therefore draws the map
// turned by whatever cancels the display's rotation, and every placement below is turned
// with it. The turn is relative to the display's own frame.

enum class MapTurn {
  kNone,              // as drawn: long axis horizontal, blue wall on the left
  kClockwise,         // a quarter-turn clockwise: blue wall at the top, +X down the screen
  kHalfTurn,          // upside down: blue wall on the right
  kCounterclockwise,  // a quarter-turn counterclockwise: blue wall at the bottom, +X up the screen
};

// Whether the turn swaps the picture's width and height.
inline bool map_turn_is_sideways(MapTurn turn) {
  return turn == MapTurn::kClockwise || turn == MapTurn::kCounterclockwise;
}

// The turn that keeps the map in one place on the panel. display_rotation_degrees is
// LVGL's display rotation (0, 90, 180 or 270 from the display's native frame).
//
// The direction matters and is easy to get backwards: LVGL's rotation turns the picture
// COUNTERCLOCKWISE on the panel (rotation 90 sends a logical point's rightward direction to
// physical up -- see lv_display_rotate_point()), so the turn that cancels it is clockwise:
// the map's turn, in degrees clockwise, is the rotation less a reference. tests/widgets/
// test_field_placement.cpp checks this against LVGL's own transform rather than trusting
// this comment.
//
// native_portrait is whether the display's native frame is taller than wide, as the
// AMOLED panel's is (its landscape is rotation 90); the reference pose is the one showing
// landscape unturned: rotation 90 there, rotation 0 on a native-landscape display.
//
// On the AMOLED board: Landscape (90) -> none, LandscapeFlipped (270) -> half-turn,
// Portrait (0) -> counterclockwise, PortraitFlipped (180) -> clockwise.
inline MapTurn map_turn_for(int display_rotation_degrees, bool native_portrait) {
  const int reference = native_portrait ? 90 : 0;
  const int turn = ((display_rotation_degrees - reference) % 360 + 360) % 360;
  switch (turn / 90) {
    case 1:
      return MapTurn::kClockwise;
    case 2:
      return MapTurn::kHalfTurn;
    case 3:
      return MapTurn::kCounterclockwise;
    default:
      return MapTurn::kNone;
  }
}

// A landscape-map pixel offset turned the same way (right becomes down for a clockwise
// turn, up for an counterclockwise one). Applied to body_offset_to_px()'s result so the
// robot's outline and arrow turn with the map.
inline PixelOffset turn_offset(MapTurn turn, PixelOffset offset) {
  switch (turn) {
    case MapTurn::kClockwise:
      return PixelOffset{-offset.dy, offset.dx};
    case MapTurn::kHalfTurn:
      return PixelOffset{-offset.dx, -offset.dy};
    case MapTurn::kCounterclockwise:
      return PixelOffset{offset.dy, -offset.dx};
    case MapTurn::kNone:
      break;
  }
  return offset;
}

// field_point_to_px() for the map drawn turned: the same field point, placed against the
// turned picture drawn as an image_width_px x image_height_px box at (image_left_px,
// image_top_px) -- the turned picture's own size, so width and height are swapped for a
// quarter-turn. margin_px and pixels_per_meter are as for the unturned picture at the
// same scale.
inline PixelOffset field_point_to_px_turned(MapTurn turn, double image_left_px, double image_top_px,
                                            double image_width_px, double image_height_px,
                                            double margin_px, double pixels_per_meter, double x_m,
                                            double y_m) {
  // The unturned picture's size, and the point's place in it.
  const bool sideways = map_turn_is_sideways(turn);
  const double w = sideways ? image_height_px : image_width_px;
  const double h = sideways ? image_width_px : image_height_px;
  const double px = margin_px + x_m * pixels_per_meter;
  const double py = (h - margin_px) - y_m * pixels_per_meter;
  switch (turn) {
    case MapTurn::kClockwise:
      return PixelOffset{static_cast<float>(image_left_px + h - py),
                         static_cast<float>(image_top_px + px)};
    case MapTurn::kHalfTurn:
      return PixelOffset{static_cast<float>(image_left_px + w - px),
                         static_cast<float>(image_top_px + h - py)};
    case MapTurn::kCounterclockwise:
      return PixelOffset{static_cast<float>(image_left_px + py),
                         static_cast<float>(image_top_px + w - px)};
    case MapTurn::kNone:
      break;
  }
  return PixelOffset{static_cast<float>(image_left_px + px), static_cast<float>(image_top_px + py)};
}

// Integer screen-pixel box, inclusive on both ends (same convention as
// lv_area_t), so LVField can pass it straight to lv_obj_invalidate_area().
struct PixelBounds {
  int32_t x1;
  int32_t y1;
  int32_t x2;
  int32_t y2;
};

// The axis-aligned box covering everything LVField::draw() paints for a
// robot centered at (center_x_px, center_y_px): the square's 4 corners
// (half_side_m from the center along each body axis), rotated by
// rotation_rad, grown by pad_px on every side. The forward arrow always lies
// inside the square, so the corners alone bound it; pad_px must cover the
// stroke's half-width plus the draw code's pixel rounding. Returns false,
// leaving *out untouched, when any input is non-finite (a NaN pose): the
// caller then has no meaningful box and should invalidate the whole widget.
inline bool robot_bounds_px(float center_x_px, float center_y_px, double half_side_m,
                            double rotation_rad, double pixels_per_meter, int32_t pad_px,
                            PixelBounds *out) {
  if (!std::isfinite(center_x_px) || !std::isfinite(center_y_px) || !std::isfinite(rotation_rad) ||
      !std::isfinite(pixels_per_meter)) {
    return false;
  }
  // Rotating a square about its center: the farthest corner along x (and
  // along y) is half_side * (|cos| + |sin|) away.
  const float angle = static_cast<float>(rotation_rad);
  const double reach_px =
      half_side_m * pixels_per_meter *
      static_cast<double>(std::fabs(std::cos(angle)) + std::fabs(std::sin(angle)));
  out->x1 = static_cast<int32_t>(std::floor(static_cast<double>(center_x_px) - reach_px)) - pad_px;
  out->y1 = static_cast<int32_t>(std::floor(static_cast<double>(center_y_px) - reach_px)) - pad_px;
  out->x2 = static_cast<int32_t>(std::ceil(static_cast<double>(center_x_px) + reach_px)) + pad_px;
  out->y2 = static_cast<int32_t>(std::ceil(static_cast<double>(center_y_px) + reach_px)) + pad_px;
  return true;
}

// A non-finite rotation (which shouldn't happen, but would otherwise poison
// every body_offset_to_px() call for this frame -- the whole robot square,
// not just one corner) falls back to 0.0 (drawn facing +X), the same "safe
// default until first real value" convention nt4_swerve_chassis.cpp uses
// for its own chassis_rotation_rad.
inline double safe_rotation_rad(double rotation_rad) {
  return std::isfinite(rotation_rad) ? rotation_rad : 0.0;
}

}  // namespace lv_field
