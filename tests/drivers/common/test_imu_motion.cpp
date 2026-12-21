// BEHAVIOR: DISP-010 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "drivers/common/imu_motion.h"

#include <initializer_list>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

// Raw counts at an assumed 4096 LSB/g (the code does not depend on the scale;
// these tests run the same shapes at two scales to prove that).
constexpr int32_t kOneG = 4096;

static void test_the_first_sample_is_only_a_baseline(void) {
  ImuMotionDetector detector;
  TEST_ASSERT_FALSE(detector.update(0, 0, kOneG));
}

static void test_a_resting_board_with_sensor_noise_reports_no_motion(void) {
  ImuMotionDetector detector;
  detector.update(30, -20, kOneG);
  const int32_t noise[][3] = {{35, -18, kOneG + 12},
                              {28, -25, kOneG - 9},
                              {33, -21, kOneG + 4},
                              {26, -19, kOneG - 15},
                              {31, -22, kOneG + 8}};
  for (const auto &s : noise) {
    TEST_ASSERT_FALSE_MESSAGE(detector.update(s[0], s[1], s[2]), "noise counted as motion");
  }
}

static void test_picking_the_board_up_reports_motion(void) {
  ImuMotionDetector detector;
  detector.update(0, 0, kOneG);
  // Lifted and tilted: a few tenths of a g on two axes.
  TEST_ASSERT_TRUE(detector.update(900, 600, kOneG - 400));
}

static void test_a_knock_reports_motion(void) {
  ImuMotionDetector detector;
  detector.update(0, 0, kOneG);
  TEST_ASSERT_TRUE(detector.update(0, 0, kOneG + 2 * kOneG / 5));  // +0.4 g on Z
}

static void test_rotating_the_board_ninety_degrees_reports_motion(void) {
  ImuMotionDetector detector;
  detector.update(kOneG, 0, 0);                    // gravity along X
  TEST_ASSERT_TRUE(detector.update(0, kOneG, 0));  // now along Y
}

static void test_only_the_change_counts_not_the_orientation(void) {
  // A board held steady in any orientation is not "moving".
  ImuMotionDetector detector;
  detector.update(kOneG, 0, 0);
  TEST_ASSERT_FALSE(detector.update(kOneG + 5, -3, 4));
  TEST_ASSERT_FALSE(detector.update(kOneG - 4, 6, -2));
}

static void test_threshold_is_scale_free(void) {
  // Same physical motion at 16x the counts per g (a different sensor range).
  for (int32_t scale : {1, 16}) {
    ImuMotionDetector detector;
    detector.update(0, 0, 1000 * scale);
    TEST_ASSERT_FALSE(detector.update(20 * scale, 10 * scale, 1000 * scale + 15 * scale));
    TEST_ASSERT_TRUE(detector.update(400 * scale, 300 * scale, 800 * scale));
  }
}

static void test_motion_threshold_is_between_noise_and_a_deliberate_move(void) {
  // About 0.12-0.2 g in effect: report ~0.5 g, ignore ~0.03 g.
  ImuMotionDetector detector;
  detector.update(0, 0, kOneG);
  TEST_ASSERT_FALSE(detector.update(0, 0, kOneG + kOneG / 32));
  detector.reset();
  detector.update(0, 0, kOneG);
  TEST_ASSERT_TRUE(detector.update(0, 0, kOneG + kOneG / 2));
}

static void test_reset_forgets_the_baseline(void) {
  ImuMotionDetector detector;
  detector.update(0, 0, kOneG);
  detector.reset();
  // A wildly different sample right after a reset (e.g. after a sensor
  // error) is a new baseline, not motion against the stale one.
  TEST_ASSERT_FALSE(detector.update(kOneG, kOneG, 0));
}

static void test_an_all_zero_sample_does_not_divide_by_zero(void) {
  ImuMotionDetector detector;
  detector.update(0, 0, 0);
  TEST_ASSERT_FALSE(detector.update(0, 0, 0));
  TEST_ASSERT_TRUE(detector.update(1, 0, 0));
}

static void test_extreme_readings_do_not_overflow(void) {
  ImuMotionDetector detector;
  detector.update(-32768, 32767, -32768);
  TEST_ASSERT_TRUE(detector.update(32767, -32768, 32767));
}

// --- Sustained vibration, carry, bumps: the detector at the board's real cadence ----------------
// The board reads the accelerometer every 200 ms (5 Hz).

constexpr int kHoldSamples = 5000 / 200;  // display_power::kMotionHoldMs in samples

// Deterministic noise in [-amp, +amp] counts.
struct Noise {
  uint32_t state = 12345;
  int32_t next(int32_t amp) {
    state = state * 1664525u + 1013904223u;
    return static_cast<int32_t>((state >> 8) % static_cast<uint32_t>(2 * amp + 1)) - amp;
  }
};

// The original rule (a 1/8 jump), kept here to show what it missed.
struct OldRule {
  bool has = false;
  int32_t px = 0, py = 0, pz = 0;
  bool update(int32_t x, int32_t y, int32_t z) {
    auto a = [](int32_t v) { return v < 0 ? -v : v; };
    bool moved = false;
    if (has) {
      moved = (a(x - px) + a(y - py) + a(z - pz)) * 8 >= a(x) + a(y) + a(z);
    }
    px = x;
    py = y;
    pz = z;
    has = true;
    return moved;
  }
};

// milli-g -> counts at 4096 counts/g
static int32_t mg(int32_t milli_g) {
  return milli_g * kOneG / 1000;
}

static void test_a_still_board_with_sensor_noise_is_never_moving_for_minutes(void) {
  // Assumed noise floor: ~3 mg RMS per axis (uniform +-5 mg), board flat and tilted.
  for (int tilt = 0; tilt < 2; ++tilt) {
    ImuMotionDetector detector;
    Noise noise;
    const int32_t bx = tilt ? mg(600) : 0, bz = tilt ? mg(800) : kOneG;
    int moving = 0;
    for (int i = 0; i < 1500; ++i) {  // 5 minutes
      moving += detector.update(bx + noise.next(mg(5)), noise.next(mg(5)), bz + noise.next(mg(5)))
                    ? 1
                    : 0;
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, moving, "sensor noise read as motion");
    TEST_ASSERT_TRUE(detector.vibration_permille() < 14);
  }
}

static void test_constant_speed_vibration_is_moving_and_the_old_rule_missed_it(void) {
  // A smooth drive: no steady acceleration, ~0.02 g RMS broadband vibration (uniform +-35 mg).
  ImuMotionDetector detector;
  OldRule old_rule;
  Noise noise;
  int old_hits = 0, moving = 0, settled = 0;
  for (int i = 0; i < 300; ++i) {
    const int32_t x = noise.next(mg(35)), y = noise.next(mg(35)), z = kOneG + noise.next(mg(35));
    const bool now_moving = detector.update(x, y, z);
    old_hits += old_rule.update(x, y, z) ? 1 : 0;
    if (i >= 20) {  // after the filter has settled
      ++settled;
      moving += now_moving ? 1 : 0;
    }
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(settled, moving,
                                "constant-speed vibration was not reported as moving");
  // The old rule saw (almost) none of it: too few samples to hold the 5 s window.
  TEST_ASSERT_TRUE_MESSAGE(old_hits * 20 < 300, "expected the old delta rule to miss this signal");
}

static void test_weak_vibration_at_the_assumed_low_end_still_moves(void) {
  // ~0.015 g RMS per axis (uniform +-25 mg): near the weakest drive assumed.
  ImuMotionDetector detector;
  Noise noise;
  int moving = 0;
  for (int i = 0; i < 300; ++i) {
    const bool m =
        detector.update(noise.next(mg(25)), noise.next(mg(25)), kOneG + noise.next(mg(25)));
    moving += (i >= 20 && m) ? 1 : 0;
  }
  TEST_ASSERT_TRUE_MESSAGE(moving >= 270, "weak vibration not detected");
}

static void test_a_slow_tilt_that_the_jump_rule_cannot_see_is_moving(void) {
  // Tilting a few degrees per second (about 10 mg per 200 ms sample), no steps, no noise.
  ImuMotionDetector detector;
  OldRule old_rule;
  int old_hits = 0, moving = 0;
  for (int i = 0; i < 60; ++i) {
    const int32_t x = i * mg(10);
    const int32_t z = kOneG - i * mg(3);
    const bool m = detector.update(x, 0, z);
    old_hits += old_rule.update(x, 0, z) ? 1 : 0;
    moving += (i >= 8 && m) ? 1 : 0;
  }
  TEST_ASSERT_EQUAL_INT(0, old_hits);
  TEST_ASSERT_EQUAL_INT(52, moving);
}

static void test_a_carried_board_is_moving_throughout(void) {
  // Walking: steps of +-0.3 g on Z plus sway on X, sampled at 5 Hz, on a tilt.
  ImuMotionDetector detector;
  Noise noise;
  int moving = 0;
  for (int i = 0; i < 100; ++i) {
    const int32_t step = noise.next(mg(300));
    const bool m = detector.update(mg(200) + noise.next(mg(150)), mg(100), kOneG + step);
    moving += (i >= 1 && m) ? 1 : 0;
  }
  TEST_ASSERT_TRUE(moving >= 98);
}

static void test_one_bump_on_a_still_board_moves_for_the_hold_then_is_still(void) {
  ImuMotionDetector detector;
  Noise noise;
  auto still = [&]() {
    return detector.update(noise.next(mg(5)), noise.next(mg(5)), kOneG + noise.next(mg(5)));
  };
  for (int i = 0; i < 100; ++i) {
    TEST_ASSERT_FALSE(still());
  }
  // The bump: one sample 1 g off, then quiet again.
  TEST_ASSERT_TRUE(detector.update(mg(300), 0, kOneG + kOneG));
  // The policy holds "moving" for kHoldSamples after this; the detector itself must be quiet
  // again soon after (the filter settles, no endless ringing).
  int last_moving = -1;
  for (int i = 0; i < 200; ++i) {
    if (still()) {
      last_moving = i;
    }
  }
  TEST_ASSERT_LESS_THAN_INT(20, last_moving);
  TEST_ASSERT_FALSE(still());
}

static void test_vibration_stopping_returns_to_still_within_hold_plus_settling(void) {
  ImuMotionDetector detector;
  Noise noise;
  for (int i = 0; i < 100; ++i) {
    detector.update(noise.next(mg(35)), noise.next(mg(35)), kOneG + noise.next(mg(35)));
  }
  int last_moving = -1;
  for (int i = 0; i < 100; ++i) {
    if (detector.update(noise.next(mg(5)), noise.next(mg(5)), kOneG + noise.next(mg(5)))) {
      last_moving = i;
    }
  }
  // The detector clears within the filter's settling (~2-3 s); the policy then holds 5 s more.
  TEST_ASSERT_TRUE_MESSAGE(last_moving >= 0 && last_moving < 25,
                           "did not return to still promptly");
  TEST_ASSERT_EQUAL_INT(25, kHoldSamples);
}

static void test_the_vibration_rule_is_scale_free(void) {
  for (int32_t scale : {1, 8}) {
    ImuMotionDetector detector;
    Noise noise;
    int moving = 0, still = 0;
    for (int i = 0; i < 100; ++i) {
      const int32_t a = mg(35) / scale;  // 1 g is 4096/scale counts here
      const int32_t x = noise.next(a), y = noise.next(a), z = kOneG / scale + noise.next(a);
      const bool m = detector.update(x, y, z);
      moving += (i >= 20 && m) ? 1 : 0;
    }
    TEST_ASSERT_GREATER_OR_EQUAL_INT(78, moving);
    ImuMotionDetector quiet;
    for (int i = 0; i < 100; ++i) {
      const int32_t a = mg(5) / scale;
      still += quiet.update(noise.next(a), noise.next(a), kOneG / scale + noise.next(a)) ? 1 : 0;
    }
    TEST_ASSERT_EQUAL_INT(0, still);
  }
}

static void test_extreme_and_alternating_samples_stay_in_range(void) {
  ImuMotionDetector detector;
  for (int i = 0; i < 1000; ++i) {
    const int32_t v = (i & 1) ? 32767 : -32768;
    detector.update(v, -v, v);
    TEST_ASSERT_TRUE(detector.vibration_permille() >= 0 && detector.vibration_permille() <= 1000);
    TEST_ASSERT_TRUE(detector.jump_permille() >= 0);
  }
  detector.reset();
  for (int i = 0; i < 100; ++i) {
    detector.update(0, 0, 0);
  }
  TEST_ASSERT_FALSE(detector.vibrating());
}

static void test_reset_clears_the_vibration_state(void) {
  ImuMotionDetector detector;
  Noise noise;
  for (int i = 0; i < 100; ++i) {
    detector.update(noise.next(mg(35)), noise.next(mg(35)), kOneG + noise.next(mg(35)));
  }
  TEST_ASSERT_TRUE(detector.vibrating());
  detector.reset();
  TEST_ASSERT_FALSE(detector.update(0, 0, kOneG));
  TEST_ASSERT_FALSE(detector.vibrating());
}

static void test_a_baseline_of_zeros_does_not_freeze_the_filter(void) {
  ImuMotionDetector detector;
  Noise noise;
  detector.update(0, 0, 0);
  int last_moving = -1;
  for (int i = 0; i < 200; ++i) {
    if (detector.update(noise.next(mg(5)), noise.next(mg(5)), kOneG + noise.next(mg(5)))) {
      last_moving = i;
    }
  }
  TEST_ASSERT_LESS_THAN_INT(100, last_moving);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_baseline_of_zeros_does_not_freeze_the_filter);
  RUN_TEST(test_a_still_board_with_sensor_noise_is_never_moving_for_minutes);
  RUN_TEST(test_constant_speed_vibration_is_moving_and_the_old_rule_missed_it);
  RUN_TEST(test_weak_vibration_at_the_assumed_low_end_still_moves);
  RUN_TEST(test_a_slow_tilt_that_the_jump_rule_cannot_see_is_moving);
  RUN_TEST(test_a_carried_board_is_moving_throughout);
  RUN_TEST(test_one_bump_on_a_still_board_moves_for_the_hold_then_is_still);
  RUN_TEST(test_vibration_stopping_returns_to_still_within_hold_plus_settling);
  RUN_TEST(test_the_vibration_rule_is_scale_free);
  RUN_TEST(test_extreme_and_alternating_samples_stay_in_range);
  RUN_TEST(test_reset_clears_the_vibration_state);
  RUN_TEST(test_the_first_sample_is_only_a_baseline);
  RUN_TEST(test_a_resting_board_with_sensor_noise_reports_no_motion);
  RUN_TEST(test_picking_the_board_up_reports_motion);
  RUN_TEST(test_a_knock_reports_motion);
  RUN_TEST(test_rotating_the_board_ninety_degrees_reports_motion);
  RUN_TEST(test_only_the_change_counts_not_the_orientation);
  RUN_TEST(test_threshold_is_scale_free);
  RUN_TEST(test_motion_threshold_is_between_noise_and_a_deliberate_move);
  RUN_TEST(test_reset_forgets_the_baseline);
  RUN_TEST(test_an_all_zero_sample_does_not_divide_by_zero);
  RUN_TEST(test_extreme_readings_do_not_overflow);
  return UNITY_END();
}
