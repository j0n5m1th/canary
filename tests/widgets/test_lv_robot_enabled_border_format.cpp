// BEHAVIOR: DISP-024 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "lv_robot_enabled_border_format.h"

extern "C" {
#include "unity.h"
}

using namespace lv_robot_enabled_border;

void setUp() {}
void tearDown() {}

static void test_corner_radius_follows_the_bezel_clearance(void) {
  TEST_ASSERT_EQUAL_INT32(28, corner_radius_for_bezel(8));
  TEST_ASSERT_EQUAL_INT32(0, corner_radius_for_bezel(0));
}

static void test_it_starts_at_its_dimmest(void) {
  TEST_ASSERT_EQUAL_UINT8(kMinOpacity, opacity_at(0));
}

static void test_it_peaks_at_half_a_period(void) {
  const uint8_t peak = opacity_at(kPeriodMs / 2);
  TEST_ASSERT_TRUE(peak >= kMaxOpacity - kOpacityStep);
  TEST_ASSERT_TRUE(peak <= kMaxOpacity);
}

static void test_it_never_goes_fully_dark_or_past_full(void) {
  for (uint32_t t = 0; t < 3 * kPeriodMs; ++t) {
    const uint8_t opacity = opacity_at(t);
    TEST_ASSERT_TRUE_MESSAGE(opacity >= kMinOpacity, "the border must always be visible");
    TEST_ASSERT_TRUE(opacity <= kMaxOpacity);
  }
}

static void test_it_pulses_up_then_down_and_repeats(void) {
  uint8_t previous = opacity_at(0);
  for (uint32_t t = 1; t <= kPeriodMs / 2; ++t) {
    const uint8_t now = opacity_at(t);
    TEST_ASSERT_TRUE_MESSAGE(now >= previous, "the first half of a pulse only brightens");
    previous = now;
  }
  for (uint32_t t = kPeriodMs / 2 + 1; t <= kPeriodMs; ++t) {
    const uint8_t now = opacity_at(t);
    TEST_ASSERT_TRUE_MESSAGE(now <= previous, "the second half of a pulse only dims");
    previous = now;
  }
  TEST_ASSERT_EQUAL_UINT8(opacity_at(123), opacity_at(123 + kPeriodMs));
}

static void test_it_is_stepped_to_bound_redraws(void) {
  uint8_t last = opacity_at(0);
  int changes = 0;
  for (uint32_t t = 1; t < kPeriodMs; ++t) {
    const uint8_t now = opacity_at(t);
    if (now != last) {
      ++changes;
      last = now;
    }
  }
  // About 2 * (255 - 48) / 8 changes in one pulse, not one per millisecond.
  TEST_ASSERT_TRUE(changes <= 60);
  TEST_ASSERT_TRUE(changes >= 20);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_corner_radius_follows_the_bezel_clearance);
  RUN_TEST(test_it_starts_at_its_dimmest);
  RUN_TEST(test_it_peaks_at_half_a_period);
  RUN_TEST(test_it_never_goes_fully_dark_or_past_full);
  RUN_TEST(test_it_pulses_up_then_down_and_repeats);
  RUN_TEST(test_it_is_stepped_to_bound_redraws);
  return UNITY_END();
}
