// BEHAVIOR: DISP-011 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "drivers/common/display_pixel_shift.h"

#include <set>
#include <utility>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_it_starts_at_rest(void) {
  const PixelShiftOffset start = pixel_shift_for_step(pixel_shift_step_at(0));
  TEST_ASSERT_EQUAL_INT(0, start.dx);
  TEST_ASSERT_EQUAL_INT(0, start.dy);
}

static void test_every_offset_stays_within_the_amplitude(void) {
  for (uint32_t step = 0; step < 100; ++step) {
    const PixelShiftOffset o = pixel_shift_for_step(step);
    TEST_ASSERT_TRUE(o.dx >= -kPixelShiftAmplitudePx && o.dx <= kPixelShiftAmplitudePx);
    TEST_ASSERT_TRUE(o.dy >= -kPixelShiftAmplitudePx && o.dy <= kPixelShiftAmplitudePx);
  }
}

static void test_the_orbit_visits_distinct_positions_and_repeats(void) {
  std::set<std::pair<int, int>> seen;
  for (uint32_t step = 0; step < kPixelShiftStepCount; ++step) {
    const PixelShiftOffset o = pixel_shift_for_step(step);
    seen.insert({o.dx, o.dy});
  }
  TEST_ASSERT_EQUAL_UINT(kPixelShiftStepCount, seen.size());

  // Wraps around: the step after the last is the first again.
  const PixelShiftOffset first = pixel_shift_for_step(0);
  const PixelShiftOffset wrapped = pixel_shift_for_step(kPixelShiftStepCount);
  TEST_ASSERT_EQUAL_INT(first.dx, wrapped.dx);
  TEST_ASSERT_EQUAL_INT(first.dy, wrapped.dy);
}

static void test_consecutive_steps_move_at_most_the_amplitude(void) {
  // Each step is a small nudge, never a jump across the whole range.
  for (uint32_t step = 0; step < kPixelShiftStepCount * 2; ++step) {
    const PixelShiftOffset a = pixel_shift_for_step(step);
    const PixelShiftOffset b = pixel_shift_for_step(step + 1);
    const int moved_x = a.dx > b.dx ? a.dx - b.dx : b.dx - a.dx;
    const int moved_y = a.dy > b.dy ? a.dy - b.dy : b.dy - a.dy;
    TEST_ASSERT_TRUE(moved_x <= kPixelShiftAmplitudePx && moved_y <= kPixelShiftAmplitudePx);
  }
}

static void test_the_step_advances_only_once_per_interval(void) {
  TEST_ASSERT_EQUAL_UINT32(0, pixel_shift_step_at(0));
  TEST_ASSERT_EQUAL_UINT32(0, pixel_shift_step_at(kPixelShiftIntervalMs - 1));
  TEST_ASSERT_EQUAL_UINT32(1, pixel_shift_step_at(kPixelShiftIntervalMs));
  TEST_ASSERT_EQUAL_UINT32(2, pixel_shift_step_at(2 * kPixelShiftIntervalMs + 5));
}

static void test_the_shift_is_slow_enough_to_be_unnoticed_and_small_enough_to_be_safe(void) {
  // At least a minute between nudges, and the largest excursion is less than
  // the safe-area inset the page content already keeps from the panel edge
  // (PAGE_MANAGER_SAFE_AREA_INSET_PX, 8 at the time of writing).
  static_assert(kPixelShiftIntervalMs >= 60000, "shift too frequent to go unnoticed");
  static_assert(kPixelShiftAmplitudePx <= 3, "shift too large to stay inside the safe area");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_it_starts_at_rest);
  RUN_TEST(test_every_offset_stays_within_the_amplitude);
  RUN_TEST(test_the_orbit_visits_distinct_positions_and_repeats);
  RUN_TEST(test_consecutive_steps_move_at_most_the_amplitude);
  RUN_TEST(test_the_step_advances_only_once_per_interval);
  RUN_TEST(test_the_shift_is_slow_enough_to_be_unnoticed_and_small_enough_to_be_safe);
  return UNITY_END();
}
