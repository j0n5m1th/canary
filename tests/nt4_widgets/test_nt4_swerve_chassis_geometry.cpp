// Host-side tests for the pure geometry math inside
// src/nt4_widgets/nt4_swerve_chassis.cpp -- rotated_point(),
// rotate_offset(), compute_diagram_layout(), accumulate_point(),
// accumulate_arrow(), diagram_bounds(). These are genuinely pure (only
// dependency beyond <cmath>/<cstring> is lv_area_t, a plain struct) but
// live in an anonymous namespace inside a .cpp that also needs a real NT4
// client and Pico SDK to build -- see tests/CMakeLists.txt's
// test_nt4_swerve_chassis_geometry target for the fakes that make that
// possible on the host.
//
// This is the widget that was repeatedly the source of
// this project's visual/perf bugs (a color bug that forced the stamp-based
// render approach, ghosting/trailing from bounding-box sizing, the whole
// NT4-disconnect investigation) -- yet none of its geometry had a single
// regression test before this file. A sign error in rotate_offset()'s
// angle convention, or a too-tight diagram_bounds(), would be silent and
// only ever caught by eyeballing a rendered frame.
//
// #include's the real .cpp directly (not linked as a separate translation
// unit) specifically to reach its anonymous-namespace (internal-linkage)
// functions without changing their visibility for production callers --
// nt4_swerve_chassis.cpp itself is completely unmodified, and still
// compiles entirely normally into the real firmware. Standard technique
// for testing internal-linkage logic without weakening its encapsulation.

#include <cmath>
#include <cstdint>
#include <cstring>

#include "lvgl.h"

#include "nt4_swerve_chassis.cpp"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

namespace {
void pack_double(uint8_t *buf, size_t offset, double value) {
  std::memcpy(buf + offset, &value, sizeof(double));
}
}  // namespace

// ============================================================================
// rotated_point() / rotate_offset()
// ============================================================================

static void test_rotated_point_zero_angle_points_up(void) {
  const Point p = rotated_point(100.0f, 100.0f, 0.0, 10.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 100.0f, p.x);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 90.0f, p.y);  // screen Y grows downward -- "up" is -Y.
}

static void test_rotated_point_90_degrees_points_left(void) {
  // Positive angle = CCW/left, per this file's own documented convention.
  const Point p = rotated_point(100.0f, 100.0f, kPi / 2.0, 10.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 90.0f, p.x);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 100.0f, p.y);
}

static void test_rotate_offset_zero_extra_rotation_is_identity(void) {
  const Point p = rotate_offset(-3.0f, -4.0f, 0.0);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -3.0f, p.x);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, -4.0f, p.y);
}

static void test_rotate_offset_zero_length_offset_stays_at_origin(void) {
  const Point p = rotate_offset(0.0f, 0.0f, 1.23);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, p.x);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, p.y);
}

static void test_rotate_offset_90_degree_rotation(void) {
  const Point p = rotate_offset(-1.0f, -1.0f, kPi / 2.0);
  TEST_ASSERT_FLOAT_WITHIN(0.02f, -1.0f, p.x);
  TEST_ASSERT_FLOAT_WITHIN(0.02f, 1.0f, p.y);
}

// ============================================================================
// compute_diagram_layout()
// ============================================================================

static void test_compute_diagram_layout_invalid_for_tiny_area(void) {
  const lv_area_t area{0, 0, 0, 0};
  const DiagramLayout layout = compute_diagram_layout(area, false, nullptr, false, nullptr);
  TEST_ASSERT_FALSE(layout.valid);
}

static void test_compute_diagram_layout_places_wheels_per_module_convention(void) {
  // Confirms the header's own documented module-index-to-screen-corner
  // convention (0=FrontLeft up-left, 1=FrontRight up-right, 2=BackLeft
  // down-left, 3=BackRight down-right) at zero chassis rotation -- this
  // is the exact convention that's easy to get backwards (a mirrored
  // layout still looks like a plausible rotated square, per this file's
  // own comment on rotate_offset()).
  const lv_area_t area{0, 0, 199, 199};
  const DiagramLayout layout = compute_diagram_layout(area, false, nullptr, false, nullptr);
  TEST_ASSERT_TRUE(layout.valid);

  const float cx = (area.x1 + area.x2) / 2.0f;
  const float cy = (area.y1 + area.y2) / 2.0f;

  TEST_ASSERT_TRUE_MESSAGE(layout.wheels[0].pos.x < cx && layout.wheels[0].pos.y < cy,
                           "module 0 (FrontLeft) should be up-and-left of center");
  TEST_ASSERT_TRUE_MESSAGE(layout.wheels[1].pos.x > cx && layout.wheels[1].pos.y < cy,
                           "module 1 (FrontRight) should be up-and-right of center");
  TEST_ASSERT_TRUE_MESSAGE(layout.wheels[2].pos.x < cx && layout.wheels[2].pos.y > cy,
                           "module 2 (BackLeft) should be down-and-left of center");
  TEST_ASSERT_TRUE_MESSAGE(layout.wheels[3].pos.x > cx && layout.wheels[3].pos.y > cy,
                           "module 3 (BackRight) should be down-and-right of center");
}

static void test_compute_diagram_layout_positive_velocity_sets_arrow(void) {
  const lv_area_t area{0, 0, 199, 199};
  uint8_t raw[kModuleCount * kModuleStructSize] = {};
  pack_double(raw, 0, 2.5);  // module 0 velocity_mps
  pack_double(raw, 8, 0.0);  // module 0 angle_rad

  const DiagramLayout layout = compute_diagram_layout(area, false, nullptr, true, raw);
  TEST_ASSERT_TRUE(layout.wheels[0].has_arrow);
  TEST_ASSERT_DOUBLE_WITHIN(0.0001, 0.0, layout.wheels[0].angle_rad);
  // Length interpolates linearly from [circle_radius, 2*circle_radius]
  // over |velocity| in [0, kMaxArrowVelocityMps].
  const float expected = layout.circle_radius + (2.5f / 5.0f) * layout.circle_radius;
  TEST_ASSERT_FLOAT_WITHIN(0.01f, expected, layout.wheels[0].arrow_length);
}

static void test_compute_diagram_layout_negative_velocity_flips_angle(void) {
  const lv_area_t area{0, 0, 199, 199};
  uint8_t raw[kModuleCount * kModuleStructSize] = {};
  pack_double(raw, 0, -2.0);
  pack_double(raw, 8, 0.3);

  const DiagramLayout layout = compute_diagram_layout(area, false, nullptr, true, raw);
  TEST_ASSERT_TRUE(layout.wheels[0].has_arrow);
  TEST_ASSERT_DOUBLE_WITHIN(0.0001, 0.3 + kPi, layout.wheels[0].angle_rad);
}

static void test_compute_diagram_layout_velocity_clamped_at_max(void) {
  const lv_area_t area{0, 0, 199, 199};
  uint8_t raw[kModuleCount * kModuleStructSize] = {};
  pack_double(raw, 0, 500.0);  // far past kMaxArrowVelocityMps
  pack_double(raw, 8, 0.0);

  const DiagramLayout layout = compute_diagram_layout(area, false, nullptr, true, raw);
  const float expected_max_length = layout.circle_radius * 2.0f;
  TEST_ASSERT_FLOAT_WITHIN(0.01f, expected_max_length, layout.wheels[0].arrow_length);
}

static void test_compute_diagram_layout_ignores_non_finite_velocity(void) {
  const lv_area_t area{0, 0, 199, 199};
  uint8_t raw[kModuleCount * kModuleStructSize] = {};
  pack_double(raw, 0, std::nan(""));
  pack_double(raw, 8, 0.0);

  const DiagramLayout layout = compute_diagram_layout(area, false, nullptr, true, raw);
  TEST_ASSERT_FALSE(layout.wheels[0].has_arrow);
}

static void test_compute_diagram_layout_uses_pose_rotation(void) {
  const lv_area_t area{0, 0, 199, 199};
  uint8_t pose_raw[24] = {};
  pack_double(pose_raw, 16, kPi / 2.0);

  const DiagramLayout layout = compute_diagram_layout(area, true, pose_raw, false, nullptr);
  TEST_ASSERT_DOUBLE_WITHIN(0.0001, kPi / 2.0, layout.chassis_rotation_rad);
}

static void test_compute_diagram_layout_ignores_non_finite_pose_rotation(void) {
  const lv_area_t area{0, 0, 199, 199};
  uint8_t pose_raw[24] = {};
  pack_double(pose_raw, 16, std::nan(""));

  const DiagramLayout layout = compute_diagram_layout(area, true, pose_raw, false, nullptr);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, layout.chassis_rotation_rad);
}

// ============================================================================
// accumulate_point() / accumulate_arrow()
// ============================================================================

static void test_accumulate_point_seeds_bounds_on_first_call(void) {
  lv_area_t bounds{};
  bool has_any = false;
  accumulate_point(bounds, has_any, 10.4f, -5.6f);
  TEST_ASSERT_TRUE(has_any);
  TEST_ASSERT_EQUAL_INT32(10, bounds.x1);
  TEST_ASSERT_EQUAL_INT32(10, bounds.x2);
  TEST_ASSERT_EQUAL_INT32(-6, bounds.y1);
  TEST_ASSERT_EQUAL_INT32(-6, bounds.y2);
}

static void test_accumulate_point_grows_bounds(void) {
  lv_area_t bounds{};
  bool has_any = false;
  accumulate_point(bounds, has_any, 0.0f, 0.0f);
  accumulate_point(bounds, has_any, 20.0f, -10.0f);
  TEST_ASSERT_EQUAL_INT32(0, bounds.x1);
  TEST_ASSERT_EQUAL_INT32(20, bounds.x2);
  TEST_ASSERT_EQUAL_INT32(-10, bounds.y1);
  TEST_ASSERT_EQUAL_INT32(0, bounds.y2);
}

static void test_accumulate_arrow_no_op_for_non_positive_length(void) {
  lv_area_t bounds{};
  bool has_any = false;
  accumulate_arrow(bounds, has_any, Point{5.0f, 5.0f}, 0.0f);
  TEST_ASSERT_FALSE(has_any);
}

static void test_accumulate_arrow_grows_by_scaled_reach(void) {
  lv_area_t bounds{};
  bool has_any = false;
  accumulate_arrow(bounds, has_any, Point{0.0f, 0.0f}, 10.0f);
  TEST_ASSERT_TRUE(has_any);
  // kArrowBoundsFactor (1.4) applied to length -- see accumulate_arrow()'s
  // own comment for why it's larger than the arrow's own geometric reach.
  TEST_ASSERT_EQUAL_INT32(-14, bounds.x1);
  TEST_ASSERT_EQUAL_INT32(14, bounds.x2);
  TEST_ASSERT_EQUAL_INT32(-14, bounds.y1);
  TEST_ASSERT_EQUAL_INT32(14, bounds.y2);
}

// ============================================================================
// diagram_bounds()
// ============================================================================

static void test_diagram_bounds_matches_hand_computed_box(void) {
  DiagramLayout layout;
  layout.valid = true;
  layout.square_corners[0] = Point{-1.0f, -1.0f};
  layout.square_corners[1] = Point{1.0f, -1.0f};
  layout.square_corners[2] = Point{1.0f, 1.0f};
  layout.square_corners[3] = Point{-1.0f, 1.0f};
  layout.forward_origin = Point{0.0f, -5.0f};
  layout.square_half_side = 10.0f;  // diagram_bounds() uses this as the
                                    // forward-marker arrow's length.
  layout.circle_radius = 0.5f;
  for (WheelLayout &wheel : layout.wheels) {
    wheel = WheelLayout{};
    wheel.pos = Point{0.0f, 0.0f};
    // has_arrow left false -- only the corners/forward-marker/wheel-circle
    // extents matter for this case.
  }

  const lv_area_t bounds = diagram_bounds(layout);

  // Dominant extent is the forward-marker arrow: reach = 10 * 1.4 = 14,
  // centered at (0, -5) -> box [-14, 14] x [-19, 9]. Corners ([-1,1] both
  // axes) and wheel circles ([-0.5, 0.5] both axes) both stay inside that
  // box on X, but the corners' own y=1 doesn't exceed the arrow's y2=9
  // either, so the arrow box alone determines the pre-padding bounds here.
  // kBoundsPad = kStrokeWidth/2 + 2 = 3 is then added on every side.
  constexpr int32_t kBoundsPad = kStrokeWidth / 2 + 2;
  TEST_ASSERT_EQUAL_INT32(-14 - kBoundsPad, bounds.x1);
  TEST_ASSERT_EQUAL_INT32(14 + kBoundsPad, bounds.x2);
  TEST_ASSERT_EQUAL_INT32(-19 - kBoundsPad, bounds.y1);
  TEST_ASSERT_EQUAL_INT32(9 + kBoundsPad, bounds.y2);
}

static void test_diagram_bounds_includes_wheel_arrows(void) {
  DiagramLayout layout;
  layout.valid = true;
  for (Point &corner : layout.square_corners) {
    corner = Point{0.0f, 0.0f};
  }
  layout.forward_origin = Point{0.0f, 0.0f};
  layout.square_half_side = 0.0f;  // forward-marker arrow: no-op (zero length).
  layout.circle_radius = 1.0f;
  for (WheelLayout &wheel : layout.wheels) {
    wheel = WheelLayout{};
    wheel.pos = Point{0.0f, 0.0f};
  }
  // One wheel with a long arrow reaching far to the right.
  layout.wheels[1].pos = Point{50.0f, 0.0f};
  layout.wheels[1].has_arrow = true;
  layout.wheels[1].angle_rad = kPi / 2.0;  // direction doesn't matter to accumulate_arrow()'s box.
  layout.wheels[1].arrow_length = 20.0f;

  const lv_area_t bounds = diagram_bounds(layout);
  // reach = 20 * 1.4 = 28, centered at (50, 0) -> x2 reaches 78, plus padding.
  constexpr int32_t kBoundsPad = kStrokeWidth / 2 + 2;
  TEST_ASSERT_EQUAL_INT32(78 + kBoundsPad, bounds.x2);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_rotated_point_zero_angle_points_up);
  RUN_TEST(test_rotated_point_90_degrees_points_left);
  RUN_TEST(test_rotate_offset_zero_extra_rotation_is_identity);
  RUN_TEST(test_rotate_offset_zero_length_offset_stays_at_origin);
  RUN_TEST(test_rotate_offset_90_degree_rotation);
  RUN_TEST(test_compute_diagram_layout_invalid_for_tiny_area);
  RUN_TEST(test_compute_diagram_layout_places_wheels_per_module_convention);
  RUN_TEST(test_compute_diagram_layout_positive_velocity_sets_arrow);
  RUN_TEST(test_compute_diagram_layout_negative_velocity_flips_angle);
  RUN_TEST(test_compute_diagram_layout_velocity_clamped_at_max);
  RUN_TEST(test_compute_diagram_layout_ignores_non_finite_velocity);
  RUN_TEST(test_compute_diagram_layout_uses_pose_rotation);
  RUN_TEST(test_compute_diagram_layout_ignores_non_finite_pose_rotation);
  RUN_TEST(test_accumulate_point_seeds_bounds_on_first_call);
  RUN_TEST(test_accumulate_point_grows_bounds);
  RUN_TEST(test_accumulate_arrow_no_op_for_non_positive_length);
  RUN_TEST(test_accumulate_arrow_grows_by_scaled_reach);
  RUN_TEST(test_diagram_bounds_matches_hand_computed_box);
  RUN_TEST(test_diagram_bounds_includes_wheel_arrows);
  return UNITY_END();
}
