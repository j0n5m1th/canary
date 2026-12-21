// The Systemcore control request (restart robot code / reboot): the exact bytes of one request (the
// greeting and the command frame, in ONE write) and the one-shot session around them -- connect, write,
// linger, finish -- with every failure ending the request. A real Systemcore closes each connection
// about 0.5 s after it opens, so the request cannot wait for a reply first. The lwIP glue
// (systemcore_control_client.cpp) is a thin driver of this and is checked on hardware.
//
// BEHAVIOR: CTRL-001, CTRL-002, CTRL-003 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include <cstdint>

#include "systemcore_control/systemcore_control_session.h"

extern "C" {
#include "unity.h"
}

using namespace systemcore_control;

void setUp() {}
void tearDown() {}

namespace {
// alerts_client_hello (alerts/alerts_protocol.c): the bytes every port-1740 client opens with.
const uint8_t kHello[kHelloBytes] = {0x00, 0x01, 0xfe, 0x00, 0x02, 0x12,
                                     0x00, 0x00, 0x02, 0x1b, 0x02};
}  // namespace

// BEHAVIOR: CTRL-001
static void test_the_command_frames_are_the_ones_the_driver_station_sends(void) {
  uint8_t frame[kFrameBytes] = {};
  TEST_ASSERT_TRUE(build_command_frame(Command::kRestartRobotCode, frame));
  const uint8_t restart[kFrameBytes] = {0x00, 0x02, 0x1b, 0x00};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(restart, frame, kFrameBytes);

  TEST_ASSERT_TRUE(build_command_frame(Command::kReboot, frame));
  const uint8_t reboot[kFrameBytes] = {0x00, 0x02, 0x1b, 0x01};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(reboot, frame, kFrameBytes);

  TEST_ASSERT_FALSE(build_command_frame(static_cast<Command>(7), frame));
}

// BEHAVIOR: CTRL-001
static void test_a_request_is_the_hello_then_the_command_in_one_buffer(void) {
  // Verified against a real Systemcore: this exact 15-byte write restarted the robot
  // program, twice; the hello and the command as separate writes, a second apart, never arrived.
  uint8_t request[kRequestBytes] = {};
  TEST_ASSERT_EQUAL_UINT8(15, kRequestBytes);
  TEST_ASSERT_TRUE(build_request(kHello, Command::kRestartRobotCode, request));
  const uint8_t restart[kRequestBytes] = {0x00, 0x01, 0xfe, 0x00, 0x02, 0x12, 0x00, 0x00,
                                          0x02, 0x1b, 0x02, 0x00, 0x02, 0x1b, 0x00};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(restart, request, kRequestBytes);

  TEST_ASSERT_TRUE(build_request(kHello, Command::kReboot, request));
  TEST_ASSERT_EQUAL_UINT8(0x01, request[kRequestBytes - 1]);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kHello, request, kHelloBytes);

  TEST_ASSERT_FALSE(build_request(nullptr, Command::kReboot, request));
  TEST_ASSERT_FALSE(build_request(kHello, static_cast<Command>(9), request));
}

// BEHAVIOR: CTRL-002
static void test_the_request_is_written_at_once_and_lingers_before_the_close(void) {
  Session session;
  TEST_ASSERT_EQUAL(State::kIdle, session.state());
  TEST_ASSERT_TRUE(session.begin(1000));
  TEST_ASSERT_EQUAL(State::kConnecting, session.state());
  TEST_ASSERT_TRUE(session.running());

  session.on_request_written(1040);  // the connection opened and the whole request went out
  TEST_ASSERT_EQUAL(State::kSending, session.state());
  TEST_ASSERT_FALSE(session.tick(1040 + kLingerMs - 1));
  TEST_ASSERT_TRUE(session.tick(1040 + kLingerMs));
  TEST_ASSERT_EQUAL(State::kDone, session.state());
  TEST_ASSERT_EQUAL(Failure::kOk, session.failure());
  TEST_ASSERT_FALSE(session.running());
}

// BEHAVIOR: CTRL-002
static void test_the_systemcore_closing_after_the_write_is_the_normal_end(void) {
  // A real Systemcore closes every connection about 0.5 s after it opens: after the request was
  // written that is success, not a failure (the regression was a client that waited a second first).
  Session session;
  session.begin(0);
  session.on_request_written(30);
  session.on_closed();
  TEST_ASSERT_EQUAL(State::kDone, session.state());
  TEST_ASSERT_EQUAL(Failure::kOk, session.failure());
}

// BEHAVIOR: CTRL-003
static void test_a_failed_connect_ends_the_request(void) {
  Session session;
  session.begin(0);
  session.on_error(Failure::kConnectFailed);
  TEST_ASSERT_EQUAL(State::kFailed, session.state());
  TEST_ASSERT_EQUAL(Failure::kConnectFailed, session.failure());
  TEST_ASSERT_FALSE(session.running());
}

// BEHAVIOR: CTRL-003
static void test_a_close_before_the_request_is_written_is_a_failure(void) {
  Session session;
  session.begin(0);
  session.on_closed();
  TEST_ASSERT_EQUAL(State::kFailed, session.state());
  TEST_ASSERT_EQUAL(Failure::kConnectFailed, session.failure());
}

// BEHAVIOR: CTRL-003
static void test_an_error_after_the_request_is_written_is_still_a_success(void) {
  // A reboot kills the connection: the reset that follows must not be reported as a failure.
  Session session;
  session.begin(0);
  session.on_request_written(10);
  session.on_error(Failure::kConnectFailed);
  TEST_ASSERT_EQUAL(State::kSending, session.state());
  session.tick(10 + kLingerMs);
  TEST_ASSERT_EQUAL(State::kDone, session.state());
}

// BEHAVIOR: CTRL-003
static void test_a_write_failure_ends_the_request(void) {
  Session session;
  session.begin(0);
  session.on_request_write_failed();
  TEST_ASSERT_EQUAL(State::kFailed, session.state());
  TEST_ASSERT_EQUAL(Failure::kWriteFailed, session.failure());
}

// BEHAVIOR: CTRL-003
static void test_a_request_that_never_connects_times_out(void) {
  Session session;
  session.begin(5000);
  TEST_ASSERT_FALSE(session.tick(5000 + kTimeoutMs - 1));
  TEST_ASSERT_TRUE(session.tick(5000 + kTimeoutMs));
  TEST_ASSERT_EQUAL(State::kFailed, session.state());
  TEST_ASSERT_EQUAL(Failure::kTimedOut, session.failure());
}

// BEHAVIOR: CTRL-003
static void test_only_one_request_runs_at_a_time(void) {
  Session session;
  TEST_ASSERT_TRUE(session.begin(0));
  TEST_ASSERT_FALSE(session.begin(10));
  session.on_error(Failure::kConnectFailed);
  // A finished request (even a failed one) can be followed by a new one, which starts clean.
  TEST_ASSERT_TRUE(session.begin(20));
  TEST_ASSERT_EQUAL(State::kConnecting, session.state());
  TEST_ASSERT_EQUAL(Failure::kOk, session.failure());
}

// BEHAVIOR: CTRL-003
static void test_the_timing_survives_the_millisecond_counter_wrapping(void) {
  Session session;
  const uint32_t start = 0xFFFFFF00u;
  session.begin(start);
  session.on_request_written(start + 20);
  TEST_ASSERT_TRUE(session.tick(start + 20 + kLingerMs));  // wraps past zero
  TEST_ASSERT_EQUAL(State::kDone, session.state());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_command_frames_are_the_ones_the_driver_station_sends);
  RUN_TEST(test_a_request_is_the_hello_then_the_command_in_one_buffer);
  RUN_TEST(test_the_request_is_written_at_once_and_lingers_before_the_close);
  RUN_TEST(test_the_systemcore_closing_after_the_write_is_the_normal_end);
  RUN_TEST(test_a_failed_connect_ends_the_request);
  RUN_TEST(test_a_close_before_the_request_is_written_is_a_failure);
  RUN_TEST(test_an_error_after_the_request_is_written_is_still_a_success);
  RUN_TEST(test_a_write_failure_ends_the_request);
  RUN_TEST(test_a_request_that_never_connects_times_out);
  RUN_TEST(test_only_one_request_runs_at_a_time);
  RUN_TEST(test_the_timing_survives_the_millisecond_counter_wrapping);
  return UNITY_END();
}
