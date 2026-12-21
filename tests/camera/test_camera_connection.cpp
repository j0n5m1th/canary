// Correctness tests for camera/camera_connection.h: the camera stream's connection lifecycle
// (connect, retry, stall, reported state) and the frames-advancing/stalled tracker NT4CameraStream
// uses to decide when a frozen panel needs the "No signal" overlay. Header-only, so this target
// compiles nothing else.
//
// BEHAVIOR: CAM-DISP-002, CAM-DISP-003, CAM-DISP-004, CAM-DISP-005, CAM-DISP-006, CAM-DISP-007, CAM-DISP-008
// (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "camera/camera_connection.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_no_frames_ever_decoded_is_pending(void) {
  StreamFreshnessTracker tracker;
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kPending),
                        static_cast<int>(tracker.observe(0, 1000)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kPending),
                        static_cast<int>(tracker.observe(0, 100000)));
}

static void test_first_frame_is_live(void) {
  StreamFreshnessTracker tracker;
  tracker.observe(0, 1000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kLive),
                        static_cast<int>(tracker.observe(1, 1500)));
}

static void test_frames_advancing_stays_live(void) {
  StreamFreshnessTracker tracker;
  tracker.observe(1, 1000);
  for (uint32_t i = 2; i <= 50; ++i) {
    TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kLive),
                          static_cast<int>(tracker.observe(i, 1000 + i * 33)));
  }
}

static void test_quiet_but_under_threshold_stays_live(void) {
  StreamFreshnessTracker tracker;
  tracker.observe(10, 1000);
  // Exactly at the threshold is still live -- stalled needs to EXCEED it,
  // matching the connection stall timer's ">" comparison.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kLive),
                        static_cast<int>(tracker.observe(10, 1000 + kStreamStaleAfterMs)));
}

static void test_frames_stopped_past_threshold_is_stalled(void) {
  StreamFreshnessTracker tracker;
  tracker.observe(10, 1000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kStalled),
                        static_cast<int>(tracker.observe(10, 1001 + kStreamStaleAfterMs)));
  // Stays stalled while it remains quiet.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kStalled),
                        static_cast<int>(tracker.observe(10, 1001 + kStreamStaleAfterMs + 60000)));
}

static void test_recovery_from_stalled_is_live_again(void) {
  StreamFreshnessTracker tracker;
  tracker.observe(10, 1000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kStalled),
                        static_cast<int>(tracker.observe(10, 20000)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kLive),
                        static_cast<int>(tracker.observe(11, 20500)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kLive),
                        static_cast<int>(tracker.observe(12, 21000)));
}

static void test_stream_reopened_resets_to_pending(void) {
  // camera_stream_open() zeroes stats.frames_decoded; the tracker must
  // treat the reopened stream like a never-decoded one, even after a
  // long healthy run -- and must not carry the old count forward so the
  // first new frame still reads as progress.
  StreamFreshnessTracker tracker;
  tracker.observe(500, 1000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kPending),
                        static_cast<int>(tracker.observe(0, 5000)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kLive),
                        static_cast<int>(tracker.observe(1, 5500)));
}

static void test_stalled_then_reopened_then_stalled_again(void) {
  StreamFreshnessTracker tracker;
  tracker.observe(40, 1000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kStalled),
                        static_cast<int>(tracker.observe(40, 40000)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kPending),
                        static_cast<int>(tracker.observe(0, 41000)));  // reopened
  tracker.observe(3, 42000);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kStalled),
                        static_cast<int>(tracker.observe(3, 42001 + kStreamStaleAfterMs)));
}

static void test_clock_wrap_does_not_false_stall(void) {
  // now_ms() wraps every ~49.7 days; a wrap between observations of an
  // UNCHANGED frame count must not read as a huge elapsed time (the
  // elapsed check is the only one that uses the clock).
  StreamFreshnessTracker tracker;
  const uint32_t near_wrap = 0xFFFFFFFFu - 500;
  tracker.observe(100, near_wrap);
  // 1000 ms later, wrapped: (near_wrap + 1000) - near_wrap == 1000
  // unsigned, well under the threshold -- still live, not stalled.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(StreamFreshness::kLive),
                        static_cast<int>(tracker.observe(100, near_wrap + 1000)));
}

// --- CameraConnection -------------------------------------------------------------------------

using Poll = CameraConnection::Poll;

static void expect_state(const CameraConnection &c, CameraStreamState state, uint16_t http = 0) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(state), static_cast<int>(c.state()));
  TEST_ASSERT_EQUAL_UINT16(http, c.http_status());
}

static void expect_poll(CameraConnection &c, uint32_t now, Poll want) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(want), static_cast<int>(c.poll(now)));
}

static void test_one_threshold_for_stall_and_staleness(void) {
  TEST_ASSERT_EQUAL_UINT32(3000, kCameraStallMs);
  TEST_ASSERT_EQUAL_UINT32(kCameraStallMs, kStreamStaleAfterMs);
  TEST_ASSERT_EQUAL_UINT32(1000, kCameraRetryMs);
}

static void test_closed_does_nothing(void) {
  CameraConnection c;
  TEST_ASSERT_FALSE(c.is_open());
  expect_poll(c, 5000, Poll::kIdle);
  expect_state(c, CameraStreamState::kClosed);
}

static void test_open_connects_on_next_poll_and_keeps_old_state_until_then(void) {
  CameraConnection c;
  c.open(100);
  TEST_ASSERT_TRUE(c.is_open());
  expect_state(c, CameraStreamState::kClosed);
  expect_poll(c, 100, Poll::kConnectNow);
  c.connecting(100);
  expect_state(c, CameraStreamState::kConnecting);
  expect_poll(c, 101, Poll::kWatching);
}

static void test_refusal_state_survives_a_later_open_until_connecting(void) {
  CameraConnection c;
  c.refuse(CameraStreamState::kBadUrl);
  expect_state(c, CameraStreamState::kBadUrl);
  c.refuse(CameraStreamState::kCore1Busy);
  expect_state(c, CameraStreamState::kCore1Busy);
  expect_poll(c, 0, Poll::kIdle);
  c.open(10);
  expect_state(c, CameraStreamState::kCore1Busy);  // unchanged until the attempt starts
  c.connecting(10);
  expect_state(c, CameraStreamState::kConnecting);
}

static void test_deferred_attempt_retries_after_the_delay_without_changing_state(void) {
  CameraConnection c;
  c.open(0);
  expect_poll(c, 0, Poll::kConnectNow);
  c.connect_deferred(0);  // USB not ready, or no pcb
  expect_state(c, CameraStreamState::kClosed);
  expect_poll(c, kCameraRetryMs - 1, Poll::kIdle);
  expect_poll(c, kCameraRetryMs, Poll::kConnectNow);
}

static void test_failed_tcp_connect_retries_after_the_delay_state_stays_connecting(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(50);
  c.connect_failed(50);
  expect_state(c, CameraStreamState::kConnecting);
  expect_poll(c, 50 + kCameraRetryMs - 1, Poll::kIdle);
  expect_poll(c, 50 + kCameraRetryMs, Poll::kConnectNow);
}

static void test_first_data_makes_it_streaming(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(0);
  expect_state(c, CameraStreamState::kConnecting);
  c.data_ok();
  expect_state(c, CameraStreamState::kStreaming);
  c.data_ok();  // later segments change nothing
  expect_state(c, CameraStreamState::kStreaming);
}

static void test_stall_declared_after_the_threshold_not_at_it(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(1000);
  expect_poll(c, 1000 + kCameraStallMs, Poll::kWatching);  // ">" not ">="
  expect_poll(c, 1000 + kCameraStallMs + 1, Poll::kStalled);
  expect_state(c, CameraStreamState::kRetrying);
  // The next attempt is a retry delay after the stall was declared.
  expect_poll(c, 1000 + kCameraStallMs + 1 + kCameraRetryMs - 1, Poll::kIdle);
  expect_poll(c, 1000 + kCameraStallMs + 1 + kCameraRetryMs, Poll::kConnectNow);
}

static void test_activity_postpones_the_stall(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(0);
  c.activity(2500);
  c.data_ok();
  expect_state(c, CameraStreamState::kStreaming);
  expect_poll(c, 2500 + kCameraStallMs, Poll::kWatching);
  expect_poll(c, 2500 + kCameraStallMs + 1, Poll::kStalled);
}

static void test_stall_is_wrap_safe(void) {
  CameraConnection c;
  const uint32_t near_wrap = 0xFFFFFFFFu - 500;
  c.open(near_wrap);
  c.connecting(near_wrap);
  expect_poll(c, near_wrap + 1000, Poll::kWatching);
  expect_poll(c, near_wrap + kCameraStallMs + 1, Poll::kStalled);
}

static void test_retry_timer_is_wrap_safe(void) {
  CameraConnection c;
  const uint32_t near_wrap = 0xFFFFFFFFu - 500;
  c.open(near_wrap);
  c.connecting(near_wrap);
  c.connection_lost(near_wrap);
  expect_poll(c, near_wrap + kCameraRetryMs - 1, Poll::kIdle);
  expect_poll(c, near_wrap + kCameraRetryMs, Poll::kConnectNow);
}

static void test_connection_lost_while_streaming_retries_and_recovers(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(0);
  c.data_ok();
  c.connection_lost(5000);  // the server closed it, or a tcp error
  expect_state(c, CameraStreamState::kRetrying);
  expect_poll(c, 5000 + kCameraRetryMs - 1, Poll::kIdle);
  expect_poll(c, 5000 + kCameraRetryMs, Poll::kConnectNow);
  c.connecting(6000);
  expect_state(c, CameraStreamState::kConnecting);
  c.data_ok();
  expect_state(c, CameraStreamState::kStreaming);
}

static void test_http_404_reports_the_code_then_recovers(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(0);
  c.activity(100);
  c.http_error(100, 404);
  expect_state(c, CameraStreamState::kHttpError, 404);
  expect_poll(c, 100 + kCameraRetryMs, Poll::kConnectNow);
  c.connecting(1100);  // the code lingers but is only meaningful while kHttpError
  expect_state(c, CameraStreamState::kConnecting, 404);
  c.data_ok();
  expect_state(c, CameraStreamState::kStreaming, 404);
  c.connection_lost(2000);  // a later loss clears it
  expect_state(c, CameraStreamState::kRetrying, 0);
}

static void test_a_second_http_error_replaces_the_first(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(0);
  c.http_error(10, 404);
  c.http_error(20, 503);
  expect_state(c, CameraStreamState::kHttpError, 503);
}

static void test_close_during_a_pending_retry_cancels_it(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(0);
  c.connection_lost(10);
  c.close();
  TEST_ASSERT_FALSE(c.is_open());
  expect_state(c, CameraStreamState::kClosed);
  expect_poll(c, 10 + kCameraRetryMs, Poll::kIdle);
  expect_poll(c, 100000, Poll::kIdle);
}

static void test_close_clears_the_http_status(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(0);
  c.http_error(10, 404);
  c.close();
  expect_state(c, CameraStreamState::kClosed, 0);
}

static void test_events_after_close_change_nothing(void) {
  CameraConnection c;
  c.open(0);
  c.connecting(0);
  c.close();
  c.connection_lost(10);  // a callback racing the close
  c.http_error(10, 500);
  c.data_ok();
  expect_state(c, CameraStreamState::kClosed, 0);
  expect_poll(c, 5000, Poll::kIdle);
}

static void test_close_when_not_open_keeps_a_refusal_reported(void) {
  CameraConnection c;
  c.refuse(CameraStreamState::kBadUrl);
  c.close();
  expect_state(c, CameraStreamState::kBadUrl);
}

static void test_state_text(void) {
  char text[24];
  camera_stream_state_text(CameraStreamState::kHttpError, 404, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("HTTP 404", text);
  camera_stream_state_text(CameraStreamState::kRetrying, 404, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Retrying", text);
  camera_stream_state_text(CameraStreamState::kCore1Busy, 0, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Core1 busy", text);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_one_threshold_for_stall_and_staleness);
  RUN_TEST(test_closed_does_nothing);
  RUN_TEST(test_open_connects_on_next_poll_and_keeps_old_state_until_then);
  RUN_TEST(test_refusal_state_survives_a_later_open_until_connecting);
  RUN_TEST(test_deferred_attempt_retries_after_the_delay_without_changing_state);
  RUN_TEST(test_failed_tcp_connect_retries_after_the_delay_state_stays_connecting);
  RUN_TEST(test_first_data_makes_it_streaming);
  RUN_TEST(test_stall_declared_after_the_threshold_not_at_it);
  RUN_TEST(test_activity_postpones_the_stall);
  RUN_TEST(test_stall_is_wrap_safe);
  RUN_TEST(test_retry_timer_is_wrap_safe);
  RUN_TEST(test_connection_lost_while_streaming_retries_and_recovers);
  RUN_TEST(test_http_404_reports_the_code_then_recovers);
  RUN_TEST(test_a_second_http_error_replaces_the_first);
  RUN_TEST(test_close_during_a_pending_retry_cancels_it);
  RUN_TEST(test_close_clears_the_http_status);
  RUN_TEST(test_events_after_close_change_nothing);
  RUN_TEST(test_close_when_not_open_keeps_a_refusal_reported);
  RUN_TEST(test_state_text);
  RUN_TEST(test_no_frames_ever_decoded_is_pending);
  RUN_TEST(test_first_frame_is_live);
  RUN_TEST(test_frames_advancing_stays_live);
  RUN_TEST(test_quiet_but_under_threshold_stays_live);
  RUN_TEST(test_frames_stopped_past_threshold_is_stalled);
  RUN_TEST(test_recovery_from_stalled_is_live_again);
  RUN_TEST(test_stream_reopened_resets_to_pending);
  RUN_TEST(test_stalled_then_reopened_then_stalled_again);
  RUN_TEST(test_clock_wrap_does_not_false_stall);
  return UNITY_END();
}
