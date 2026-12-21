// BEHAVIOR: PAGE-015 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "pages/page_transition.h"

extern "C" {
#include "unity.h"
}

using namespace page_transition;

void setUp() {}
void tearDown() {}

static void test_a_swipe_left_brings_the_new_page_in_from_the_right(void) {
  const Offset start = start_offset(Direction::kLeft);
  TEST_ASSERT_TRUE(start.dx > 0);  // starts right of rest...
  TEST_ASSERT_EQUAL_INT32(0, start.dy);
  const Offset mid = offset_at(Direction::kLeft, kDurationMs / 2);
  TEST_ASSERT_TRUE(mid.dx > 0 && mid.dx < start.dx);  // ...and moves left toward it
}

static void test_a_swipe_right_brings_the_new_page_in_from_the_left(void) {
  const Offset start = start_offset(Direction::kRight);
  TEST_ASSERT_TRUE(start.dx < 0);
  TEST_ASSERT_EQUAL_INT32(0, start.dy);
  const Offset mid = offset_at(Direction::kRight, kDurationMs / 2);
  TEST_ASSERT_TRUE(mid.dx < 0 && mid.dx > start.dx);
}

static void test_vertical_swipes_enter_from_the_side_they_are_heading_toward(void) {
  TEST_ASSERT_TRUE(start_offset(Direction::kUp).dy > 0);    // swipe up: enters from below
  TEST_ASSERT_TRUE(start_offset(Direction::kDown).dy < 0);  // swipe down: enters from above
  TEST_ASSERT_EQUAL_INT32(0, start_offset(Direction::kUp).dx);
  TEST_ASSERT_EQUAL_INT32(0, start_offset(Direction::kDown).dx);
}

static void test_left_and_right_are_exact_mirrors_at_every_instant(void) {
  for (uint32_t t = 0; t <= kDurationMs + 50; ++t) {
    const Offset left = offset_at(Direction::kLeft, t);
    const Offset right = offset_at(Direction::kRight, t);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(-left.dx, right.dx, "left and right are not mirror images");
    TEST_ASSERT_EQUAL_INT32(0, left.dy);
    TEST_ASSERT_EQUAL_INT32(0, right.dy);
  }
}

static void test_up_and_down_are_exact_mirrors_at_every_instant(void) {
  for (uint32_t t = 0; t <= kDurationMs + 50; ++t) {
    const Offset up = offset_at(Direction::kUp, t);
    const Offset down = offset_at(Direction::kDown, t);
    TEST_ASSERT_EQUAL_INT32_MESSAGE(-up.dy, down.dy, "up and down are not mirror images");
    TEST_ASSERT_EQUAL_INT32(0, up.dx);
    TEST_ASSERT_EQUAL_INT32(0, down.dx);
  }
}

static void test_it_starts_at_the_full_distance_and_ends_exactly_at_rest(void) {
  const Direction all[] = {Direction::kLeft, Direction::kRight, Direction::kUp, Direction::kDown};
  for (Direction d : all) {
    const Offset start = offset_at(d, 0);
    const Offset want = start_offset(d);
    TEST_ASSERT_EQUAL_INT32(want.dx, start.dx);
    TEST_ASSERT_EQUAL_INT32(want.dy, start.dy);
    const Offset end = offset_at(d, kDurationMs);
    TEST_ASSERT_EQUAL_INT32(0, end.dx);
    TEST_ASSERT_EQUAL_INT32(0, end.dy);
    const Offset later = offset_at(d, kDurationMs + 100000);
    TEST_ASSERT_EQUAL_INT32(0, later.dx);
    TEST_ASSERT_EQUAL_INT32(0, later.dy);
  }
}

static void test_the_slide_only_ever_closes_in_and_never_overshoots(void) {
  const Direction all[] = {Direction::kLeft, Direction::kRight, Direction::kUp, Direction::kDown};
  for (Direction d : all) {
    const Offset start = start_offset(d);
    int32_t previous = 1 << 20;
    for (uint32_t t = 0; t <= kDurationMs + 20; ++t) {
      const Offset now = offset_at(d, t);
      const int32_t distance_left =
          (now.dx < 0 ? -now.dx : now.dx) + (now.dy < 0 ? -now.dy : now.dy);
      TEST_ASSERT_TRUE_MESSAGE(distance_left <= previous, "the page moved away from rest");
      previous = distance_left;
      // Never crosses to the far side of rest (no bounce).
      TEST_ASSERT_TRUE_MESSAGE(now.dx * start.dx >= 0 && now.dy * start.dy >= 0, "overshot rest");
    }
  }
}

static void test_it_eases_out_quick_at_first_then_settling(void) {
  // An ease-out covers more distance early than late: the first quarter of the
  // time covers more than the last quarter.
  const int32_t first_quarter = progress_permille(kDurationMs / 4) - progress_permille(0);
  const int32_t last_quarter =
      progress_permille(kDurationMs) - progress_permille(kDurationMs * 3 / 4);
  TEST_ASSERT_TRUE(first_quarter > 2 * last_quarter);
  TEST_ASSERT_EQUAL_INT32(0, progress_permille(0));
  TEST_ASSERT_EQUAL_INT32(1000, progress_permille(kDurationMs));
}

static void test_no_direction_means_no_movement(void) {
  const Offset start = start_offset(Direction::kNone);
  TEST_ASSERT_EQUAL_INT32(0, start.dx);
  TEST_ASSERT_EQUAL_INT32(0, start.dy);
  for (uint32_t t = 0; t <= kDurationMs; t += 10) {
    TEST_ASSERT_EQUAL_INT32(0, offset_at(Direction::kNone, t).dx);
    TEST_ASSERT_EQUAL_INT32(0, offset_at(Direction::kNone, t).dy);
  }
}

static void test_the_animation_is_short_and_the_distances_modest(void) {
  static_assert(kDurationMs >= 120 && kDurationMs <= 350,
                "a swipe animation should feel instant but visible");
  static_assert(kHorizontalDistancePx >= 32 && kHorizontalDistancePx <= 120,
                "slide distance out of range");
  static_assert(kVerticalDistancePx >= 20 && kVerticalDistancePx <= kHorizontalDistancePx,
                "vertical slide should not exceed the horizontal one");
  static_assert(kHintValidMs >= 100 && kHintValidMs <= 1000, "swipe hint window out of range");
}

static void test_the_animation_is_on_by_default(void) {
  static_assert(kEnabled, "page transitions are expected to be on by default");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_swipe_left_brings_the_new_page_in_from_the_right);
  RUN_TEST(test_a_swipe_right_brings_the_new_page_in_from_the_left);
  RUN_TEST(test_vertical_swipes_enter_from_the_side_they_are_heading_toward);
  RUN_TEST(test_left_and_right_are_exact_mirrors_at_every_instant);
  RUN_TEST(test_up_and_down_are_exact_mirrors_at_every_instant);
  RUN_TEST(test_it_starts_at_the_full_distance_and_ends_exactly_at_rest);
  RUN_TEST(test_the_slide_only_ever_closes_in_and_never_overshoots);
  RUN_TEST(test_it_eases_out_quick_at_first_then_settling);
  RUN_TEST(test_no_direction_means_no_movement);
  RUN_TEST(test_the_animation_is_short_and_the_distances_modest);
  RUN_TEST(test_the_animation_is_on_by_default);
  return UNITY_END();
}
