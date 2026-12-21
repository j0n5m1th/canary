// BoardDisplayPower driven end to end with a fake panel: sensors and robot state
// in, panel commands out. Covers the how (ramp, panel off and on, retries, the
// dark-touch rule); the when is display_power::Policy's, tested separately.
//
// BEHAVIOR: DISP-013 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "board/board_display_power.h"

#include <string>
#include <vector>

extern "C" {
#include "unity.h"
}

using namespace display_power;
using robot_contact::RobotState;

void setUp() {}
void tearDown() {}

namespace {

constexpr uint32_t kSecond = 1000;
constexpr uint32_t kTickMs = 50;  // the board's brightness poll interval
constexpr int32_t kOneG = 4096;

struct Command {
  uint32_t at_ms;
  uint8_t percent;
  bool panel_on;
};

struct FakePanel {
  std::vector<Command> sent;
  uint32_t now = 0;
  bool busy = false;
  int attempts = 0;
  std::vector<std::string> log;
  std::vector<std::string>
      imu_trace;  // the periodic [imu] tuning lines, kept apart from the level log
};

FakePanel *g_panel = nullptr;

bool fake_set_output(void *context, uint8_t percent, bool panel_on) {
  auto *panel = static_cast<FakePanel *>(context);
  ++panel->attempts;
  if (panel->busy) {
    return false;
  }
  panel->sent.push_back({panel->now, percent, panel_on});
  return true;
}

void fake_log(const char *line) {
  if (std::string(line).rfind("[imu]", 0) == 0) {
    g_panel->imu_trace.push_back(line);
  } else {
    g_panel->log.push_back(line);
  }
}

// A board plus a clock that ticks the way the firmware does.
struct Rig {
  FakePanel panel;
  BoardDisplayPower power;
  uint32_t sample_clock = 0;
  bool swing_positive = false;

  explicit Rig(const Config &config = Config(), uint32_t start = 0)
      : power(fake_set_output, &panel, fake_log, config) {
    g_panel = &panel;
    panel.now = start;
    power.begin(start);
  }

  void robot(bool enabled, bool fms) {
    power.set_robot_state(RobotState{true, enabled, fms});
    power.tick(panel.now);
  }

  // Time passes in 50 ms ticks. While `moving`, an accelerometer sample showing
  // real movement arrives every 200 ms (the IMU poll rate).
  void run(uint32_t duration_ms, bool moving = false) {
    for (uint32_t elapsed = 0; elapsed < duration_ms; elapsed += kTickMs) {
      panel.now += kTickMs;
      // A sample every 200 ms, counted on its own clock so it runs the same
      // wherever `now` starts (including just before the counter wraps).
      sample_clock += kTickMs;
      if (sample_clock >= 200) {
        sample_clock -= 200;
        swing_positive = !swing_positive;
        if (moving) {
          power.note_accel(swing_positive ? 1400 : -1400, 0, kOneG, panel.now);
        } else {
          power.note_accel(10, -5, kOneG + 3, panel.now);  // a still board's noise
        }
      }
      power.tick(panel.now);
    }
  }

  const Command &last() const {
    return panel.sent.back();
  }
};

}  // namespace

static void test_nothing_is_sent_while_the_screen_should_be_on(void) {
  Rig rig;
  rig.robot(true, true);  // enabled and in a match, but sitting still
  rig.run(600 * kSecond, false);
  TEST_ASSERT_EQUAL_UINT(0, rig.panel.sent.size());
  TEST_ASSERT_EQUAL_UINT8(100, rig.power.applied_percent());
  TEST_ASSERT_TRUE(rig.power.panel_on());
}

static void test_dimming_is_a_ramp_in_small_steps_ending_at_the_dim_level(void) {
  Rig rig;
  rig.robot(true, false);
  rig.run(30 * kSecond, true);

  TEST_ASSERT_TRUE(rig.panel.sent.size() >= 10);
  uint8_t previous = 100;
  for (const Command &c : rig.panel.sent) {
    TEST_ASSERT_TRUE_MESSAGE(c.percent < previous, "the ramp must only go down");
    TEST_ASSERT_TRUE_MESSAGE(previous - c.percent <= kRampStepPercent,
                             "step larger than the ramp step");
    TEST_ASSERT_TRUE_MESSAGE(c.panel_on, "the panel stays on while merely dimmed");
    previous = c.percent;
  }
  TEST_ASSERT_EQUAL_UINT8(kDimPercent, rig.last().percent);
  // Steps are spaced by the ramp interval, so the whole ramp is well under a second.
  const uint32_t ramp_ms = rig.panel.sent.back().at_ms - rig.panel.sent.front().at_ms;
  TEST_ASSERT_TRUE(ramp_ms >= (rig.panel.sent.size() - 1) * kRampStepIntervalMs);
  TEST_ASSERT_TRUE(ramp_ms <= 1000);

  // It starts at the schedule's 15 s mark, counted from when the board began to
  // move: the first accelerometer sample is only a baseline, so "moving" starts
  // with the second one (a few hundred ms in).
  TEST_ASSERT_TRUE(rig.panel.sent.front().at_ms >= 15 * kSecond);
  TEST_ASSERT_TRUE(rig.panel.sent.front().at_ms <= 15 * kSecond + 1000);
}

static void test_turning_off_ramps_down_then_switches_the_panel_off_at_zero(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(120 * kSecond, true);

  TEST_ASSERT_EQUAL_UINT8(0, rig.last().percent);
  TEST_ASSERT_FALSE(rig.last().panel_on);
  TEST_ASSERT_FALSE(rig.power.panel_on());
  // The panel is switched off only at the very end, never while still lit.
  for (size_t i = 0; i + 1 < rig.panel.sent.size(); ++i) {
    TEST_ASSERT_TRUE(rig.panel.sent[i].panel_on);
    TEST_ASSERT_TRUE(rig.panel.sent[i].percent > 0);
  }
  // It passed through the dim level on the way (dim at 15 s, off at 60 s).
  bool saw_dim = false;
  for (const Command &c : rig.panel.sent) {
    saw_dim = saw_dim || c.percent == kDimPercent;
  }
  TEST_ASSERT_TRUE(saw_dim);
  TEST_ASSERT_TRUE(rig.last().at_ms >= 60 * kSecond);
}

static void test_a_settled_screen_sends_nothing_further(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(120 * kSecond, true);
  const size_t settled = rig.panel.sent.size();
  rig.run(3600 * kSecond, true);
  TEST_ASSERT_EQUAL_UINT(settled, rig.panel.sent.size());
}

static void test_a_touch_wakes_an_off_screen_in_one_instant_command(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(120 * kSecond, true);
  TEST_ASSERT_FALSE(rig.power.panel_on());
  const size_t before = rig.panel.sent.size();

  rig.panel.now += kTickMs;
  rig.power.note_touch(true, rig.panel.now);
  rig.power.tick(rig.panel.now);

  TEST_ASSERT_EQUAL_UINT(before + 1, rig.panel.sent.size());  // no ramp up
  TEST_ASSERT_EQUAL_UINT8(100, rig.last().percent);
  TEST_ASSERT_TRUE(rig.last().panel_on);  // powered on and bright in the same command
}

static void test_a_touch_wakes_a_dimmed_screen_instantly(void) {
  Rig rig;
  rig.robot(true, false);
  rig.run(30 * kSecond, true);
  TEST_ASSERT_EQUAL_UINT8(kDimPercent, rig.power.applied_percent());
  rig.panel.now += kTickMs;
  rig.power.note_activity(rig.panel.now);
  rig.power.tick(rig.panel.now);
  TEST_ASSERT_EQUAL_UINT8(100, rig.power.applied_percent());
}

static void test_a_touch_held_down_keeps_the_screen_on(void) {
  Rig rig;
  rig.robot(true, true);
  uint32_t t = 0;
  while (t < 120 * kSecond) {  // finger resting on the glass for two minutes, robot moving
    rig.run(kTickMs, true);
    rig.power.note_touch(true, rig.panel.now);
    t += kTickMs;
  }
  TEST_ASSERT_EQUAL_UINT(0, rig.panel.sent.size());
}

static void test_a_touch_that_began_on_a_dark_screen_is_flagged_once(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(120 * kSecond, true);
  TEST_ASSERT_FALSE(rig.power.panel_on());

  rig.panel.now += kTickMs;
  rig.power.note_touch(true, rig.panel.now);  // finger down on the dark screen
  rig.power.tick(rig.panel.now);              // wakes it
  TEST_ASSERT_TRUE(rig.power.panel_on());
  rig.run(100, true);  // the swipe continues, screen already lit
  rig.power.note_touch(true, rig.panel.now);
  rig.power.note_touch(false, rig.panel.now);  // lifted

  TEST_ASSERT_TRUE_MESSAGE(rig.power.take_dark_touch(),
                           "the wake touch should be reported as dark");
  TEST_ASSERT_FALSE_MESSAGE(rig.power.take_dark_touch(), "and only once");
}

// LVGL acts on the finger lifting BEFORE the board layer has the gesture (the touch driver completes
// both in one read), so a tappable widget asks, at click time, whether the touch in progress woke a dark
// screen. touch_began_dark() answers without consuming the flag the gesture path takes afterwards.
// BEHAVIOR: PAGE-032
static void test_the_dark_touch_flag_can_be_peeked_at_click_time_without_consuming_it(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(120 * kSecond, true);
  TEST_ASSERT_FALSE(rig.power.panel_on());
  TEST_ASSERT_FALSE_MESSAGE(rig.power.touch_began_dark(), "no touch yet");

  rig.panel.now += kTickMs;
  rig.power.note_touch(true, rig.panel.now);  // finger down on the dark screen
  TEST_ASSERT_TRUE(rig.power.touch_began_dark());
  rig.power.tick(rig.panel.now);  // the touch wakes the screen
  TEST_ASSERT_TRUE(rig.power.panel_on());
  TEST_ASSERT_TRUE_MESSAGE(rig.power.touch_began_dark(),
                           "still the dark-wake touch after the screen came on");
  rig.run(100, true);
  rig.power.note_touch(true, rig.panel.now);
  TEST_ASSERT_TRUE(rig.power.touch_began_dark());
  rig.power.note_touch(false, rig.panel.now);  // lifted: LVGL's click is decided here
  TEST_ASSERT_TRUE_MESSAGE(rig.power.touch_began_dark(), "the click must still see it");
  TEST_ASSERT_TRUE(rig.power.take_dark_touch());  // the gesture path consumes it afterwards
  TEST_ASSERT_FALSE(rig.power.touch_began_dark());

  // The next touch, on the lit screen, is not dark.
  rig.power.note_touch(true, rig.panel.now + 1000);
  TEST_ASSERT_FALSE(rig.power.touch_began_dark());
  rig.power.note_touch(false, rig.panel.now + 1100);
}

static void test_a_touch_on_a_lit_or_dimmed_screen_is_not_dark(void) {
  Rig rig;
  rig.robot(true, false);
  rig.power.note_touch(true, rig.panel.now);
  rig.power.note_touch(false, rig.panel.now);
  TEST_ASSERT_FALSE(rig.power.take_dark_touch());

  rig.run(30 * kSecond, true);  // dimmed, but visible
  TEST_ASSERT_EQUAL_UINT8(kDimPercent, rig.power.applied_percent());
  rig.power.note_touch(true, rig.panel.now);
  rig.power.note_touch(false, rig.panel.now);
  TEST_ASSERT_FALSE(rig.power.take_dark_touch());
}

static void test_the_next_touch_after_a_dark_one_is_judged_afresh(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(120 * kSecond, true);
  rig.power.note_touch(true, rig.panel.now);
  rig.power.tick(rig.panel.now + kTickMs);
  rig.power.note_touch(false, rig.panel.now);
  // Not taken: the flag is still set. A later touch on the now-lit screen must
  // not inherit it.
  rig.power.note_touch(true, rig.panel.now + 1000);
  rig.power.note_touch(false, rig.panel.now + 1100);
  TEST_ASSERT_FALSE(rig.power.take_dark_touch());
}

static void test_picking_the_board_up_wakes_a_disabled_robots_screen(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(61 * kSecond, false);
  TEST_ASSERT_EQUAL_UINT8(kDimPercent, rig.power.applied_percent());
  rig.run(1 * kSecond, true);  // lifted and carried
  TEST_ASSERT_EQUAL_UINT8(100, rig.power.applied_percent());
}

static void test_sensor_noise_from_a_resting_board_is_not_motion(void) {
  Rig rig;
  rig.robot(true, false);  // enabled, board sitting still the whole time
  rig.run(3600 * kSecond, false);
  TEST_ASSERT_EQUAL_UINT(0, rig.panel.sent.size());  // enabled + still = on
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Situation::kOther),
                        static_cast<int>(rig.power.situation()));
}

static void test_a_failed_accelerometer_read_is_not_motion(void) {
  Rig rig;
  rig.robot(true, false);
  rig.power.note_accel(0, 0, kOneG, 1000);
  rig.power.note_accel_failed();
  rig.power.note_accel(kOneG, kOneG, 0, 2000);  // a new baseline, not a jump
  rig.panel.now = 3000;
  rig.power.tick(rig.panel.now);
  // Enabled and still: had that last sample counted as motion it would be
  // "enabled + moving" here instead.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Situation::kOther),
                        static_cast<int>(rig.power.situation()));
  TEST_ASSERT_EQUAL_UINT(0, rig.panel.sent.size());
}

static void test_a_held_page_keeps_the_screen_lit(void) {
  Rig rig;
  rig.robot(true, true);
  rig.power.set_held_on(true);
  rig.run(600 * kSecond, true);
  TEST_ASSERT_EQUAL_UINT(0, rig.panel.sent.size());

  rig.power.set_held_on(false);
  rig.run(30 * kSecond, true);
  TEST_ASSERT_EQUAL_UINT8(kDimPercent, rig.power.applied_percent());
}

static void test_a_busy_panel_is_retried_and_never_misreported(void) {
  Rig rig;
  rig.robot(true, true);
  rig.panel.busy = true;
  rig.run(30 * kSecond, true);
  TEST_ASSERT_TRUE(rig.panel.attempts > 10);  // kept trying
  TEST_ASSERT_EQUAL_UINT(0, rig.panel.sent.size());
  TEST_ASSERT_EQUAL_UINT8_MESSAGE(100, rig.power.applied_percent(),
                                  "claimed a level the panel never took");

  rig.panel.busy = false;
  rig.run(2 * kSecond, true);
  TEST_ASSERT_TRUE(rig.panel.sent.size() >= 1);
  TEST_ASSERT_EQUAL_UINT8(kDimPercent, rig.power.applied_percent());
}

static void test_a_busy_panel_during_the_off_step_is_retried(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(55 * kSecond, true);  // dimmed, about to turn off
  rig.panel.busy = true;
  rig.run(20 * kSecond, true);
  TEST_ASSERT_TRUE(rig.power.panel_on());
  rig.panel.busy = false;
  rig.run(5 * kSecond, true);
  TEST_ASSERT_FALSE(rig.power.panel_on());
  TEST_ASSERT_EQUAL_UINT8(0, rig.power.applied_percent());
}

static void test_the_master_switch_means_no_command_is_ever_sent(void) {
  Config config;
  config.enabled = false;  // what -DCANARY_DISPLAY_POWER_MANAGEMENT=OFF selects
  Rig rig(config);
  rig.robot(true, true);
  rig.run(3600 * kSecond, true);
  rig.robot(false, false);
  rig.run(3600 * kSecond, false);
  TEST_ASSERT_EQUAL_UINT(0, rig.panel.sent.size());
  TEST_ASSERT_EQUAL_UINT8(100, rig.power.applied_percent());
}

static void test_with_off_disallowed_the_panel_is_never_switched_off(void) {
  Config config;
  config.allow_off = false;
  Rig rig(config);
  rig.robot(true, true);
  rig.run(3600 * kSecond, true);
  TEST_ASSERT_TRUE(rig.power.panel_on());
  TEST_ASSERT_EQUAL_UINT8(kDimPercent, rig.power.applied_percent());
  for (const Command &c : rig.panel.sent) {
    TEST_ASSERT_TRUE(c.panel_on);
  }
}

static void test_each_change_of_level_is_logged_with_its_reason(void) {
  Rig rig;
  rig.robot(true, true);
  rig.run(90 * kSecond, true);
  rig.panel.now += kTickMs;
  rig.power.note_activity(rig.panel.now);
  rig.power.tick(rig.panel.now);

  // The first line is the situation changing (the robot state arriving), then the three levels.
  TEST_ASSERT_EQUAL_UINT(4, rig.panel.log.size());
  TEST_ASSERT_EQUAL_STRING("[display] situation other -> enabled+FMS+moving",
                           rig.panel.log[0].c_str());
  TEST_ASSERT_EQUAL_STRING("[display] ON -> DIM (enabled+FMS+moving, 15 s)",
                           rig.panel.log[1].c_str());
  TEST_ASSERT_TRUE(rig.panel.log[2].find("DIM -> OFF (enabled+FMS+moving, 60 s)") !=
                   std::string::npos);
  TEST_ASSERT_TRUE(rig.panel.log[3].find("OFF -> ON") != std::string::npos);
}

// BEHAVIOR: DISP-010
static void test_the_motion_trace_reports_the_window_every_ten_seconds(void) {
  Rig moving_rig;
  moving_rig.run(25 * kSecond, true);
  TEST_ASSERT_EQUAL_UINT(2, moving_rig.panel.imu_trace.size());
  TEST_ASSERT_TRUE(moving_rig.panel.imu_trace[0].find("moving=49/50") !=
                   std::string::npos);  // the first sample is only a baseline
  TEST_ASSERT_TRUE(moving_rig.panel.imu_trace[0].find("jump peak=") != std::string::npos);

  Rig still_rig;
  still_rig.run(25 * kSecond, false);
  TEST_ASSERT_EQUAL_UINT(2, still_rig.panel.imu_trace.size());
  TEST_ASSERT_TRUE(still_rig.panel.imu_trace[1].find("moving=0/") != std::string::npos);
  TEST_ASSERT_TRUE(still_rig.panel.imu_trace[1].find("vib mean=") != std::string::npos);
}

static void test_missing_callbacks_are_harmless(void) {
  BoardDisplayPower power(nullptr, nullptr);
  power.begin(0);
  power.set_robot_state(RobotState{true, true, true});
  for (uint32_t t = 0; t < 120 * kSecond; t += kTickMs) {
    power.note_accel((t / 200) % 2 ? 1400 : -1400, 0, kOneG, t);
    power.tick(t);
  }
  TEST_ASSERT_EQUAL_UINT8(100, power.applied_percent());
}

static void test_it_works_across_the_millisecond_counter_wrapping(void) {
  Rig rig(Config(), 0xFFFFFFFFu - 20 * kSecond);
  rig.robot(true, true);
  rig.run(120 * kSecond, true);
  TEST_ASSERT_EQUAL_UINT8(0, rig.power.applied_percent());
  TEST_ASSERT_FALSE(rig.power.panel_on());
}

// BEHAVIOR: DISP-009
static void test_an_unknown_robot_never_darkens_the_screen(void) {
  // NT4 not connected: a board on a bench reading its diagnostics page. It is not a disabled
  // robot, so the panel is never touched however long nobody does anything.
  Rig rig;
  rig.run(700 * kSecond, false);
  TEST_ASSERT_EQUAL_size_t(0, rig.panel.sent.size());
  TEST_ASSERT_TRUE(rig.power.panel_on());
  TEST_ASSERT_EQUAL_UINT8(100, rig.power.applied_percent());
}

// BEHAVIOR: DISP-009
static void test_losing_the_robot_while_dimmed_brings_the_screen_back(void) {
  Rig rig;
  rig.robot(false, false);
  rig.run(70 * kSecond, false);  // disabled and still: dimmed
  TEST_ASSERT_TRUE(rig.power.applied_percent() < 100);

  rig.power.set_robot_state(RobotState{});  // NT4 drops: the robot is no longer known
  rig.run(200, false);
  TEST_ASSERT_EQUAL_UINT8(100, rig.power.applied_percent());
  TEST_ASSERT_TRUE(rig.power.panel_on());

  rig.run(700 * kSecond, false);  // and it stays up
  TEST_ASSERT_EQUAL_UINT8(100, rig.power.applied_percent());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_sent_while_the_screen_should_be_on);
  RUN_TEST(test_dimming_is_a_ramp_in_small_steps_ending_at_the_dim_level);
  RUN_TEST(test_turning_off_ramps_down_then_switches_the_panel_off_at_zero);
  RUN_TEST(test_a_settled_screen_sends_nothing_further);
  RUN_TEST(test_a_touch_wakes_an_off_screen_in_one_instant_command);
  RUN_TEST(test_a_touch_wakes_a_dimmed_screen_instantly);
  RUN_TEST(test_a_touch_held_down_keeps_the_screen_on);
  RUN_TEST(test_a_touch_that_began_on_a_dark_screen_is_flagged_once);
  RUN_TEST(test_a_touch_on_a_lit_or_dimmed_screen_is_not_dark);
  RUN_TEST(test_the_next_touch_after_a_dark_one_is_judged_afresh);
  RUN_TEST(test_the_dark_touch_flag_can_be_peeked_at_click_time_without_consuming_it);
  RUN_TEST(test_picking_the_board_up_wakes_a_disabled_robots_screen);
  RUN_TEST(test_sensor_noise_from_a_resting_board_is_not_motion);
  RUN_TEST(test_a_failed_accelerometer_read_is_not_motion);
  RUN_TEST(test_a_held_page_keeps_the_screen_lit);
  RUN_TEST(test_an_unknown_robot_never_darkens_the_screen);
  RUN_TEST(test_losing_the_robot_while_dimmed_brings_the_screen_back);
  RUN_TEST(test_a_busy_panel_is_retried_and_never_misreported);
  RUN_TEST(test_a_busy_panel_during_the_off_step_is_retried);
  RUN_TEST(test_the_master_switch_means_no_command_is_ever_sent);
  RUN_TEST(test_with_off_disallowed_the_panel_is_never_switched_off);
  RUN_TEST(test_each_change_of_level_is_logged_with_its_reason);
  RUN_TEST(test_the_motion_trace_reports_the_window_every_ten_seconds);
  RUN_TEST(test_missing_callbacks_are_harmless);
  RUN_TEST(test_it_works_across_the_millisecond_counter_wrapping);
  return UNITY_END();
}
