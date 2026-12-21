// The System menu's pure logic: which rows exist and when a robot action is available, how a row is
// held to confirm (touch-down highlight, fill after 250 ms, commit at 1.5 s, cancel on lift or move),
// how the menu ignores the finger that opened it, and the idle close. The LVGL view is
// test_lv_system_menu; the glue that owns the one instance is checked on hardware.
//
// BEHAVIOR: SYSMENU-001, SYSMENU-002, SYSMENU-003, SYSMENU-004, SYSMENU-005 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include <cstdint>
#include <cstring>
#include <initializer_list>

#include "system_menu/system_menu_state.h"

extern "C" {
#include "unity.h"
}

using namespace system_menu;
using Phase = HoldToConfirm::Phase;

void setUp() {}
void tearDown() {}

static robot_contact::RobotState robot(bool known, bool enabled, bool fms) {
  robot_contact::RobotState state;
  state.known = known;
  state.enabled = enabled;
  state.fms_attached = fms;
  return state;
}

// BEHAVIOR: SYSMENU-001, DISP-022
static void test_diagnostics_is_always_available_and_firmware_update_when_not_locked(void) {
  for (bool answering : {false, true}) {
    for (const auto &state :
         {robot(false, false, false), robot(true, false, false), robot(true, false, true)}) {
      TEST_ASSERT_EQUAL(Reason::kNone,
                        availability_reason(Item::kDiagnostics, answering, state, false));
      TEST_ASSERT_EQUAL(Reason::kNone,
                        availability_reason(Item::kUpdateFirmware, answering, state, false));
    }
    // Diagnostics only shows a page: even an enabled robot or a Robot-contact lock leaves it alone.
    for (const auto &state : {robot(true, true, false), robot(true, true, true)}) {
      TEST_ASSERT_EQUAL(Reason::kNone,
                        availability_reason(Item::kDiagnostics, answering, state, true));
    }
  }
}

// BEHAVIOR: SYSMENU-001, DISP-022
static void test_the_robot_actions_need_a_systemcore_answering(void) {
  for (Item item : {Item::kRestartRobotCode, Item::kRebootSystemcore}) {
    TEST_ASSERT_EQUAL(Reason::kNotConnected,
                      availability_reason(item, false, robot(true, false, false), false));
    TEST_ASSERT_EQUAL(Reason::kNone,
                      availability_reason(item, true, robot(true, false, false), false));
  }
}

// BEHAVIOR: SYSMENU-001, DISP-022
static void test_every_action_is_blocked_while_the_robot_is_enabled(void) {
  for (Item item : {Item::kRestartRobotCode, Item::kRebootSystemcore, Item::kUpdateFirmware}) {
    TEST_ASSERT_EQUAL(Reason::kRobotEnabled,
                      availability_reason(item, true, robot(true, true, false), true));
  }
}

// BEHAVIOR: SYSMENU-001, DISP-022
static void test_the_robot_actions_are_blocked_while_the_fms_is_attached(void) {
  for (Item item : {Item::kRestartRobotCode, Item::kRebootSystemcore}) {
    // Attached even with the robot disabled: field rules, not a safety check on the robot.
    TEST_ASSERT_EQUAL(Reason::kFmsAttached,
                      availability_reason(item, true, robot(true, false, true), false));
    TEST_ASSERT_EQUAL(Reason::kFmsAttached,
                      availability_reason(item, true, robot(true, true, true), true));
  }
}

// BEHAVIOR: SYSMENU-001, DISP-022
static void test_an_unknown_robot_state_does_not_block_a_restart_unless_locked(void) {
  // NT4 down with the Systemcore still answering: robot code is not running, which is what
  // "Restart Robot Code" is for (and a robot with no program cannot be enabled by it).
  for (Item item : {Item::kRestartRobotCode, Item::kRebootSystemcore}) {
    TEST_ASSERT_EQUAL(Reason::kNone,
                      availability_reason(item, true, robot(false, false, false), false));
    // The Robot-contact lock holds an unknown robot (a connection that just opened, or one that just
    // dropped under an enabled robot) like an enabled one.
    TEST_ASSERT_EQUAL(Reason::kRobotStateUnclear,
                      availability_reason(item, true, robot(false, false, false), true));
  }
  TEST_ASSERT_EQUAL(
      Reason::kRobotStateUnclear,
      availability_reason(Item::kUpdateFirmware, true, robot(false, false, false), true));
  // But not answering still blocks it, whatever the robot state is.
  TEST_ASSERT_EQUAL(Reason::kNotConnected, availability_reason(Item::kRestartRobotCode, false,
                                                               robot(false, false, false), false));
}

// BEHAVIOR: SYSMENU-001, DISP-022
static void test_the_not_connected_reason_wins_over_the_robot_state(void) {
  TEST_ASSERT_EQUAL(Reason::kNotConnected, availability_reason(Item::kRebootSystemcore, false,
                                                               robot(true, true, true), true));
}

// BEHAVIOR: SYSMENU-001, DISP-022
static void test_every_reason_has_its_own_text_and_none_has_none(void) {
  TEST_ASSERT_EQUAL_STRING("", reason_text(Reason::kNone));
  TEST_ASSERT_TRUE(std::strlen(reason_text(Reason::kNotConnected)) > 0);
  TEST_ASSERT_TRUE(std::strlen(reason_text(Reason::kRobotEnabled)) > 0);
  TEST_ASSERT_TRUE(std::strlen(reason_text(Reason::kFmsAttached)) > 0);
  TEST_ASSERT_TRUE(std::strlen(reason_text(Reason::kRobotStateUnclear)) > 0);
  TEST_ASSERT_TRUE(
      std::strcmp(reason_text(Reason::kNotConnected), reason_text(Reason::kRobotEnabled)) != 0);
}

// BEHAVIOR: SYSMENU-010
static void test_the_robot_actions_are_refused_while_a_driver_station_is_attached(void) {
  // Port 1740 is the Driver Station's channel, with one slot on the Systemcore: a restart or reboot
  // request from here would replace the Driver Station's connection, so the menu does not offer it.
  robot_contact::RobotState with_ds = robot(true, false, false);
  with_ds.ds_attached = true;
  for (Item item : {Item::kRestartRobotCode, Item::kRebootSystemcore}) {
    TEST_ASSERT_EQUAL(Reason::kDriverStationAttached,
                      availability_reason(item, true, with_ds, false));
    // Not answering, an enabled robot and the FMS each say their own, more specific, thing first.
    TEST_ASSERT_EQUAL(Reason::kNotConnected, availability_reason(item, false, with_ds, false));
    robot_contact::RobotState enabled = with_ds;
    enabled.enabled = true;
    TEST_ASSERT_EQUAL(Reason::kRobotEnabled, availability_reason(item, true, enabled, true));
    robot_contact::RobotState fms = with_ds;
    fms.fms_attached = true;
    TEST_ASSERT_EQUAL(Reason::kFmsAttached, availability_reason(item, true, fms, false));
  }
  // Only the actions that talk to the Systemcore are affected.
  TEST_ASSERT_EQUAL(Reason::kNone, availability_reason(Item::kDiagnostics, true, with_ds, false));
  TEST_ASSERT_EQUAL(Reason::kNone,
                    availability_reason(Item::kUpdateFirmware, true, with_ds, false));
  // Save logs fetches over HTTP 4808 and Export logs is a USB drive: neither opens the Driver
  // Station's channel, so the after-match case (disabled robot, FMS and Driver Station attached)
  // keeps both rows. needs_systemcore alone must not sweep them into this refusal.
  robot_contact::RobotState after_match = with_ds;
  after_match.fms_attached = true;
  TEST_ASSERT_EQUAL(Reason::kNone, availability_reason(Item::kSaveLogs, true, with_ds, false));
  TEST_ASSERT_EQUAL(Reason::kNone, availability_reason(Item::kSaveLogs, true, after_match, false));
  TEST_ASSERT_EQUAL(Reason::kNone,
                    availability_reason(Item::kExportLogs, true, after_match, false));
  // A robot whose state cannot be read (NT4 down) is not known to have a Driver Station.
  robot_contact::RobotState unknown;
  unknown.ds_attached = true;  // meaningless without a readable ControlWord
  TEST_ASSERT_EQUAL(Reason::kNone,
                    availability_reason(Item::kRestartRobotCode, true, unknown, false));
  // The fire-time gate in src/system_menu/system_menu.cpp holds this one shape too, so a row drawn
  // enabled is never silently refused on its hold: Save logs and Export logs stay fireable after a
  // match, the two port-1740 rows do not.
  TEST_ASSERT_TRUE(refuses_for_driver_station(Item::kRestartRobotCode, with_ds));
  TEST_ASSERT_TRUE(refuses_for_driver_station(Item::kRebootSystemcore, after_match));
  TEST_ASSERT_FALSE(refuses_for_driver_station(Item::kSaveLogs, after_match));
  TEST_ASSERT_FALSE(refuses_for_driver_station(Item::kExportLogs, after_match));
  TEST_ASSERT_FALSE(refuses_for_driver_station(Item::kDiagnostics, with_ds));
  TEST_ASSERT_FALSE(refuses_for_driver_station(Item::kRestartRobotCode, unknown));
  TEST_ASSERT_TRUE(std::strlen(reason_text(Reason::kDriverStationAttached)) > 0);
}

// BEHAVIOR: SYSMENU-001, DISP-022
static void test_the_rows_say_what_they_do(void) {
  TEST_ASSERT_FALSE(needs_hold(Item::kDiagnostics));
  TEST_ASSERT_TRUE(needs_hold(Item::kRestartRobotCode));
  TEST_ASSERT_TRUE(needs_hold(Item::kRebootSystemcore));
  TEST_ASSERT_TRUE(needs_hold(Item::kUpdateFirmware));
  TEST_ASSERT_FALSE(needs_systemcore(Item::kUpdateFirmware));
  TEST_ASSERT_EQUAL_STRING("Restart Robot Code", item_label(Item::kRestartRobotCode));
  TEST_ASSERT_EQUAL_STRING("Reboot Systemcore", item_label(Item::kRebootSystemcore));
  // Every hold row names how to use it, and what it says while the fill runs.
  for (Item item : {Item::kRestartRobotCode, Item::kRebootSystemcore, Item::kUpdateFirmware}) {
    TEST_ASSERT_TRUE(std::strlen(item_hint(item)) > 0);
    TEST_ASSERT_TRUE(std::strlen(item_holding_text(item)) > 0);
  }
}

// BEHAVIOR: SYSMENU-002
static void test_the_row_is_highlighted_at_touch_down_and_the_fill_starts_later(void) {
  TEST_ASSERT_EQUAL_UINT32(250, kFillStartMs);
  TEST_ASSERT_EQUAL_UINT32(1500, kConfirmMs);
  HoldToConfirm hold;
  TEST_ASSERT_FALSE(hold.pressed());
  hold.press(1000, 200, 100);
  TEST_ASSERT_TRUE_MESSAGE(hold.pressed(), "highlighted in the same frame as the touch");
  TEST_ASSERT_EQUAL(Phase::kPressed, hold.phase());
  TEST_ASSERT_EQUAL_UINT32(0, hold.progress_permille(1000));

  hold.tick(1000 + kFillStartMs - 1);
  TEST_ASSERT_EQUAL(Phase::kPressed, hold.phase());
  TEST_ASSERT_EQUAL_UINT32(0, hold.progress_permille(1000 + kFillStartMs - 1));

  hold.tick(1000 + kFillStartMs);
  TEST_ASSERT_EQUAL(Phase::kFilling, hold.phase());
  TEST_ASSERT_EQUAL_UINT32(0, hold.progress_permille(1000 + kFillStartMs));
}

// BEHAVIOR: SYSMENU-002
static void test_the_fill_rises_to_full_at_the_confirm_time(void) {
  HoldToConfirm hold;
  hold.press(0, 0, 0);
  const uint32_t span = kConfirmMs - kFillStartMs;
  hold.tick(kFillStartMs + span / 2);
  TEST_ASSERT_EQUAL_UINT32(500, hold.progress_permille(kFillStartMs + span / 2));
  hold.tick(kConfirmMs - 1);
  TEST_ASSERT_TRUE(hold.progress_permille(kConfirmMs - 1) >= 995);
  TEST_ASSERT_TRUE(hold.progress_permille(kConfirmMs - 1) < 1000);
  TEST_ASSERT_FALSE(hold.take_committed());
  hold.tick(kConfirmMs);
  TEST_ASSERT_EQUAL(Phase::kCommitted, hold.phase());
  TEST_ASSERT_EQUAL_UINT32(1000, hold.progress_permille(kConfirmMs));
}

// BEHAVIOR: SYSMENU-002
static void test_a_hold_to_the_end_commits_exactly_once(void) {
  HoldToConfirm hold;
  hold.press(0, 0, 0);
  hold.tick(kConfirmMs);
  TEST_ASSERT_TRUE(hold.take_committed());
  TEST_ASSERT_FALSE_MESSAGE(hold.take_committed(), "one hold is one action");
  hold.tick(kConfirmMs + 5000);  // still held: nothing more
  TEST_ASSERT_FALSE(hold.take_committed());
  // Lifting after the commit does not undo it or commit again.
  hold.release();
  TEST_ASSERT_EQUAL(Phase::kCommitted, hold.phase());
  TEST_ASSERT_FALSE(hold.take_committed());
}

// BEHAVIOR: SYSMENU-002
static void test_lifting_early_cancels_and_never_commits(void) {
  HoldToConfirm hold;
  hold.press(0, 0, 0);
  hold.tick(kConfirmMs - 1);
  hold.release();
  TEST_ASSERT_EQUAL(Phase::kIdle, hold.phase());
  TEST_ASSERT_FALSE(hold.pressed());
  TEST_ASSERT_EQUAL_UINT32(0, hold.progress_permille(kConfirmMs - 1));
  hold.tick(kConfirmMs + 100);  // a late tick after the lift commits nothing
  TEST_ASSERT_FALSE(hold.take_committed());
}

// BEHAVIOR: SYSMENU-002
static void test_moving_past_the_slop_cancels(void) {
  HoldToConfirm hold;
  hold.press(0, 100, 100);
  hold.tick(kFillStartMs + 100);
  TEST_ASSERT_EQUAL(Phase::kFilling, hold.phase());
  hold.move(100 + kHoldSlopPx - 1, 100);  // jitter inside the slop is fine
  TEST_ASSERT_EQUAL(Phase::kFilling, hold.phase());
  hold.move(100, 100 + kHoldSlopPx);  // the start of a scroll
  TEST_ASSERT_EQUAL(Phase::kIdle, hold.phase());
  hold.tick(kConfirmMs + 100);
  TEST_ASSERT_FALSE_MESSAGE(hold.take_committed(), "a cancelled hold must not commit later");
}

// BEHAVIOR: SYSMENU-002
static void test_a_release_before_the_fill_started_is_a_tap(void) {
  HoldToConfirm hold;
  hold.press(0, 0, 0);
  hold.tick(kFillStartMs - 1);
  hold.release();
  TEST_ASSERT_TRUE(hold.take_tapped());
  TEST_ASSERT_FALSE_MESSAGE(hold.take_tapped(), "reported once");

  // A release after the fill started is a cancelled hold, not a tap.
  hold.press(1000, 0, 0);
  hold.tick(1000 + kFillStartMs);
  hold.release();
  TEST_ASSERT_FALSE(hold.take_tapped());
}

// BEHAVIOR: SYSMENU-002
static void test_the_timing_survives_the_millisecond_counter_wrapping(void) {
  HoldToConfirm hold;
  const uint32_t start = 0xFFFFFF00u;
  hold.press(start, 0, 0);
  hold.tick(start + kConfirmMs);  // wraps past zero
  TEST_ASSERT_TRUE(hold.take_committed());
}

// BEHAVIOR: SYSMENU-002
static void test_a_reset_forgets_even_a_committed_hold(void) {
  HoldToConfirm hold;
  hold.press(0, 0, 0);
  hold.tick(kConfirmMs);
  hold.reset();
  TEST_ASSERT_EQUAL(Phase::kIdle, hold.phase());
  TEST_ASSERT_FALSE(hold.pressed());
  TEST_ASSERT_FALSE(hold.take_committed());
}

// BEHAVIOR: SYSMENU-003
static void test_the_opening_finger_is_ignored_until_it_lifts(void) {
  OpeningTouchGuard guard;
  guard.open(1000);
  guard.sample(true);  // the finger that opened it is still down
  TEST_ASSERT_FALSE(guard.accepting(1000));
  TEST_ASSERT_FALSE(guard.accepting(60000));  // however long it stays down
  guard.sample(true);
  TEST_ASSERT_FALSE(guard.accepting(120000));
  guard.sample(false);  // it lifts
  TEST_ASSERT_TRUE(guard.accepting(120001));
}

// BEHAVIOR: SYSMENU-003
static void test_a_finger_that_lifts_at_once_still_waits_out_the_settle_time(void) {
  OpeningTouchGuard guard;
  guard.open(5000);
  guard.sample(false);
  TEST_ASSERT_EQUAL_UINT32(450, kSettleMs);
  TEST_ASSERT_FALSE(guard.accepting(5000 + kSettleMs - 1));
  TEST_ASSERT_TRUE(guard.accepting(5000 + kSettleMs));
}

// BEHAVIOR: SYSMENU-003
static void test_reopening_starts_a_fresh_guard(void) {
  OpeningTouchGuard guard;
  guard.open(0);
  guard.sample(false);
  TEST_ASSERT_TRUE(guard.accepting(10000));
  guard.open(20000);
  guard.sample(true);
  TEST_ASSERT_FALSE(guard.accepting(30000));
}

// BEHAVIOR: SYSMENU-003
static void test_the_settle_time_survives_the_millisecond_counter_wrapping(void) {
  OpeningTouchGuard guard;
  guard.open(0xFFFFFF00u);
  guard.sample(false);
  TEST_ASSERT_TRUE(guard.accepting(0xFFFFFF00u + kSettleMs));
}

// BEHAVIOR: SYSMENU-004
static void test_the_menu_closes_after_twenty_seconds_without_a_touch(void) {
  TEST_ASSERT_EQUAL_UINT32(20000, kIdleCloseMs);
  IdleClose idle;
  idle.touch(1000);
  TEST_ASSERT_FALSE(idle.expired(1000 + kIdleCloseMs - 1));
  TEST_ASSERT_TRUE(idle.expired(1000 + kIdleCloseMs));
  idle.touch(1000 + kIdleCloseMs);  // a touch restarts it
  TEST_ASSERT_FALSE(idle.expired(1000 + kIdleCloseMs + 1));
}

using systemcore_control::Failure;
using systemcore_control::State;

static ClientReport control(State state, Failure failure = Failure::kOk) {
  ClientReport report;
  report.control = state;
  report.control_failure = failure;
  return report;
}

static ClientReport fetch(log_fetch::Phase phase,
                          log_fetch::Failure failure = log_fetch::Failure::kOk,
                          uint32_t percent = 0) {
  ClientReport report;
  report.fetch = phase;
  report.fetch_failure = failure;
  report.fetch_percent = percent;
  return report;
}

// BEHAVIOR: SYSMENU-005
static void test_a_request_shows_sending_then_requested_then_the_menu_closes(void) {
  PendingAction action;
  TEST_ASSERT_FALSE(action.active());
  TEST_ASSERT_NULL(action.status());

  TEST_ASSERT_EQUAL(Taken::kNothing,
                    action.start_request(Item::kRebootSystemcore, 1000, Failure::kOk));
  TEST_ASSERT_TRUE(action.active());
  TEST_ASSERT_TRUE(action.busy());
  TEST_ASSERT_EQUAL(Item::kRebootSystemcore, action.item());
  TEST_ASSERT_EQUAL_STRING("Sending...", action.status());

  Tick tick = action.tick(1500, control(State::kConnecting));
  TEST_ASSERT_EQUAL(Taken::kNothing, tick.taken);
  TEST_ASSERT_EQUAL(PendingAction::Phase::kSending, action.phase());
  tick = action.tick(4000, control(State::kDone));
  TEST_ASSERT_EQUAL(Taken::kControl, tick.taken);
  TEST_ASSERT_EQUAL(PendingAction::Phase::kRequested, action.phase());
  TEST_ASSERT_EQUAL_STRING("Requested", action.status());
  TEST_ASSERT_TRUE(action.busy());
  TEST_ASSERT_FALSE(action.close_due(4000 + kResultShowMs - 1));
  TEST_ASSERT_TRUE(action.close_due(4000 + kResultShowMs));
}

// BEHAVIOR: SYSMENU-005
static void test_a_failed_request_says_why_and_then_gives_the_rows_back(void) {
  PendingAction action;
  action.start_request(Item::kRestartRobotCode, 0, Failure::kOk);
  const Tick tick = action.tick(200, control(State::kFailed, Failure::kConnectFailed));
  TEST_ASSERT_EQUAL(Taken::kControl, tick.taken);
  TEST_ASSERT_EQUAL(PendingAction::Phase::kFailed, action.phase());
  TEST_ASSERT_EQUAL_STRING("Couldn't reach the Systemcore", action.status());
  TEST_ASSERT_FALSE_MESSAGE(action.busy(), "a failed row is not held full");
  TEST_ASSERT_TRUE(action.active());            // the reason is on screen: no other action yet
  TEST_ASSERT_FALSE(action.close_due(100000));  // a failure never closes the menu
  TEST_ASSERT_EQUAL(Taken::kNothing,
                    action.tick(200 + kFailureShowMs - 1, control(State::kIdle)).taken);
  TEST_ASSERT_TRUE(action.active());
  action.tick(200 + kFailureShowMs, control(State::kIdle));
  TEST_ASSERT_FALSE(action.active());
  TEST_ASSERT_NULL(action.status());
}

// BEHAVIOR: SYSMENU-005
static void test_a_start_refused_on_the_spot_fails_at_once_and_takes_the_result(void) {
  PendingAction action;
  // Another request is running and is not ours: the action fails at once, the client's result stays.
  TEST_ASSERT_EQUAL(Taken::kNothing,
                    action.start_request(Item::kRestartRobotCode, 10, Failure::kAlreadyRunning));
  TEST_ASSERT_EQUAL(PendingAction::Phase::kFailed, action.phase());
  TEST_ASSERT_EQUAL_STRING("Another request is running", action.status());
  TEST_ASSERT_FALSE(action.busy());
  // A later tick reports nothing, and only expires the failure.
  TEST_ASSERT_EQUAL(Taken::kNothing, action.tick(20, control(State::kIdle)).taken);
  TEST_ASSERT_TRUE(action.active());
  action.tick(10 + kFailureShowMs, control(State::kIdle));
  TEST_ASSERT_FALSE(action.active());

  TEST_ASSERT_EQUAL(Taken::kFetch, action.start_save(100, log_fetch::Failure::kRobotEnabled));
  TEST_ASSERT_EQUAL_STRING(log_fetch::failure_text(log_fetch::Failure::kRobotEnabled),
                           action.status());
  TEST_ASSERT_EQUAL(Taken::kNothing, action.tick(110, fetch(log_fetch::Phase::kIdle)).taken);
}

// BEHAVIOR: SYSMENU-005
static void test_a_result_is_taken_exactly_once(void) {
  PendingAction action;
  action.start_request(Item::kRestartRobotCode, 0, Failure::kOk);
  TEST_ASSERT_EQUAL(Taken::kControl, action.tick(10, control(State::kDone)).taken);
  // The glue clears the client, but even a stale report would not be taken again.
  TEST_ASSERT_EQUAL(Taken::kNothing, action.tick(20, control(State::kDone)).taken);
  TEST_ASSERT_EQUAL(Taken::kNothing, action.tick(30, control(State::kFailed)).taken);
  TEST_ASSERT_EQUAL(PendingAction::Phase::kRequested, action.phase());

  action.start_save(100, log_fetch::Failure::kOk);
  TEST_ASSERT_EQUAL(Taken::kFetch, action.tick(110, fetch(log_fetch::Phase::kDone)).taken);
  TEST_ASSERT_EQUAL(Taken::kNothing, action.tick(120, fetch(log_fetch::Phase::kDone)).taken);
}

// BEHAVIOR: SYSMENU-005
static void test_a_late_failure_after_a_clean_start_is_reported_by_the_tick(void) {
  PendingAction action;
  action.start_save(0, log_fetch::Failure::kOk);
  action.tick(50, fetch(log_fetch::Phase::kDownloading, log_fetch::Failure::kOk, 30));
  TEST_ASSERT_EQUAL_STRING("Saving 30%", action.status());
  // The exchange already running is let finish, and its own report decides.
  const Tick tick =
      action.tick(60, fetch(log_fetch::Phase::kFailed, log_fetch::Failure::kRobotEnabled, 30));
  TEST_ASSERT_EQUAL(Taken::kFetch, tick.taken);
  TEST_ASSERT_EQUAL_STRING(log_fetch::failure_text(log_fetch::Failure::kRobotEnabled),
                           action.status());
}

// BEHAVIOR: SYSMENU-005
static void test_a_finished_result_is_dismissed_so_the_next_open_starts_clean(void) {
  // Regression: after "Requested" the menu closed itself, and the next long press reopened it onto
  // the same finished result, so close_due() was true at once and it closed again.
  PendingAction action;
  action.start_request(Item::kRestartRobotCode, 1000, Failure::kOk);
  action.tick(2000, control(State::kDone));
  TEST_ASSERT_TRUE(action.close_due(2000 + kResultShowMs));
  action.dismiss_result();  // the menu closed
  TEST_ASSERT_FALSE(action.active());
  TEST_ASSERT_FALSE_MESSAGE(action.close_due(2000 + kResultShowMs + 60000),
                            "a reopened menu closed itself again");
  TEST_ASSERT_NULL(action.status());

  // A failure is dismissed the same way, so its dimmed rows come back.
  action.start_request(Item::kRebootSystemcore, 0, Failure::kOk);
  action.tick(100, control(State::kFailed, Failure::kConnectFailed));
  TEST_ASSERT_TRUE(action.active());
  action.dismiss_result();
  TEST_ASSERT_FALSE(action.active());
}

// BEHAVIOR: SYSMENU-005
static void test_a_running_request_and_the_bootsel_reset_survive_a_dismiss(void) {
  PendingAction running;
  running.start_request(Item::kRestartRobotCode, 0, Failure::kOk);
  running.dismiss_result();  // the menu was closed while the request was still running
  TEST_ASSERT_EQUAL(PendingAction::Phase::kSending, running.phase());

  PendingAction bootsel;
  bootsel.start_bootsel(0);
  bootsel.dismiss_result();
  TEST_ASSERT_EQUAL(PendingAction::Phase::kBootsel, bootsel.phase());
}

// BEHAVIOR: SYSMENU-005
static void test_every_failure_has_its_own_words(void) {
  for (Failure failure : {Failure::kNoAddress, Failure::kConnectFailed, Failure::kWriteFailed,
                          Failure::kTimedOut, Failure::kAlreadyRunning, Failure::kUnknownCommand}) {
    TEST_ASSERT_TRUE(std::strlen(failure_text(failure)) > 0);
  }
  TEST_ASSERT_EQUAL_STRING("", failure_text(Failure::kOk));
  TEST_ASSERT_TRUE(
      std::strcmp(failure_text(Failure::kNoAddress), failure_text(Failure::kTimedOut)) != 0);
  // A request that ended idle with no recorded failure still says something went wrong.
  PendingAction action;
  action.start_request(Item::kRestartRobotCode, 0, Failure::kOk);
  action.tick(10, control(State::kIdle));
  TEST_ASSERT_EQUAL(PendingAction::Phase::kFailed, action.phase());
  TEST_ASSERT_TRUE(std::strlen(action.status()) > 0);
}

// BEHAVIOR: SYSMENU-005
static void test_the_bootsel_reset_waits_one_frame_after_rebooting_is_shown(void) {
  PendingAction action;
  action.start_bootsel(5000);
  TEST_ASSERT_EQUAL(Item::kUpdateFirmware, action.item());
  TEST_ASSERT_EQUAL_STRING("Rebooting...", action.status());
  TEST_ASSERT_TRUE(action.busy());
  TEST_ASSERT_EQUAL(Fire::kNothing, action.tick(5000 + kBootselDelayMs - 1, ClientReport()).fire);
  TEST_ASSERT_EQUAL(Fire::kBootsel, action.tick(5000 + kBootselDelayMs, ClientReport()).fire);
  // Only the BOOTSEL phase resets the board.
  PendingAction other;
  other.start_request(Item::kRebootSystemcore, 0, Failure::kOk);
  TEST_ASSERT_EQUAL(Fire::kNothing, other.tick(100000, control(State::kConnecting)).fire);
}

// BEHAVIOR: SYSMENU-005
static void test_a_reset_the_lock_refuses_says_the_robot_is_enabled(void) {
  // The robot was enabled during the one frame: the choke point refused, the action reports it.
  PendingAction bootsel;
  bootsel.start_bootsel(0);
  TEST_ASSERT_EQUAL(Fire::kBootsel, bootsel.tick(kBootselDelayMs, ClientReport()).fire);
  bootsel.fire_refused(kBootselDelayMs, false);
  TEST_ASSERT_EQUAL(PendingAction::Phase::kFailed, bootsel.phase());
  TEST_ASSERT_EQUAL_STRING(kTextRobotEnabled, bootsel.status());
  TEST_ASSERT_EQUAL(Fire::kNothing, bootsel.tick(kBootselDelayMs + 1, ClientReport()).fire);

  PendingAction locked_export;
  locked_export.start_export(0);
  locked_export.fire_refused(kBootselDelayMs, false);
  TEST_ASSERT_EQUAL_STRING(kTextRobotEnabled, locked_export.status());
}

// BEHAVIOR: SYSMENU-005
static void test_a_refused_reset_outside_a_reset_phase_changes_nothing(void) {
  PendingAction idle;
  idle.fire_refused(0, false);
  TEST_ASSERT_EQUAL(PendingAction::Phase::kNone, idle.phase());

  PendingAction sending;
  sending.start_request(Item::kRebootSystemcore, 0, Failure::kOk);
  sending.fire_refused(10, false);
  TEST_ASSERT_EQUAL(PendingAction::Phase::kSending, sending.phase());

  PendingAction saving;
  saving.start_save(0, log_fetch::Failure::kOk);
  saving.fire_refused(10, true);
  TEST_ASSERT_EQUAL(PendingAction::Phase::kSaving, saving.phase());
}

// BEHAVIOR: SYSMENU-005
static void test_a_refused_reset_is_shown_for_the_failure_time_and_then_goes(void) {
  PendingAction action;
  action.start_bootsel(0);
  TEST_ASSERT_EQUAL(Fire::kBootsel, action.tick(kBootselDelayMs, ClientReport()).fire);
  action.fire_refused(1000, false);
  action.tick(1000 + kFailureShowMs - 1, ClientReport());
  TEST_ASSERT_EQUAL(PendingAction::Phase::kFailed, action.phase());
  action.tick(1000 + kFailureShowMs, ClientReport());
  TEST_ASSERT_FALSE(action.active());
}

// ---- the saved-logs rows ----------------------------------------------------------------------------

// BEHAVIOR: SYSMENU-011
static void test_saving_logs_needs_a_systemcore_and_a_disabled_robot_but_allows_fms(void) {
  Logs logs;
  TEST_ASSERT_EQUAL(
      Reason::kNotConnected,
      availability_reason(Item::kSaveLogs, false, robot(true, false, false), false, logs));
  TEST_ASSERT_EQUAL(
      Reason::kRobotEnabled,
      availability_reason(Item::kSaveLogs, true, robot(true, true, true), true, logs));
  // FMS attached but the robot disabled is exactly the after-a-match case: allowed.
  TEST_ASSERT_EQUAL(Reason::kNone, availability_reason(Item::kSaveLogs, true,
                                                       robot(true, false, true), false, logs));
  TEST_ASSERT_EQUAL(
      Reason::kFmsAttached,
      availability_reason(Item::kRestartRobotCode, true, robot(true, false, true), false, logs));
}

// BEHAVIOR: SYSMENU-011
static void test_saving_logs_is_refused_without_a_log_region_or_with_a_camera_view_up(void) {
  Logs logs;
  logs.store_enabled = false;
  TEST_ASSERT_EQUAL(
      Reason::kNoLogRoom,
      availability_reason(Item::kSaveLogs, true, robot(true, false, false), false, logs));
  TEST_ASSERT_EQUAL(
      Reason::kNoLogRoom,
      availability_reason(Item::kExportLogs, true, robot(true, false, false), false, logs));
  logs = Logs();
  logs.camera_open = true;
  TEST_ASSERT_EQUAL(
      Reason::kCameraOpen,
      availability_reason(Item::kSaveLogs, true, robot(true, false, false), false, logs));
}

// BEHAVIOR: SYSMENU-011
static void test_exporting_logs_needs_saved_logs_but_no_systemcore(void) {
  Logs logs;
  logs.saved = 0;
  TEST_ASSERT_EQUAL(
      Reason::kNoSavedLogs,
      availability_reason(Item::kExportLogs, false, robot(true, false, false), false, logs));
  logs.saved = 2;
  // A computer is the other end: nothing needs to answer on port 1740.
  TEST_ASSERT_EQUAL(Reason::kNone, availability_reason(Item::kExportLogs, false,
                                                       robot(false, false, false), false, logs));
  // Like Update firmware: the board does not drop off the bus under an enabled or unclear robot.
  TEST_ASSERT_EQUAL(
      Reason::kRobotEnabled,
      availability_reason(Item::kExportLogs, false, robot(true, true, false), true, logs));
  TEST_ASSERT_EQUAL(
      Reason::kRobotStateUnclear,
      availability_reason(Item::kExportLogs, false, robot(false, false, false), true, logs));
}

static void test_the_log_rows_are_hold_rows_with_words(void) {
  for (Item item : {Item::kSaveLogs, Item::kExportLogs}) {
    TEST_ASSERT_TRUE(needs_hold(item));
    TEST_ASSERT_TRUE(std::strlen(item_label(item)) > 0);
    TEST_ASSERT_TRUE(std::strlen(item_hint(item)) > 0);
    TEST_ASSERT_TRUE(std::strlen(item_holding_text(item)) > 0);
  }
  TEST_ASSERT_TRUE(std::strlen(reason_text(Reason::kNoLogRoom)) > 0);
  TEST_ASSERT_TRUE(std::strlen(reason_text(Reason::kNoSavedLogs)) > 0);
  TEST_ASSERT_TRUE(std::strlen(reason_text(Reason::kCameraOpen)) > 0);
}

static void test_a_save_shows_its_progress_then_saved_then_gives_the_rows_back(void) {
  PendingAction action;
  action.start_save(1000, log_fetch::Failure::kOk);
  TEST_ASSERT_TRUE(action.active());
  TEST_ASSERT_TRUE(action.busy());
  action.tick(1100, fetch(log_fetch::Phase::kDownloading, log_fetch::Failure::kOk, 42));
  TEST_ASSERT_EQUAL_STRING("Saving 42%", action.status());
  action.tick(2000, fetch(log_fetch::Phase::kDone, log_fetch::Failure::kOk, 100));
  TEST_ASSERT_EQUAL_STRING("Saved", action.status());
  action.tick(2000 + kResultShowMs - 1, ClientReport());
  TEST_ASSERT_TRUE(action.active());
  action.tick(2000 + kResultShowMs, ClientReport());
  TEST_ASSERT_FALSE(action.active());
}

static void test_a_failed_save_says_why_and_clears(void) {
  PendingAction action;
  action.start_save(0, log_fetch::Failure::kOk);
  action.tick(50, fetch(log_fetch::Phase::kFailed, log_fetch::Failure::kRejected, 10));
  TEST_ASSERT_EQUAL(PendingAction::Phase::kFailed, action.phase());
  TEST_ASSERT_EQUAL_STRING(log_fetch::failure_text(log_fetch::Failure::kRejected), action.status());
  TEST_ASSERT_FALSE(action.busy());
  action.tick(50 + kFailureShowMs, ClientReport());
  TEST_ASSERT_FALSE(action.active());

  // A fetch that fell idle without finishing never started.
  action.start_save(100, log_fetch::Failure::kOk);
  action.tick(110, fetch(log_fetch::Phase::kIdle));
  TEST_ASSERT_EQUAL_STRING(kTextSaveNotStarted, action.status());
}

static void test_an_export_resets_after_one_frame_and_a_failure_to_start_is_shown(void) {
  PendingAction action;
  action.start_export(100);
  TEST_ASSERT_EQUAL_STRING("Restarting...", action.status());
  TEST_ASSERT_EQUAL(Fire::kNothing, action.tick(100 + kBootselDelayMs - 1, ClientReport()).fire);
  TEST_ASSERT_EQUAL(Fire::kExport, action.tick(100 + kBootselDelayMs, ClientReport()).fire);
  // The lock is off, so the refusal was the marker write.
  action.fire_refused(400, true);
  TEST_ASSERT_EQUAL_STRING(kTextBoardWriteFailed, action.status());
  TEST_ASSERT_EQUAL(Fire::kNothing, action.tick(10000, ClientReport()).fire);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_diagnostics_is_always_available_and_firmware_update_when_not_locked);
  RUN_TEST(test_the_robot_actions_need_a_systemcore_answering);
  RUN_TEST(test_every_action_is_blocked_while_the_robot_is_enabled);
  RUN_TEST(test_the_robot_actions_are_blocked_while_the_fms_is_attached);
  RUN_TEST(test_an_unknown_robot_state_does_not_block_a_restart_unless_locked);
  RUN_TEST(test_the_not_connected_reason_wins_over_the_robot_state);
  RUN_TEST(test_the_robot_actions_are_refused_while_a_driver_station_is_attached);
  RUN_TEST(test_every_reason_has_its_own_text_and_none_has_none);
  RUN_TEST(test_the_rows_say_what_they_do);
  RUN_TEST(test_the_row_is_highlighted_at_touch_down_and_the_fill_starts_later);
  RUN_TEST(test_the_fill_rises_to_full_at_the_confirm_time);
  RUN_TEST(test_a_hold_to_the_end_commits_exactly_once);
  RUN_TEST(test_lifting_early_cancels_and_never_commits);
  RUN_TEST(test_moving_past_the_slop_cancels);
  RUN_TEST(test_a_release_before_the_fill_started_is_a_tap);
  RUN_TEST(test_the_timing_survives_the_millisecond_counter_wrapping);
  RUN_TEST(test_a_reset_forgets_even_a_committed_hold);
  RUN_TEST(test_the_opening_finger_is_ignored_until_it_lifts);
  RUN_TEST(test_a_finger_that_lifts_at_once_still_waits_out_the_settle_time);
  RUN_TEST(test_reopening_starts_a_fresh_guard);
  RUN_TEST(test_the_settle_time_survives_the_millisecond_counter_wrapping);
  RUN_TEST(test_the_menu_closes_after_twenty_seconds_without_a_touch);
  RUN_TEST(test_a_request_shows_sending_then_requested_then_the_menu_closes);
  RUN_TEST(test_a_failed_request_says_why_and_then_gives_the_rows_back);
  RUN_TEST(test_a_start_refused_on_the_spot_fails_at_once_and_takes_the_result);
  RUN_TEST(test_a_result_is_taken_exactly_once);
  RUN_TEST(test_a_late_failure_after_a_clean_start_is_reported_by_the_tick);
  RUN_TEST(test_a_finished_result_is_dismissed_so_the_next_open_starts_clean);
  RUN_TEST(test_a_running_request_and_the_bootsel_reset_survive_a_dismiss);
  RUN_TEST(test_every_failure_has_its_own_words);
  RUN_TEST(test_the_bootsel_reset_waits_one_frame_after_rebooting_is_shown);
  RUN_TEST(test_a_reset_the_lock_refuses_says_the_robot_is_enabled);
  RUN_TEST(test_a_refused_reset_outside_a_reset_phase_changes_nothing);
  RUN_TEST(test_a_refused_reset_is_shown_for_the_failure_time_and_then_goes);
  RUN_TEST(test_saving_logs_needs_a_systemcore_and_a_disabled_robot_but_allows_fms);
  RUN_TEST(test_saving_logs_is_refused_without_a_log_region_or_with_a_camera_view_up);
  RUN_TEST(test_exporting_logs_needs_saved_logs_but_no_systemcore);
  RUN_TEST(test_the_log_rows_are_hold_rows_with_words);
  RUN_TEST(test_a_save_shows_its_progress_then_saved_then_gives_the_rows_back);
  RUN_TEST(test_a_failed_save_says_why_and_clears);
  RUN_TEST(test_an_export_resets_after_one_frame_and_a_failure_to_start_is_shown);
  return UNITY_END();
}
