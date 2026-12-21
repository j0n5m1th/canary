#include "lv_field_format.h"

#include <cmath>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_body_offset_to_px_forward_zero_rotation(void) {
  const lv_field::PixelOffset px = lv_field::body_offset_to_px(1.0, 0.0, 0.0, 10.0);
  TEST_ASSERT_EQUAL_DOUBLE(10.0, px.dx);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, px.dy);
}

static void test_body_offset_to_px_left_zero_rotation(void) {
  // +Y (left, in the robot's own body frame) is "up" on screen -- negative
  // pixel dy.
  const lv_field::PixelOffset px = lv_field::body_offset_to_px(0.0, 1.0, 0.0, 10.0);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 0.0, px.dx);
  TEST_ASSERT_EQUAL_DOUBLE(-10.0, px.dy);
}

static void test_body_offset_to_px_quarter_turn(void) {
  // A 90 degree (CCW) rotation turns the forward (+X) axis into the field's
  // +Y axis, i.e. "up" on screen.
  constexpr double kPi = 3.14159265358979323846;
  const lv_field::PixelOffset px = lv_field::body_offset_to_px(1.0, 0.0, kPi / 2.0, 10.0);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, 0.0, px.dx);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, -10.0, px.dy);
}

static void test_field_point_to_px_origin_is_bottom_left_margin(void) {
  const lv_field::PixelOffset px =
      lv_field::field_point_to_px(/*image_left=*/0.0, /*image_top=*/0.0, /*image_height=*/155.0,
                                  /*margin=*/8.55, /*ppm=*/17.10, /*x_m=*/0.0, /*y_m=*/0.0);
  TEST_ASSERT_DOUBLE_WITHIN(1e-3, 8.55, px.dx);
  TEST_ASSERT_DOUBLE_WITHIN(1e-3, 146.45, px.dy);
}

static void test_field_point_to_px_scales_with_image_position(void) {
  // Same field point, image placed at a non-zero screen offset -- the
  // offset should shift straight through.
  const lv_field::PixelOffset at_origin =
      lv_field::field_point_to_px(0.0, 0.0, 155.0, 8.55, 17.10, 2.0, 1.0);
  const lv_field::PixelOffset shifted =
      lv_field::field_point_to_px(50.0, 20.0, 155.0, 8.55, 17.10, 2.0, 1.0);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, at_origin.dx + 50.0, shifted.dx);
  TEST_ASSERT_DOUBLE_WITHIN(1e-6, at_origin.dy + 20.0, shifted.dy);
}

static void test_field_point_to_px_y_increases_upward(void) {
  // Increasing y_m (field-relative "up") must decrease the pixel Y
  // (screen "up").
  const lv_field::PixelOffset low =
      lv_field::field_point_to_px(0.0, 0.0, 155.0, 8.55, 17.10, 0.0, 1.0);
  const lv_field::PixelOffset high =
      lv_field::field_point_to_px(0.0, 0.0, 155.0, 8.55, 17.10, 0.0, 2.0);
  TEST_ASSERT_TRUE(high.dy < low.dy);
}

static void test_safe_rotation_rad_finite_passthrough(void) {
  TEST_ASSERT_EQUAL_DOUBLE(1.23, lv_field::safe_rotation_rad(1.23));
}

static void test_safe_rotation_rad_nan_falls_back_to_zero(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, lv_field::safe_rotation_rad(std::nan("")));
}

static void test_safe_rotation_rad_infinity_falls_back_to_zero(void) {
  TEST_ASSERT_EQUAL_DOUBLE(0.0, lv_field::safe_rotation_rad(INFINITY));
}

static void test_robot_bounds_px_zero_rotation(void) {
  // 0.5 m half-side at 10 px/m: corners 5 px from the center on each axis.
  lv_field::PixelBounds b;
  TEST_ASSERT_TRUE(lv_field::robot_bounds_px(100.0f, 50.0f, 0.5, 0.0, 10.0, 3, &b));
  TEST_ASSERT_EQUAL_INT32(92, b.x1);
  TEST_ASSERT_EQUAL_INT32(42, b.y1);
  TEST_ASSERT_EQUAL_INT32(108, b.x2);
  TEST_ASSERT_EQUAL_INT32(58, b.y2);
}

static void test_robot_bounds_px_covers_rotated_corners(void) {
  // At 45 degrees a corner points straight along an axis, so the box grows
  // to half_side * sqrt(2) -- and every actual rotated corner must be
  // inside it at any angle.
  constexpr double kPi = 3.14159265358979323846;
  for (int step = 0; step < 16; ++step) {
    const double rotation = step * kPi / 8.0 + 0.1;
    lv_field::PixelBounds b;
    TEST_ASSERT_TRUE(lv_field::robot_bounds_px(100.0f, 50.0f, 0.45, rotation, 25.0, 0, &b));
    const double signs[4][2] = {{1, 1}, {1, -1}, {-1, -1}, {-1, 1}};
    for (const auto &sign : signs) {
      const lv_field::PixelOffset corner =
          lv_field::body_offset_to_px(sign[0] * 0.45, sign[1] * 0.45, rotation, 25.0);
      TEST_ASSERT_TRUE(100.0f + corner.dx >= b.x1 && 100.0f + corner.dx <= b.x2);
      TEST_ASSERT_TRUE(50.0f + corner.dy >= b.y1 && 50.0f + corner.dy <= b.y2);
    }
  }
  lv_field::PixelBounds diag;
  TEST_ASSERT_TRUE(lv_field::robot_bounds_px(0.0f, 0.0f, 0.5, kPi / 4.0, 10.0, 0, &diag));
  TEST_ASSERT_EQUAL_INT32(-8, diag.x1);  // floor(-7.07)
  TEST_ASSERT_EQUAL_INT32(8, diag.x2);   // ceil(7.07)
}

static void test_robot_bounds_px_rejects_non_finite(void) {
  lv_field::PixelBounds b{1, 2, 3, 4};
  TEST_ASSERT_FALSE(lv_field::robot_bounds_px(std::nanf(""), 0.0f, 0.5, 0.0, 10.0, 3, &b));
  TEST_ASSERT_FALSE(lv_field::robot_bounds_px(0.0f, INFINITY, 0.5, 0.0, 10.0, 3, &b));
  TEST_ASSERT_FALSE(lv_field::robot_bounds_px(0.0f, 0.0f, 0.5, std::nan(""), 10.0, 3, &b));
  TEST_ASSERT_EQUAL_INT32(1, b.x1);  // untouched
  TEST_ASSERT_EQUAL_INT32(4, b.y2);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_body_offset_to_px_forward_zero_rotation);
  RUN_TEST(test_body_offset_to_px_left_zero_rotation);
  RUN_TEST(test_body_offset_to_px_quarter_turn);
  RUN_TEST(test_field_point_to_px_origin_is_bottom_left_margin);
  RUN_TEST(test_field_point_to_px_scales_with_image_position);
  RUN_TEST(test_field_point_to_px_y_increases_upward);
  RUN_TEST(test_safe_rotation_rad_finite_passthrough);
  RUN_TEST(test_safe_rotation_rad_nan_falls_back_to_zero);
  RUN_TEST(test_safe_rotation_rad_infinity_falls_back_to_zero);
  RUN_TEST(test_robot_bounds_px_zero_rotation);
  RUN_TEST(test_robot_bounds_px_covers_rotated_corners);
  RUN_TEST(test_robot_bounds_px_rejects_non_finite);
  return UNITY_END();
}
