// src/log_store/log_triggers.cpp, the real file: what starts a Saved-log fetch on the board's own, the
// development-only topics /Canary/LogSave, /Canary/LogExport and /Canary/DevMatch and the after-match
// auto-capture that DevMatch stands in for. Everything it calls (the fetch, the export entry, NT4, the
// Systemcore control client) is a scriptable stub below, so each case is just topic values and the clock.
//
// Built as a development image (CANARY_RELEASE is 0 for host tests), so the topics are read.
//
// The cases are ORDER-DEPENDENT: the module's statics (the two topic policies, the auto-capture state)
// persist across cases, as they do on the board, and setUp() cannot reset them. Each case that starts
// an auto-capture therefore ends by returning it to idle: finish_fetch() reports the fetch done (which
// disarms the capture until the next match) or failed. Cases that do not start one leave it armed or
// idle, and the next case begins by re-arming it with a DevMatch of 1. The "unknown robot" case runs
// first, while nothing is armed, so its negative is meaningful.

#include <cstdio>
#include <cstring>

#include "debug_log.h"
#include "fake_clock.h"
#include "identity/device_identity.h"
#include "log_store/log_auto_capture.h"
#include "log_store/log_export.h"
#include "log_store/log_fetch.h"
#include "log_store/log_triggers.h"
#include "nt4/networktables_ws.h"
#include "robot_contact/robot_contact.h"
#include "systemcore_control/systemcore_control_client.h"
#include "unity.h"

using log_fetch::Failure;

// ---- the stubs --------------------------------------------------------------------------------------

namespace {
struct Topic {
  bool have;
  int64_t value;
};
}  // namespace

static bool s_connected;  // the scriptable nt4_is_connected() answer
static Topic s_save;      // /Canary/LogSave
static Topic s_export;    // /Canary/LogExport
static Topic s_match;     // /Canary/DevMatch
static Topic s_own_save;  // this board's own LogSave
static bool s_control_available;
static bool s_fetch_running;        // what log_fetch_running() answers
static log_fetch::Phase s_phase;    // what log_fetch_phase() answers
static Failure s_start_result;      // what log_fetch_start() answers
static int s_starts;                // log_fetch_start() calls
static int s_clears;                // log_fetch_clear() calls
static int s_export_entries;        // log_export_enter() calls
static bool s_export_enter_result;  // what it answers
static int s_log_lines;
static char s_last_log_line[160];

extern "C" {
bool nt4_subscribe_permanent(const char *) {
  return true;
}
bool nt4_is_connected(void) {
  return s_connected;
}
bool nt4_get_bool_ref(nt4_topic_ref_t *, const char *topic, bool *out) {
  const Topic *t = nullptr;
  if (strcmp(topic, "/Canary/LogExport") == 0) {
    t = &s_export;
  } else if (strcmp(topic, "/Canary/LogSave") == 0) {
    t = &s_save;
  } else if (strcmp(topic, device_topic(DEVICE_TOPIC_LOG_SAVE)) == 0) {
    t = &s_own_save;
  } else {
    return false;
  }
  *out = t->value != 0;
  return t->have;
}
bool nt4_get_int_ref(nt4_topic_ref_t *, const char *topic, int64_t *out) {
  if (strcmp(topic, "/Canary/DevMatch") != 0) {
    return false;
  }
  *out = s_match.value;
  return s_match.have;
}
}

bool systemcore_control_available() {
  return s_control_available;
}
bool log_export_enter() {
  ++s_export_entries;
  return s_export_enter_result;
}
log_fetch::Failure log_fetch_start() {
  ++s_starts;
  s_fetch_running = s_start_result == Failure::kOk;
  return s_start_result;
}
void log_fetch_clear() {
  ++s_clears;
}
bool log_fetch_running() {
  return s_fetch_running;
}
log_fetch::Phase log_fetch_phase() {
  return s_phase;
}

static void log_line_sink(const char *line) {
  s_log_lines++;
  snprintf(s_last_log_line, sizeof s_last_log_line, "%s", line);
}

// ---- fixtures ---------------------------------------------------------------------------------------

void setUp(void) {
  s_connected = true;
  s_save = Topic{};
  s_export = Topic{};
  s_match = Topic{};
  s_own_save = Topic{};
  s_control_available = true;
  s_fetch_running = false;
  s_phase = log_fetch::Phase::kIdle;
  s_start_result = Failure::kOk;
  s_starts = 0;
  s_clears = 0;
  s_export_entries = 0;
  s_export_enter_result = true;
  s_log_lines = 0;
  s_last_log_line[0] = '\0';
  robot_contact::detail::g_locked = false;
  robot_contact::detail::g_state = robot_contact::RobotState();
  debug_log_set_sink(&log_line_sink);
}

void tearDown(void) {
  debug_log_set_sink(NULL);
  robot_contact::detail::g_locked = true;  // the module's own start-up value
}

// One poll past the 250 ms gate.
static void step(uint32_t advance_ms = 300) {
  fake_clock_advance_ms(advance_ms);
  log_triggers_poll();
}

static void set_topic(Topic &topic, bool have, int64_t value) {
  topic.have = have;
  topic.value = value;
}

// Brings a boolean trigger to just before firing: a fresh connect window, a true inside its 2 s grace (a
// value left on the server: stale by design, must not fire), then a false that clears the staleness.
// The caller's next true is fresh.
static void arm_past_grace(Topic &topic, const int &fired) {
  const int before = fired;
  s_connected = false;
  step();
  s_connected = true;
  step();
  set_topic(topic, true, 1);
  step();
  TEST_ASSERT_EQUAL_INT_MESSAGE(before, fired, "a true left on the server at connect is stale");
  set_topic(topic, true, 0);
  step();
}

// ---- /Canary/LogExport ------------------------------------------------------------------------------

static void test_the_logexport_trigger_refuses_while_the_robot_is_enabled(void) {
  arm_past_grace(s_export, s_export_entries);
  robot_contact::detail::g_locked = true;  // the robot is enabled: the board may not contact it
  set_topic(s_export, true, 1);
  step(2500);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_export_entries,
                                "the export trigger must not fire while the robot is enabled");
}

static void test_the_logexport_trigger_enters_on_a_fresh_true_while_unlocked(void) {
  arm_past_grace(s_export, s_export_entries);
  set_topic(s_export, true, 1);
  step(2500);  // connected long ago: this true is fresh
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_export_entries,
                                "a fresh true while unlocked must enter export");
}

// The gate passed, so a false from log_export_enter() can only be the marker write (log_export.h): the
// trigger must say so, like the /Canary/LogSave branch reports its own refusals.
static void test_the_logexport_trigger_reports_a_marker_failure(void) {
  arm_past_grace(s_export, s_export_entries);
  s_export_enter_result = false;
  s_log_lines = 0;
  set_topic(s_export, true, 1);
  step(2500);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_export_entries, "the trigger must still ask to enter export");
  TEST_ASSERT_TRUE_MESSAGE(
      s_log_lines > 0 && strstr(s_last_log_line, "marker could not be written") != NULL,
      "a swallowed enter() refusal must be logged like the other refusals");
}

// ---- /Canary/LogSave --------------------------------------------------------------------------------

static void test_the_logsave_trigger_starts_a_fetch_on_a_fresh_true(void) {
  arm_past_grace(s_save, s_starts);
  set_topic(s_save, true, 1);
  step(2500);
  TEST_ASSERT_EQUAL_INT(1, s_starts);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_clears, "a finished result is forgotten before the new fetch");
}

// Several boards on one robot: the board's own topic asks it alone, the common one asks every board.
static void test_this_boards_own_logsave_topic_starts_a_fetch(void) {
  arm_past_grace(s_own_save, s_starts);
  set_topic(s_own_save, true, 1);
  step(2500);
  TEST_ASSERT_EQUAL_INT(1, s_starts);
}

static void test_the_logsave_trigger_does_nothing_while_a_fetch_runs(void) {
  arm_past_grace(s_save, s_starts);
  s_fetch_running = true;
  set_topic(s_save, true, 1);
  step(2500);
  TEST_ASSERT_EQUAL_INT(0, s_starts);
}

static void test_the_logsave_trigger_reports_a_refused_start(void) {
  arm_past_grace(s_save, s_starts);
  s_start_result = Failure::kRobotEnabled;
  set_topic(s_save, true, 1);
  step(2500);
  TEST_ASSERT_EQUAL_INT(1, s_starts);
  TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_last_log_line, "/Canary/LogSave refused"), s_last_log_line);
}

// A topic left at true is one request, not a standing one: saving again needs a fresh true.
static void test_a_held_logsave_true_saves_once(void) {
  arm_past_grace(s_save, s_starts);
  set_topic(s_save, true, 1);
  step(2500);
  s_fetch_running = false;  // the fetch it started has ended; the topic still reads true
  step(2500);
  step(2500);
  TEST_ASSERT_EQUAL_INT(1, s_starts);
  set_topic(s_save, true, 0);
  step(2500);
  set_topic(s_save, true, 1);
  step(2500);
  TEST_ASSERT_EQUAL_INT(2, s_starts);
}

// Likewise a true that arrived while a fetch ran: it is not saved up for when that one ends.
static void test_a_logsave_true_during_a_fetch_is_not_saved_for_later(void) {
  arm_past_grace(s_save, s_starts);
  s_fetch_running = true;
  set_topic(s_save, true, 1);
  step(2500);
  s_fetch_running = false;
  step(2500);
  TEST_ASSERT_EQUAL_INT(0, s_starts);
}

// ---- the 250 ms rate limit ---------------------------------------------------------------------------

static void test_a_poll_inside_the_250_ms_window_does_nothing(void) {
  arm_past_grace(s_save, s_starts);
  step(2500);  // a poll with the topic still false, so the next check is 250 ms away
  set_topic(s_save, true, 1);
  step(100);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_starts, "a call inside the window must not read the topic");
  step(200);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_starts, "the next call past the window does");
}

// ---- /Canary/DevMatch and the after-match auto-capture ---------------------------------------------

// A match has ended: DevMatch 1 (running), then 2 (FMS attached, disabled). The settle time counts from
// the first disabled poll.
static void end_a_match(void) {
  set_topic(s_match, true, 1);
  step();
  set_topic(s_match, true, 2);
  step();
}

// The fetch the auto-capture started ends with `phase` (kDone or kFailed); the next poll reports it.
static void finish_fetch(log_fetch::Phase phase) {
  s_fetch_running = false;
  s_phase = phase;
  step();
}

static void test_an_unknown_robot_and_no_devmatch_starts_nothing(void) {
  step(log_store::AutoCapture::kSettleMs + 1000);
  TEST_ASSERT_EQUAL_INT(0, s_starts);
}

static void test_a_simulated_match_end_starts_one_fetch_after_the_settle_time(void) {
  end_a_match();
  step(log_store::AutoCapture::kSettleMs - 1000);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_starts, "the bundle waits out the settle time");
  step(1500);
  TEST_ASSERT_EQUAL_INT(1, s_starts);
  step();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_starts, "one capture per match while it runs");
  finish_fetch(log_fetch::Phase::kDone);  // back to idle
}

static void test_no_fetch_starts_after_a_match_when_the_systemcore_does_not_answer(void) {
  s_control_available = false;
  end_a_match();
  step(log_store::AutoCapture::kSettleMs);
  TEST_ASSERT_EQUAL_INT(0, s_starts);
  s_control_available = true;
  step();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_starts, "it starts once the Systemcore answers");
  finish_fetch(log_fetch::Phase::kDone);  // back to idle
}

static void test_no_capture_starts_while_a_fetch_is_running(void) {
  end_a_match();
  s_fetch_running = true;  // a menu save is under way
  step(log_store::AutoCapture::kSettleMs);
  TEST_ASSERT_EQUAL_INT(0, s_starts);
  s_fetch_running = false;
  step();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_starts, "it starts when the fetch is over");
  finish_fetch(log_fetch::Phase::kDone);  // back to idle
}

static void test_a_finished_capture_is_not_repeated_for_the_same_match(void) {
  end_a_match();
  step(log_store::AutoCapture::kSettleMs);
  TEST_ASSERT_EQUAL_INT(1, s_starts);
  finish_fetch(log_fetch::Phase::kDone);  // disarms until the next match
  step(log_store::AutoCapture::kRetryGapMs + 1000);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_starts, "a saved bundle ends the capture");
}

static void test_a_failed_capture_is_retried_after_the_gap(void) {
  end_a_match();
  step(log_store::AutoCapture::kSettleMs);
  TEST_ASSERT_EQUAL_INT(1, s_starts);
  finish_fetch(log_fetch::Phase::kFailed);
  step(log_store::AutoCapture::kRetryGapMs - 1000);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_starts, "the retry is spaced apart");
  step(1500);
  TEST_ASSERT_EQUAL_INT(2, s_starts);
  finish_fetch(log_fetch::Phase::kDone);  // back to idle
}

static void test_a_fetch_refused_on_the_spot_is_retried_after_the_gap(void) {
  s_start_result = Failure::kCameraActive;
  end_a_match();
  step(log_store::AutoCapture::kSettleMs);
  TEST_ASSERT_EQUAL_INT(1, s_starts);
  step(log_store::AutoCapture::kRetryGapMs - 1000);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_starts, "the retry is spaced apart");
  s_start_result = Failure::kOk;
  step(1500);
  TEST_ASSERT_EQUAL_INT(2, s_starts);
  finish_fetch(log_fetch::Phase::kDone);  // back to idle
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_an_unknown_robot_and_no_devmatch_starts_nothing);
  RUN_TEST(test_the_logexport_trigger_refuses_while_the_robot_is_enabled);
  RUN_TEST(test_the_logexport_trigger_enters_on_a_fresh_true_while_unlocked);
  RUN_TEST(test_the_logexport_trigger_reports_a_marker_failure);
  RUN_TEST(test_the_logsave_trigger_starts_a_fetch_on_a_fresh_true);
  RUN_TEST(test_this_boards_own_logsave_topic_starts_a_fetch);
  RUN_TEST(test_the_logsave_trigger_does_nothing_while_a_fetch_runs);
  RUN_TEST(test_a_held_logsave_true_saves_once);
  RUN_TEST(test_a_logsave_true_during_a_fetch_is_not_saved_for_later);
  RUN_TEST(test_the_logsave_trigger_reports_a_refused_start);
  RUN_TEST(test_a_poll_inside_the_250_ms_window_does_nothing);
  RUN_TEST(test_a_simulated_match_end_starts_one_fetch_after_the_settle_time);
  RUN_TEST(test_no_fetch_starts_after_a_match_when_the_systemcore_does_not_answer);
  RUN_TEST(test_no_capture_starts_while_a_fetch_is_running);
  RUN_TEST(test_a_finished_capture_is_not_repeated_for_the_same_match);
  RUN_TEST(test_a_failed_capture_is_retried_after_the_gap);
  RUN_TEST(test_a_fetch_refused_on_the_spot_is_retried_after_the_gap);
  return UNITY_END();
}
