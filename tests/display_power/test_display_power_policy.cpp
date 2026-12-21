// BEHAVIOR: DISP-009 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)
//
// The screen on / dim / off policy, one test per sentence of the rule. Each test
// builds the situation, then asks the policy what the screen should be doing at
// chosen moments. The helpers keep that readable: `Rig` is a policy plus a clock.

#include "display_power/display_power_policy.h"

extern "C" {
#include "unity.h"
}

using namespace display_power;
using robot_contact::RobotState;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kSecond = 1000;

struct Rig {
  Policy policy;
  uint32_t now = 0;

  explicit Rig(const Config &config = Config(), uint32_t start = 0) : policy(config), now(start) {
    policy.begin(now);
  }

  // The real board evaluates the policy every tick (every 50 ms), so a change in
  // the situation is noticed the moment it happens. These helpers do the same:
  // evaluating right after every change, and once per step while time passes.
  void robot(bool enabled, bool fms) {
    policy.set_robot_state(RobotState{true, enabled, fms});
    policy.evaluate(now);
  }
  void robot_unknown() {
    policy.set_robot_state(RobotState{});
    policy.evaluate(now);
  }

  // Advance the clock; while `moving`, report a motion sample every 200 ms (the
  // IMU poll rate), as a board that is being moved would.
  void run(uint32_t duration_ms, bool moving) {
    // Counting elapsed time (not comparing against a precomputed end time) keeps
    // this correct when `now` wraps the 32-bit counter partway through.
    for (uint32_t elapsed = 0; elapsed < duration_ms; elapsed += 200) {
      now += 200;
      if (moving) {
        policy.note_motion(now);
      }
      policy.evaluate(now);
    }
  }

  Level level() {
    return policy.evaluate(now).level;
  }
  Situation situation() {
    return policy.evaluate(now).situation;
  }
};

#define ASSERT_LEVEL(expected, rig)                                                          \
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(expected), static_cast<int>((rig).level()), \
                                #expected)

}  // namespace

// --- The numbers: the policy as it was specified -------------------------------

static void test_default_schedule_matches_the_specified_policy(void) {
  // If you retune display_power_config.h on purpose, update this test and the
  // table in display_power_policy.h together.
  TEST_ASSERT_EQUAL_UINT32(15 * kSecond,
                           kEnabledMovingDimAfterMs);  // enabled + moving: dim after 15 s
  TEST_ASSERT_EQUAL_UINT32(60 * kSecond, kEnabledFmsMovingOffAfterMs);  // + FMS: off after 60 s
  TEST_ASSERT_EQUAL_UINT32(60 * kSecond,
                           kDisabledStillDimAfterMs);  // disabled + still: dim after 60 s
  TEST_ASSERT_EQUAL_UINT32(600 * kSecond, kDisabledStillOffAfterMs);  // ... off after 600 s
  static_assert(kManagementEnabled, "display power management is expected to be on by default");
  static_assert(kAllowDim && kAllowOff, "both dim and off are expected to be allowed by default");
}

static void test_every_schedule_is_well_formed(void) {
  const Situation all[] = {Situation::kOther, Situation::kHeldOn, Situation::kEnabledFmsMoving,
                           Situation::kEnabledMoving, Situation::kDisabledStill};
  for (Situation situation : all) {
    const Rule &rule = rule_for(situation);
    TEST_ASSERT_EQUAL_INT(static_cast<int>(situation), static_cast<int>(rule.situation));
    TEST_ASSERT_NOT_NULL(rule.name);
    TEST_ASSERT_TRUE(rule.step_count <= 2);
    uint32_t previous = 0;
    for (uint8_t i = 0; i < rule.step_count; ++i) {
      TEST_ASSERT_TRUE_MESSAGE(rule.steps[i].after_ms > previous,
                               "steps must be in ascending time order");
      TEST_ASSERT_TRUE_MESSAGE(rule.steps[i].level != Level::kOn, "a step must darken the screen");
      previous = rule.steps[i].after_ms;
    }
  }
  // The two situations that must never darken the screen.
  TEST_ASSERT_EQUAL_UINT8(0, rule_for(Situation::kOther).step_count);
  TEST_ASSERT_EQUAL_UINT8(0, rule_for(Situation::kHeldOn).step_count);
}

// --- Which situation the board is in ---------------------------------------------

static void test_classification_covers_every_combination(void) {
  // held_on, known, enabled, fms, moving  ->  situation.
  struct Row {
    bool held, known, enabled, fms, moving;
    Situation expected;
  };
  const Row rows[] = {
      // held_on beats everything
      {true, true, false, false, false, Situation::kHeldOn},
      {true, true, false, false, true, Situation::kHeldOn},
      {true, true, true, true, true, Situation::kHeldOn},
      {true, true, true, false, false, Situation::kHeldOn},
      {true, false, false, false, false, Situation::kHeldOn},
      // robot enabled
      {false, true, true, true, true, Situation::kEnabledFmsMoving},
      {false, true, true, false, true, Situation::kEnabledMoving},
      {false, true, true, true, false, Situation::kOther},  // enabled, sitting still: on
      {false, true, true, false, false, Situation::kOther},
      // robot disabled
      {false, true, false, false, false, Situation::kDisabledStill},
      {false, true, false, true, false,
       Situation::kDisabledStill},                           // pre-match on the field, still
      {false, true, false, false, true, Situation::kOther},  // disabled but being moved: on
      {false, true, false, true, true, Situation::kOther},
      // robot not known: no rule applies, whatever else is true
      {false, false, false, false, false, Situation::kOther},
      {false, false, false, false, true, Situation::kOther},
      {false, false, true, true, true, Situation::kOther},  // even a stale "enabled" flag
  };
  for (const Row &row : rows) {
    TEST_ASSERT_EQUAL_INT(
        static_cast<int>(row.expected),
        static_cast<int>(classify(row.held, row.known, row.enabled, row.fms, row.moving)));
  }
}

// --- Robot ENABLED and the board is MOVING: dim after 15 s ---------------------------

static void test_enabled_and_moving_dims_after_15_seconds_and_never_turns_off(void) {
  Rig rig;
  rig.robot(true, false);
  rig.run(1 * kSecond, true);
  ASSERT_LEVEL(Level::kOn, rig);
  rig.run(13 * kSecond, true);  // 14 s in
  ASSERT_LEVEL(Level::kOn, rig);
  rig.run(2 * kSecond, true);  // 16 s in
  ASSERT_LEVEL(Level::kDim, rig);
  // Not attached to the FMS, so it never goes further than dim.
  rig.run(3600 * kSecond, true);
  ASSERT_LEVEL(Level::kDim, rig);
}

// --- Enabled + FMS + moving: dim after 15 s, then OFF -----------------------------------

static void test_enabled_fms_and_moving_dims_then_turns_off(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(10 * kSecond, true);
  ASSERT_LEVEL(Level::kOn, rig);
  rig.run(6 * kSecond, true);  // 16 s
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(40 * kSecond, true);  // 56 s
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(6 * kSecond, true);  // 62 s
  ASSERT_LEVEL(Level::kOff, rig);
  rig.run(3600 * kSecond, true);
  ASSERT_LEVEL(Level::kOff, rig);
}

// --- Robot DISABLED and the board is STILL: dim after 60 s, off after 600 s ------------------

static void test_disabled_and_still_dims_after_60_seconds_then_turns_off_after_600(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(59 * kSecond, false);
  ASSERT_LEVEL(Level::kOn, rig);
  rig.run(2 * kSecond, false);  // 61 s
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(500 * kSecond, false);  // 561 s
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(40 * kSecond, false);  // 601 s
  ASSERT_LEVEL(Level::kOff, rig);
}

static void test_disabled_with_the_fms_attached_still_follows_the_disabled_schedule(void) {
  Rig rig;
  rig.robot(false, true);  // pre-match, parked on the field
  rig.run(61 * kSecond, false);
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(540 * kSecond, false);
  ASSERT_LEVEL(Level::kOff, rig);
}

// --- Everything else stays on -------------------------------------------------------------

static void test_enabled_but_sitting_still_stays_on(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(4 * 3600 * kSecond, false);
  ASSERT_LEVEL(Level::kOn, rig);
  rig.robot(true, false);
  rig.run(4 * 3600 * kSecond, false);
  ASSERT_LEVEL(Level::kOn, rig);
}

static void test_disabled_but_being_moved_stays_on(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(4 * 3600 * kSecond, true);  // carried around the pit all day
  ASSERT_LEVEL(Level::kOn, rig);
}

// --- Motion: what "moving" means -------------------------------------------------------------

static void test_a_pause_shorter_than_the_motion_hold_still_counts_as_moving(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(20 * kSecond, true);
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(3 * kSecond, false);  // stop-and-go: still inside the 5 s hold
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(1 * kSecond, true);
  rig.run(3 * kSecond, false);
  ASSERT_LEVEL(Level::kDim, rig);
}

static void test_stopping_for_longer_than_the_hold_brings_the_screen_back_on(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(70 * kSecond, true);
  ASSERT_LEVEL(Level::kOff, rig);
  rig.run(7 * kSecond, false);  // robot stopped, enabled + FMS but still: "other"
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Situation::kOther), static_cast<int>(rig.situation()));
  ASSERT_LEVEL(Level::kOn, rig);
}

static void test_no_motion_ever_reported_means_still(void) {
  Rig rig;
  rig.robot(false, false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Situation::kDisabledStill),
                        static_cast<int>(rig.situation()));
}

// --- Activity wakes the screen and restarts the clock ----------------------------------------------

static void test_a_touch_wakes_a_dimmed_screen_at_once_and_restarts_the_clock(void) {
  Rig rig;
  rig.robot(true, false);
  rig.run(20 * kSecond, true);
  ASSERT_LEVEL(Level::kDim, rig);

  rig.policy.note_activity(rig.now);
  ASSERT_LEVEL(Level::kOn, rig);  // same instant: no delay
  rig.run(14 * kSecond, true);
  ASSERT_LEVEL(Level::kOn, rig);
  rig.run(2 * kSecond, true);
  ASSERT_LEVEL(Level::kDim, rig);  // 15 s after the touch, not after boot
}

static void test_a_touch_wakes_a_screen_that_is_off(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(90 * kSecond, true);
  ASSERT_LEVEL(Level::kOff, rig);
  rig.policy.note_activity(rig.now);
  ASSERT_LEVEL(Level::kOn, rig);
}

static void test_regular_activity_keeps_the_screen_on_indefinitely(void) {
  Rig rig;
  rig.robot(true, true);
  for (int i = 0; i < 200;
       ++i) {  // a touch every 10 s for ~33 minutes, robot moving the whole time
    rig.run(10 * kSecond, true);
    rig.policy.note_activity(rig.now);
    ASSERT_LEVEL(Level::kOn, rig);
  }
}

static void test_activity_while_disabled_restarts_the_long_countdown_too(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(590 * kSecond, false);
  ASSERT_LEVEL(Level::kDim, rig);
  rig.policy.note_activity(rig.now);  // a page change, a swipe, a tap
  rig.run(580 * kSecond, false);
  ASSERT_LEVEL(Level::kDim, rig);  // 10 s short of OFF measured from the touch
  rig.run(25 * kSecond, false);
  ASSERT_LEVEL(Level::kOff, rig);
}

// --- Situation changes restart the clock --------------------------------------------------------------

static void test_the_robot_enabling_brings_a_dimmed_screen_back_on(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(120 * kSecond, false);
  ASSERT_LEVEL(Level::kDim, rig);
  rig.robot(true, true);  // match starts, robot not yet moving
  ASSERT_LEVEL(Level::kOn, rig);
}

static void test_the_match_ending_brings_an_off_screen_back_on(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(90 * kSecond, true);
  ASSERT_LEVEL(Level::kOff, rig);
  rig.robot(false, true);  // disabled, but the robot is still being driven/moved
  ASSERT_LEVEL(Level::kOn, rig);
}

static void test_the_clock_for_a_new_situation_starts_when_it_begins(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(300 * kSecond, false);  // long time disabled and still
  rig.robot(true, false);
  rig.run(1 * kSecond, true);     // now enabled + moving
  ASSERT_LEVEL(Level::kOn, rig);  // not inherited from the disabled clock
  rig.run(15 * kSecond, true);
  ASSERT_LEVEL(Level::kDim, rig);
}

static void test_motion_while_disabled_interrupts_the_off_countdown(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(590 * kSecond, false);  // 10 s from turning off
  rig.run(1 * kSecond, true);     // someone picks it up
  ASSERT_LEVEL(Level::kOn, rig);
  rig.run(10 * kSecond, false);  // sets it down; hold expires; countdown restarts
  rig.run(580 * kSecond, false);
  ASSERT_LEVEL(Level::kDim, rig);  // not off: a fresh 600 s are needed
}

// --- Unknown robot, held-on page -----------------------------------------------------------------------

static void test_an_unknown_robot_keeps_the_screen_on(void) {
  // No NT4 connection (a board on a bench reading its diagnostics page) is not a disabled robot:
  // the screen must never dim or turn off, however long nobody touches it.
  Rig rig;
  rig.robot_unknown();
  rig.run(700 * kSecond, false);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Situation::kOther), static_cast<int>(rig.situation()));
  ASSERT_LEVEL(Level::kOn, rig);
  // Even a stale "enabled" flag is ignored while the state is unknown.
  Rig stale;
  stale.policy.set_robot_state(RobotState{false, true, true});
  stale.run(700 * kSecond, true);  // moving
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Situation::kOther), static_cast<int>(stale.situation()));
  ASSERT_LEVEL(Level::kOn, stale);
}

static void test_a_robot_that_becomes_known_starts_its_schedule_from_then(void) {
  Rig rig;
  rig.robot_unknown();
  rig.run(500 * kSecond, false);  // a long time with nothing known: still on
  ASSERT_LEVEL(Level::kOn, rig);
  rig.robot(false, false);  // the robot connects, disabled
  rig.run(59 * kSecond, false);
  ASSERT_LEVEL(Level::kOn, rig);  // the 60 s clock starts now, not 500 s ago
  rig.run(2 * kSecond, false);
  ASSERT_LEVEL(Level::kDim, rig);
}

static void test_a_held_page_never_darkens_even_in_a_match(void) {
  Rig rig;
  rig.robot(true, true);
  rig.policy.set_held_on(true);  // a camera view
  rig.policy.evaluate(rig.now);
  rig.run(600 * kSecond, true);
  ASSERT_LEVEL(Level::kOn, rig);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Situation::kHeldOn), static_cast<int>(rig.situation()));

  // Leaving the held page starts the clock then, not at boot.
  rig.policy.set_held_on(false);
  ASSERT_LEVEL(Level::kOn, rig);
  rig.run(16 * kSecond, true);
  ASSERT_LEVEL(Level::kDim, rig);
}

// --- The switches ------------------------------------------------------------------------------------------

static void test_management_disabled_is_always_on(void) {
  Config config;
  config.enabled = false;
  Rig rig(config);
  rig.robot(true, true);
  rig.run(3600 * kSecond, true);
  ASSERT_LEVEL(Level::kOn, rig);
  rig.robot(false, false);
  rig.run(3600 * kSecond, false);
  ASSERT_LEVEL(Level::kOn, rig);
}

static void test_turning_off_levels_clamps_them_individually(void) {
  {
    Config config;
    config.allow_off = false;  // never off: the longest-dark case stays dim
    Rig rig(config);
    rig.robot(true, true);
    rig.run(3600 * kSecond, true);
    ASSERT_LEVEL(Level::kDim, rig);
  }
  {
    Config config;
    config.allow_dim = false;  // never dim: enabled+moving stays on; off still applies later
    Rig rig(config);
    rig.robot(true, false);
    rig.run(3600 * kSecond, true);
    ASSERT_LEVEL(Level::kOn, rig);

    Rig match(config);
    match.robot(true, true);
    match.run(30 * kSecond, true);
    ASSERT_LEVEL(Level::kOn, match);  // would have been dim
    match.run(40 * kSecond, true);
    ASSERT_LEVEL(Level::kOff, match);
  }
  {
    Config config;
    config.allow_dim = false;
    config.allow_off = false;
    Rig rig(config);
    rig.robot(false, false);
    rig.run(3600 * kSecond, false);
    ASSERT_LEVEL(Level::kOn, rig);
  }
}

static void test_the_motion_hold_is_configurable(void) {
  Config config;
  config.motion_hold_ms = 1000;
  Rig rig(config);
  rig.robot(true, false);
  rig.run(20 * kSecond, true);
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(2 * kSecond, false);  // longer than the 1 s hold
  ASSERT_LEVEL(Level::kOn, rig);
}

// --- Time arithmetic ----------------------------------------------------------------------------------------

static void test_everything_works_across_the_millisecond_counter_wrapping(void) {
  Rig rig(Config(), 0xFFFFFFFFu - 30 * kSecond);  // wraps 30 s in
  rig.robot(true, true);
  rig.run(10 * kSecond, true);
  ASSERT_LEVEL(Level::kOn, rig);
  rig.run(10 * kSecond, true);  // 20 s: past the 15 s dim, before the counter wraps
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(20 * kSecond, true);  // 40 s: now past the wrap
  ASSERT_LEVEL(Level::kDim, rig);
  rig.run(30 * kSecond, true);  // 70 s
  ASSERT_LEVEL(Level::kOff, rig);
}

static void test_the_decision_reports_how_long_the_situation_has_lasted(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(100 * kSecond, false);
  const Decision decision = rig.policy.evaluate(rig.now);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Situation::kDisabledStill),
                        static_cast<int>(decision.situation));
  TEST_ASSERT_UINT32_WITHIN(400, 100 * kSecond, decision.in_situation_ms);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_default_schedule_matches_the_specified_policy);
  RUN_TEST(test_every_schedule_is_well_formed);
  RUN_TEST(test_classification_covers_every_combination);
  RUN_TEST(test_enabled_and_moving_dims_after_15_seconds_and_never_turns_off);
  RUN_TEST(test_enabled_fms_and_moving_dims_then_turns_off);
  RUN_TEST(test_disabled_and_still_dims_after_60_seconds_then_turns_off_after_600);
  RUN_TEST(test_disabled_with_the_fms_attached_still_follows_the_disabled_schedule);
  RUN_TEST(test_enabled_but_sitting_still_stays_on);
  RUN_TEST(test_disabled_but_being_moved_stays_on);
  RUN_TEST(test_a_pause_shorter_than_the_motion_hold_still_counts_as_moving);
  RUN_TEST(test_stopping_for_longer_than_the_hold_brings_the_screen_back_on);
  RUN_TEST(test_no_motion_ever_reported_means_still);
  RUN_TEST(test_a_touch_wakes_a_dimmed_screen_at_once_and_restarts_the_clock);
  RUN_TEST(test_a_touch_wakes_a_screen_that_is_off);
  RUN_TEST(test_regular_activity_keeps_the_screen_on_indefinitely);
  RUN_TEST(test_activity_while_disabled_restarts_the_long_countdown_too);
  RUN_TEST(test_the_robot_enabling_brings_a_dimmed_screen_back_on);
  RUN_TEST(test_the_match_ending_brings_an_off_screen_back_on);
  RUN_TEST(test_the_clock_for_a_new_situation_starts_when_it_begins);
  RUN_TEST(test_motion_while_disabled_interrupts_the_off_countdown);
  RUN_TEST(test_an_unknown_robot_keeps_the_screen_on);
  RUN_TEST(test_a_robot_that_becomes_known_starts_its_schedule_from_then);
  RUN_TEST(test_a_held_page_never_darkens_even_in_a_match);
  RUN_TEST(test_management_disabled_is_always_on);
  RUN_TEST(test_turning_off_levels_clamps_them_individually);
  RUN_TEST(test_the_motion_hold_is_configurable);
  RUN_TEST(test_everything_works_across_the_millisecond_counter_wrapping);
  RUN_TEST(test_the_decision_reports_how_long_the_situation_has_lasted);
  return UNITY_END();
}
