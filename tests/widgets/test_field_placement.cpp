// Where the robot is drawn on the Field map, checked against the real field rather
// than against the generated constants: the map asset is converted to a new pixel
// size whenever the Field page's content size changes (scripts/convert-field-image.py),
// and a conversion that was subtly wrong would still be self-consistent with its own
// constants. These tests hold the placement to the field's actual geometry, and to
// where the previous asset put the robot on screen.
//
// BEHAVIOR: PAGE-016 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "lv_field_format.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "img/field26_img.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

namespace {

// The real field (WPILib's 2026 field image, as WPILib describes it): the
// playing field is 16.541 m x 8.069 m and spans 3697 x 1796 px of the 4196 x 2035 image,
// which is cropped to an equal 118 px margin on every side. That margin is
// 118 / (3697 / 16.541) = 0.528 m, so the image covers (16.541 + 1.056) x (8.069 + 1.056) m.
// (The source is 0.4% less dense vertically than horizontally: 3697 / 16.541 = 223.5 px/m,
// 1796 / 8.069 = 222.6 px/m. The firmware has one scale, taken from the length.)
constexpr double kFieldLengthM = 16.541;
constexpr double kFieldWidthM = 8.069;
constexpr double kMarginM = 118.0 * 16.541 / 3697.0;
constexpr double kImageLengthM = kFieldLengthM + 2 * kMarginM;  // 17.597
constexpr double kImageWidthM = kFieldWidthM + 2 * kMarginM;    // 9.125

// Where the Field widget puts a pose when the map is drawn at `drawn_height` px tall
// (a copy of LVField::robot_placement()'s arithmetic, from the constants a given
// asset provides): the asset's own constants scaled by drawn_height / asset_height.
lv_field::PixelOffset place(double left, double top, double drawn_height, double asset_height,
                            double asset_ppm, double asset_margin, double x_m, double y_m) {
  const double scale = drawn_height / asset_height;
  return lv_field::field_point_to_px(left, top, drawn_height, asset_margin * scale,
                                     asset_ppm * scale, x_m, y_m);
}

lv_field::PixelOffset place_current(double left, double top, double x_m, double y_m) {
  return place(left, top, FIELD26_IMAGE_HEIGHT_PX, FIELD26_IMAGE_HEIGHT_PX,
               FIELD26_PIXELS_PER_METER, FIELD26_MARGIN_PX, x_m, y_m);
}

}  // namespace

static void test_the_scale_matches_the_real_field(void) {
  // The image is (16.541 + 1.056) m long and (8.069 + 1.056) m wide, so pixels per meter
  // times those must give the image's own pixel size.
  TEST_ASSERT_DOUBLE_WITHIN(0.6, FIELD26_IMAGE_WIDTH_PX, FIELD26_PIXELS_PER_METER * kImageLengthM);
  // Vertically the source is 0.4% less dense than the one scale assumes (see above), about
  // 0.9 px of 225, plus the height's rounding to a whole pixel: 1.5, not 1.
  TEST_ASSERT_DOUBLE_WITHIN(1.5, FIELD26_IMAGE_HEIGHT_PX, FIELD26_PIXELS_PER_METER * kImageWidthM);
}

static void test_the_margin_matches_the_crop(void) {
  TEST_ASSERT_DOUBLE_WITHIN(0.01, kMarginM * FIELD26_PIXELS_PER_METER, FIELD26_MARGIN_PX);
}

static void test_the_playing_fields_corners_land_on_the_boundary_inside_the_margin(void) {
  const double left = 10.0;
  const double top = 20.0;
  // Blue origin: bottom-left corner of the playing field, a margin in from the
  // image's left and bottom edges.
  const lv_field::PixelOffset origin = place_current(left, top, 0.0, 0.0);
  TEST_ASSERT_DOUBLE_WITHIN(0.01, left + FIELD26_MARGIN_PX, origin.dx);
  TEST_ASSERT_DOUBLE_WITHIN(0.01, top + FIELD26_IMAGE_HEIGHT_PX - FIELD26_MARGIN_PX, origin.dy);

  // The opposite corner is a margin in from the image's right and top edges
  // (within a pixel horizontally; vertically within 1.5, for the source's 0.4% anisotropy and
  // the asset's height being a whole number of pixels).
  const lv_field::PixelOffset far = place_current(left, top, kFieldLengthM, kFieldWidthM);
  TEST_ASSERT_DOUBLE_WITHIN(0.7, left + FIELD26_IMAGE_WIDTH_PX - FIELD26_MARGIN_PX, far.dx);
  TEST_ASSERT_DOUBLE_WITHIN(1.5, top + FIELD26_MARGIN_PX, far.dy);
}

static void test_the_middle_of_the_field_is_the_middle_of_the_image(void) {
  const lv_field::PixelOffset center = place_current(0.0, 0.0, kFieldLengthM / 2, kFieldWidthM / 2);
  TEST_ASSERT_DOUBLE_WITHIN(1.0, FIELD26_IMAGE_WIDTH_PX / 2.0, center.dx);
  TEST_ASSERT_DOUBLE_WITHIN(1.0, FIELD26_IMAGE_HEIGHT_PX / 2.0, center.dy);
}

static void test_moving_one_meter_moves_the_robot_one_meters_worth_of_pixels(void) {
  const lv_field::PixelOffset a = place_current(0.0, 0.0, 3.0, 2.0);
  const lv_field::PixelOffset b = place_current(0.0, 0.0, 4.0, 2.0);
  const lv_field::PixelOffset c = place_current(0.0, 0.0, 3.0, 3.0);
  TEST_ASSERT_DOUBLE_WITHIN(0.01, FIELD26_PIXELS_PER_METER, b.dx - a.dx);  // +x is right
  TEST_ASSERT_DOUBLE_WITHIN(0.01, 0.0, b.dy - a.dy);
  TEST_ASSERT_DOUBLE_WITHIN(0.01, -FIELD26_PIXELS_PER_METER, c.dy - a.dy);  // +y is up the screen
  TEST_ASSERT_DOUBLE_WITHIN(0.01, 0.0, c.dx - a.dx);
}

static void test_the_robot_lands_on_the_same_screen_pixel_as_with_the_previous_300_px_asset(void) {
  // The Field page used to draw a 300 x 155 asset scaled up to 436 x 225. The map is
  // now an exact 436-wide asset drawn at its own size. Same drawn box, so a robot
  // at any pose must land on the same pixel (to within a pixel) before and after.
  constexpr double kLegacyHeight = 155.0;
  constexpr double kLegacyPpm = 17.103763;
  constexpr double kLegacyMargin = 8.551881;
  constexpr double kDrawnHeight = 225.0;  // how tall the map is on screen either way
  const double left = 10.0;
  const double top = 17.0;

  double worst = 0.0;
  for (int xi = 0; xi <= 8; ++xi) {
    for (int yi = 0; yi <= 8; ++yi) {
      const double x = kFieldLengthM * xi / 8.0;
      const double y = kFieldWidthM * yi / 8.0;
      const lv_field::PixelOffset before =
          place(left, top, kDrawnHeight, kLegacyHeight, kLegacyPpm, kLegacyMargin, x, y);
      const lv_field::PixelOffset after = place(left, top, kDrawnHeight, FIELD26_IMAGE_HEIGHT_PX,
                                                FIELD26_PIXELS_PER_METER, FIELD26_MARGIN_PX, x, y);
      const double moved =
          std::fmax(std::fabs(after.dx - before.dx), std::fabs(after.dy - before.dy));
      worst = std::fmax(worst, moved);
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(
      worst <= 1.0, "the robot moved more than a pixel on screen after regenerating the map");
}

static void test_the_asset_is_the_size_the_page_draws_it_at(void) {
  // 456 x 280 panel in landscape, less the page's inset on each side. The map
  // must be no wider than that and exactly the width that makes scaling 1.0.
  constexpr int kContentWidth = 456 - 2 * 10;
  constexpr int kContentHeight = 280 - 2 * 10;
  const double fit_scale = std::fmin(static_cast<double>(kContentWidth) / FIELD26_IMAGE_WIDTH_PX,
                                     static_cast<double>(kContentHeight) / FIELD26_IMAGE_HEIGHT_PX);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1.0, fit_scale);
}

// ---- the map turned to stay put on the panel -----------------------------------
// The display rotates with the board, but the map must not appear to: LVField draws it
// turned by whatever cancels the display's rotation (lv_field::map_turn_for()). These
// hold each turn to the unturned placement, which is checked against the real field above:
// the same pose must land on the same point of the picture, turned.

namespace {

using lv_field::MapTurn;

const MapTurn kTurns[] = {MapTurn::kNone, MapTurn::kClockwise, MapTurn::kHalfTurn,
                          MapTurn::kCounterclockwise};

const lv_image_dsc_t &image_for(MapTurn turn) {
  switch (turn) {
    case MapTurn::kClockwise:
      return field26_image_cw;
    case MapTurn::kHalfTurn:
      return field26_image_half;
    case MapTurn::kCounterclockwise:
      return field26_image_acw;
    case MapTurn::kNone:
      break;
  }
  return field26_image;
}

lv_field::PixelOffset place_turned(MapTurn turn, double left, double top, double x_m, double y_m) {
  const lv_image_dsc_t &image = image_for(turn);
  return lv_field::field_point_to_px_turned(turn, left, top, image.header.w, image.header.h,
                                            FIELD26_MARGIN_PX, FIELD26_PIXELS_PER_METER, x_m, y_m);
}

int turn_degrees(MapTurn turn) {
  switch (turn) {
    case MapTurn::kClockwise:
      return 90;
    case MapTurn::kHalfTurn:
      return 180;
    case MapTurn::kCounterclockwise:
      return 270;
    case MapTurn::kNone:
      break;
  }
  return 0;
}

}  // namespace

// BEHAVIOR: PAGE-019
static void test_each_turned_image_is_the_landscape_one_turned(void) {
  const uint16_t *landscape = reinterpret_cast<const uint16_t *>(field26_image.data);
  const int w = static_cast<int>(field26_image.header.w);
  const int h = static_cast<int>(field26_image.header.h);
  for (MapTurn turn : kTurns) {
    const lv_image_dsc_t &image = image_for(turn);
    const bool sideways = lv_field::map_turn_is_sideways(turn);
    TEST_ASSERT_EQUAL_INT(sideways ? h : w, image.header.w);
    TEST_ASSERT_EQUAL_INT(sideways ? w : h, image.header.h);
    TEST_ASSERT_EQUAL_INT(sideways ? FIELD26_TURNED_IMAGE_WIDTH_PX : FIELD26_IMAGE_WIDTH_PX,
                          image.header.w);
    TEST_ASSERT_EQUAL_INT(sideways ? FIELD26_TURNED_IMAGE_HEIGHT_PX : FIELD26_IMAGE_HEIGHT_PX,
                          image.header.h);
    TEST_ASSERT_EQUAL_INT(LV_COLOR_FORMAT_RGB565, image.header.cf);
    TEST_ASSERT_EQUAL_UINT32(field26_image.data_size, image.data_size);

    // Every pixel of the turned image is one pixel of the landscape one.
    const uint16_t *turned = reinterpret_cast<const uint16_t *>(image.data);
    int mismatches = 0;
    for (int y = 0; y < static_cast<int>(image.header.h); ++y) {
      for (int x = 0; x < static_cast<int>(image.header.w); ++x) {
        int source_x = x;
        int source_y = y;
        switch (turn) {
          case MapTurn::kClockwise:
            source_x = y;
            source_y = h - 1 - x;
            break;
          case MapTurn::kHalfTurn:
            source_x = w - 1 - x;
            source_y = h - 1 - y;
            break;
          case MapTurn::kCounterclockwise:
            source_x = w - 1 - y;
            source_y = x;
            break;
          case MapTurn::kNone:
            break;
        }
        if (turned[y * static_cast<int>(image.header.w) + x] !=
            landscape[source_y * w + source_x]) {
          ++mismatches;
        }
      }
    }
    char message[100];
    std::snprintf(message, sizeof(message), "turn %d degrees: %d pixels differ", turn_degrees(turn),
                  mismatches);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, mismatches, message);
  }
}

// BEHAVIOR: PAGE-019
static void test_a_pose_lands_on_the_same_point_of_the_picture_whichever_way_it_is_turned(void) {
  const double left = 7.0;
  const double top = 11.0;
  const double w = FIELD26_IMAGE_WIDTH_PX;
  const double h = FIELD26_IMAGE_HEIGHT_PX;
  for (MapTurn turn : kTurns) {
    double worst = 0.0;
    for (int xi = 0; xi <= 8; ++xi) {
      for (int yi = 0; yi <= 8; ++yi) {
        const double x = kFieldLengthM * xi / 8.0;
        const double y = kFieldWidthM * yi / 8.0;
        const lv_field::PixelOffset l =
            place_current(0.0, 0.0, x, y);  // (px, py) in the unturned picture
        double want_x = l.dx;
        double want_y = l.dy;
        switch (turn) {
          case MapTurn::kClockwise:
            want_x = h - l.dy;
            want_y = l.dx;
            break;
          case MapTurn::kHalfTurn:
            want_x = w - l.dx;
            want_y = h - l.dy;
            break;
          case MapTurn::kCounterclockwise:
            want_x = l.dy;
            want_y = w - l.dx;
            break;
          case MapTurn::kNone:
            break;
        }
        const lv_field::PixelOffset p = place_turned(turn, left, top, x, y);
        worst = std::fmax(
            worst, std::fmax(std::fabs(p.dx - (left + want_x)), std::fabs(p.dy - (top + want_y))));
      }
    }
    char message[100];
    std::snprintf(message, sizeof(message), "turn %d degrees: placement off by %.4f px",
                  turn_degrees(turn), worst);
    TEST_ASSERT_TRUE_MESSAGE(worst < 1e-3, message);
  }
}

// BEHAVIOR: PAGE-019
static void test_each_turn_puts_the_blue_corner_and_the_field_axes_where_it_should(void) {
  const double left = 10.0;
  const double top = 20.0;
  const double ppm = FIELD26_PIXELS_PER_METER;
  const struct {
    MapTurn turn;
    // Where the blue origin sits in the picture's own box (a margin in from which corner):
    bool origin_left, origin_top;
    // Which way +X and +Y run on screen, in units of ppm.
    double x_dx, x_dy, y_dx, y_dy;
  } cases[] = {
      {MapTurn::kNone, true, false, 1, 0, 0, -1},      // blue bottom-left; +X right, +Y up
      {MapTurn::kClockwise, true, true, 0, 1, 1, 0},   // blue top-left; +X down, +Y right
      {MapTurn::kHalfTurn, false, true, -1, 0, 0, 1},  // blue top-right; +X left, +Y down
      {MapTurn::kCounterclockwise, false, false, 0, -1, -1,
       0},  // blue bottom-right; +X up, +Y left
  };
  for (const auto &c : cases) {
    const lv_image_dsc_t &image = image_for(c.turn);
    char message[80];
    std::snprintf(message, sizeof(message), "turn %d degrees", turn_degrees(c.turn));
    const lv_field::PixelOffset origin = place_turned(c.turn, left, top, 0.0, 0.0);
    TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(
        0.01, c.origin_left ? left + FIELD26_MARGIN_PX : left + image.header.w - FIELD26_MARGIN_PX,
        origin.dx, message);
    TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(
        0.01, c.origin_top ? top + FIELD26_MARGIN_PX : top + image.header.h - FIELD26_MARGIN_PX,
        origin.dy, message);
    const lv_field::PixelOffset a = place_turned(c.turn, left, top, 3.0, 2.0);
    const lv_field::PixelOffset bx = place_turned(c.turn, left, top, 4.0, 2.0);
    const lv_field::PixelOffset by = place_turned(c.turn, left, top, 3.0, 3.0);
    TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(0.01, c.x_dx * ppm, bx.dx - a.dx, message);
    TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(0.01, c.x_dy * ppm, bx.dy - a.dy, message);
    TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(0.01, c.y_dx * ppm, by.dx - a.dx, message);
    TEST_ASSERT_DOUBLE_WITHIN_MESSAGE(0.01, c.y_dy * ppm, by.dy - a.dy, message);
  }
}

// BEHAVIOR: PAGE-019
static void test_a_robot_facing_down_the_field_points_the_way_the_map_runs(void) {
  // Rotation 0 faces +X: right on the unturned map, down / left / up on the others.
  const lv_field::PixelOffset forward = lv_field::body_offset_to_px(0.45, 0.0, 0.0, 20.0);
  const struct {
    MapTurn turn;
    double dx, dy;
  } cases[] = {{MapTurn::kNone, 9, 0},
               {MapTurn::kClockwise, 0, 9},
               {MapTurn::kHalfTurn, -9, 0},
               {MapTurn::kCounterclockwise, 0, -9}};
  for (const auto &c : cases) {
    const lv_field::PixelOffset turned = lv_field::turn_offset(c.turn, forward);
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, c.dx, turned.dx);
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, c.dy, turned.dy);
  }
}

// BEHAVIOR: PAGE-019
static void test_the_turn_cancels_the_displays_rotation(void) {
  // LVGL's display rotation turns the picture COUNTERCLOCKWISE on the panel (rotation 90 sends a
  // logical point's rightward direction to physical up), so the map's turn, clockwise, is the
  // rotation less the reference pose's: the two cancel to a constant.
  const int rotations[] = {0, 90, 180, 270};
  // The AMOLED panel is natively portrait; its landscape is rotation 90.
  const MapTurn portrait_native[] = {MapTurn::kCounterclockwise, MapTurn::kNone,
                                     MapTurn::kClockwise, MapTurn::kHalfTurn};
  for (int i = 0; i < 4; ++i) {
    const MapTurn turn = lv_field::map_turn_for(rotations[i], /*native_portrait=*/true);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(portrait_native[i]), static_cast<int>(turn));
    TEST_ASSERT_EQUAL_INT(270, ((turn_degrees(turn) - rotations[i]) % 360 + 360) % 360);
  }
  // A display whose native frame is landscape (the host tests'): rotation 0 shows the map as is.
  const MapTurn landscape_native[] = {MapTurn::kNone, MapTurn::kClockwise, MapTurn::kHalfTurn,
                                      MapTurn::kCounterclockwise};
  for (int i = 0; i < 4; ++i) {
    const MapTurn turn = lv_field::map_turn_for(rotations[i], /*native_portrait=*/false);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(landscape_native[i]), static_cast<int>(turn));
    TEST_ASSERT_EQUAL_INT(0, ((turn_degrees(turn) - rotations[i]) % 360 + 360) % 360);
  }
  // Any rotation, even an out-of-range one, gives one of the four turns.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MapTurn::kNone),
                        static_cast<int>(lv_field::map_turn_for(360, false)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(MapTurn::kCounterclockwise),
                        static_cast<int>(lv_field::map_turn_for(-90, false)));
}

// BEHAVIOR: PAGE-019
static void test_the_map_sits_at_the_same_place_on_the_panel_in_every_hold(void) {
  // The one test that does not trust this code's reading of LVGL's rotation: a real LVGL display
  // that is natively portrait, like the AMOLED panel, put through all four rotations, with LVGL's
  // own transform (lv_display_rotate_point) taking each logical point of the map to the physical
  // panel. Where the blue wall's two ends land on the panel must not depend on the rotation.
  lv_display_t *display = lv_display_create(280, 456);
  const lv_display_rotation_t lv_rotations[] = {LV_DISPLAY_ROTATION_0, LV_DISPLAY_ROTATION_90,
                                                LV_DISPLAY_ROTATION_180, LV_DISPLAY_ROTATION_270};
  const int degrees[] = {0, 90, 180, 270};
  const double poses[2][2] = {{0.0, 0.0}, {kFieldLengthM, 0.0}};  // both ends of the blue wall
  int panel[4][2][2] = {};

  for (int r = 0; r < 4; ++r) {
    lv_display_set_rotation(display, lv_rotations[r]);
    const double width = lv_display_get_horizontal_resolution(display);
    const double height = lv_display_get_vertical_resolution(display);
    const MapTurn turn = lv_field::map_turn_for(degrees[r], /*native_portrait=*/true);
    const lv_image_dsc_t &image = image_for(turn);
    // The widget centers the map in the page; the page is the whole logical screen here.
    const double left = std::floor((width - image.header.w) / 2.0);
    const double top = std::floor((height - image.header.h) / 2.0);
    for (int p = 0; p < 2; ++p) {
      const lv_field::PixelOffset logical = place_turned(turn, left, top, poses[p][0], poses[p][1]);
      const int lx = static_cast<int>(std::lround(logical.dx));
      const int ly = static_cast<int>(std::lround(logical.dy));
      // LVGL turns a physical point into a logical one; find the physical point that gives ours.
      bool found = false;
      for (int py = 0; py < 456 && !found; ++py) {
        for (int px = 0; px < 280 && !found; ++px) {
          lv_point_t point = {px, py};
          lv_display_rotate_point(display, &point);
          if (point.x == lx && point.y == ly) {
            panel[r][p][0] = px;
            panel[r][p][1] = py;
            found = true;
          }
        }
      }
      char message[100];
      std::snprintf(message, sizeof(message), "rotation %d: logical (%d, %d) is off the panel",
                    degrees[r], lx, ly);
      TEST_ASSERT_TRUE_MESSAGE(found, message);
    }
  }
  for (int r = 1; r < 4; ++r) {
    for (int p = 0; p < 2; ++p) {
      char message[120];
      std::snprintf(message, sizeof(message),
                    "rotation %d puts field point %d at panel (%d, %d), rotation 0 at (%d, %d)",
                    degrees[r], p, panel[r][p][0], panel[r][p][1], panel[0][p][0], panel[0][p][1]);
      TEST_ASSERT_INT_WITHIN_MESSAGE(2, panel[0][p][0], panel[r][p][0], message);
      TEST_ASSERT_INT_WITHIN_MESSAGE(2, panel[0][p][1], panel[r][p][1], message);
    }
  }
  // And the two ends really are the length of the field apart (a real placement, not a collapse).
  const int dx = panel[0][1][0] - panel[0][0][0];
  const int dy = panel[0][1][1] - panel[0][0][1];
  TEST_ASSERT_TRUE(std::abs(dx) + std::abs(dy) > 350);
  lv_display_delete(display);
}

// BEHAVIOR: PAGE-019
static void test_each_turned_image_exactly_fits_its_page(void) {
  // 456 x 280 landscape and 280 x 456 portrait panels, less the page's 10 px inset: 436 x 260
  // and 260 x 436. The quarter-turned images fit the portrait page by height, the others the
  // landscape page by width, each at scale exactly 1.0 (so nothing is scaled).
  for (MapTurn turn : kTurns) {
    const bool sideways = lv_field::map_turn_is_sideways(turn);
    const double content_w = sideways ? 280 - 20 : 456 - 20;
    const double content_h = sideways ? 456 - 20 : 280 - 20;
    const lv_image_dsc_t &image = image_for(turn);
    const double fit = std::fmin(content_w / image.header.w, content_h / image.header.h);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 1.0, fit);
  }
}

int main(void) {
  lv_init();
  UNITY_BEGIN();
  RUN_TEST(test_the_scale_matches_the_real_field);
  RUN_TEST(test_the_margin_matches_the_crop);
  RUN_TEST(test_the_playing_fields_corners_land_on_the_boundary_inside_the_margin);
  RUN_TEST(test_the_middle_of_the_field_is_the_middle_of_the_image);
  RUN_TEST(test_moving_one_meter_moves_the_robot_one_meters_worth_of_pixels);
  RUN_TEST(test_the_robot_lands_on_the_same_screen_pixel_as_with_the_previous_300_px_asset);
  RUN_TEST(test_the_asset_is_the_size_the_page_draws_it_at);
  RUN_TEST(test_each_turned_image_is_the_landscape_one_turned);
  RUN_TEST(test_a_pose_lands_on_the_same_point_of_the_picture_whichever_way_it_is_turned);
  RUN_TEST(test_each_turn_puts_the_blue_corner_and_the_field_axes_where_it_should);
  RUN_TEST(test_a_robot_facing_down_the_field_points_the_way_the_map_runs);
  RUN_TEST(test_the_turn_cancels_the_displays_rotation);
  RUN_TEST(test_the_map_sits_at_the_same_place_on_the_panel_in_every_hold);
  RUN_TEST(test_each_turned_image_exactly_fits_its_page);
  return UNITY_END();
}
