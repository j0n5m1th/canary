// src/systemcore_control/systemcore_control_client.cpp, the real file, through the fake lwIP: the
// one-shot request (greeting plus command frame) to TCP port 1740, the Driver Station's one-slot
// channel on the Systemcore.
//
// Nothing here opens a real connection: the "Systemcore" is the fake lwIP peer. The guards that keep
// the board away from port 1740 while a Driver Station is attached or the robot is enabled are
// pinned with the fake robot state.
//
// A case that exposes a firmware bug is written against the correct behavior and is ignored until
// the flag below is 1.

#include <cstdio>
#include <cstring>

#include "alerts/alerts_protocol.h"
#include "robot_contact/robot_contact.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "http_client_fixture.h"
#include "lwip/tcp.h"
#include "systemcore_control/systemcore_control_client.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "unity.h"

#define SERVER_IP_TEXT "10.0.0.2"
#define CONTROL_PORT 1740
#define LINGER_MS systemcore_control::kLingerMs
#define TIMEOUT_MS systemcore_control::kTimeoutMs

using systemcore_control::Command;
using systemcore_control::Failure;
using systemcore_control::State;

static bool s_hub_open;
static const char *s_server_ip;

extern "C" {
const char *nt4_server_ip(void) {
  return s_server_ip;
}
}

// C++ linkage, as declared in the headers.
bool systemcore_diag_hub_open() {
  return s_hub_open;
}

static void poll(void) {
  systemcore_control_poll();
}

// Lets a running request run out (the connect times out at 5 s, a written one lingers 0.5 s), which
// closes its pcb, and forgets the result.
static void finish_any_request(void) {
  fake_clock_advance_ms(TIMEOUT_MS + 1000);
  poll();
  systemcore_control_clear();
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  fake_lwip_reset();
  fake_tusb_reset();
  robot_contact::detail::g_locked = false;
  robot_contact::detail::g_state = robot_contact::RobotState{};
  robot_contact::detail::g_state.known =
      true;  // a robot that is disabled, with no Driver Station attached
  s_hub_open = false;
  s_server_ip = SERVER_IP_TEXT;
}

void tearDown(void) {
  finish_any_request();
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

// A request that has started connecting; returns its pcb. Starting reports success by return value,
// not by absence of a failure in the getter.
static struct tcp_pcb *start(Command command) {
  TEST_ASSERT_EQUAL_INT((int)Failure::kOk, (int)systemcore_control_request(command));
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kConnecting == systemcore_control_state());
  return pcb;
}

static void assert_refused(Failure why) {
  TEST_ASSERT_TRUE(State::kFailed == systemcore_control_state());
  TEST_ASSERT_EQUAL_INT((int)why, (int)systemcore_control_failure());
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
}

// A start refused on the spot: the reason must come back from the call itself, immediately (the getter
// is only for a failure that arrives later, while an exchange runs). The client records it as a failed
// exchange too, which is what the System menu's poll then reports.
static void assert_refused_on_the_spot(Command command, Failure why) {
  TEST_ASSERT_EQUAL_INT((int)why, (int)systemcore_control_request(command));
  assert_refused(why);
}

static void assert_all_consumed(struct tcp_pcb *pcb) {
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
}

// What one request must write: the 11-byte greeting, then 00 02 1b <command>.
static void assert_the_request_bytes(struct tcp_pcb *pcb, uint8_t command_byte) {
  uint8_t sent[64];
  const size_t n = fake_tcp_take_written(pcb, sent, sizeof sent);
  TEST_ASSERT_EQUAL_size_t(15, n);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(alerts_client_hello, sent, 11);
  static const uint8_t kFrame[] = {0x00, 0x02, 0x1b, 0x00};
  uint8_t expected[4];
  memcpy(expected, kFrame, 4);
  expected[3] = command_byte;
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, sent + 11, 4);
}

// ---- the guards in front of port 1740 ----------------------------------------------------------

static void test_a_request_is_refused_without_a_connection_while_the_robot_is_enabled(void) {
  robot_contact::detail::g_locked = true;
  robot_contact::detail::g_state.enabled = true;
  assert_refused_on_the_spot(Command::kRestartRobotCode, Failure::kConnectFailed);
}

// BEHAVIOR: DISP-021
static void test_a_request_is_refused_while_contact_locked_with_an_unknown_robot(void) {
  robot_contact::detail::g_locked = true;  // an unknown robot is treated like an enabled one
  robot_contact::detail::g_state = robot_contact::RobotState{};
  assert_refused_on_the_spot(Command::kReboot, Failure::kConnectFailed);
}

static void test_a_request_is_refused_while_a_driver_station_is_attached(void) {
  robot_contact::detail::g_state.known = true;
  robot_contact::detail::g_state.ds_attached =
      true;  // port 1740 has one slot: a connection would replace the DS's
  assert_refused_on_the_spot(Command::kRestartRobotCode, Failure::kConnectFailed);
  assert_refused_on_the_spot(Command::kReboot, Failure::kConnectFailed);
  systemcore_control_clear();
  robot_contact::detail::g_state.ds_attached = false;
  robot_contact::detail::g_state.fms_attached =
      true;  // not what the backstop checks: only the DS bit and the lock
  TEST_ASSERT_EQUAL_INT((int)Failure::kOk,
                        (int)systemcore_control_request(Command::kRestartRobotCode));
}

static void test_a_request_with_no_server_address_or_no_usb_link_is_refused_without_a_connection(
    void) {
  s_server_ip = "";
  assert_refused_on_the_spot(Command::kReboot, Failure::kNoAddress);

  systemcore_control_clear();
  s_server_ip = "not an address";
  assert_refused_on_the_spot(Command::kReboot, Failure::kNoAddress);

  systemcore_control_clear();
  s_server_ip = SERVER_IP_TEXT;
  fake_tusb_set_ready(0);
  assert_refused_on_the_spot(Command::kReboot, Failure::kNoAddress);
}

static void test_an_unknown_command_is_refused_without_a_connection(void) {
  TEST_ASSERT_EQUAL_INT((int)Failure::kUnknownCommand,
                        (int)systemcore_control_request(static_cast<Command>(9)));
  assert_refused(Failure::kUnknownCommand);
}

static void test_the_action_is_available_only_while_the_hub_is_connected(void) {
  s_hub_open = false;
  TEST_ASSERT_FALSE(systemcore_control_available());
  s_hub_open = true;
  TEST_ASSERT_TRUE(systemcore_control_available());
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());  // asking never connects
}

static void test_polling_alone_never_connects(void) {
  http_advance_polling(poll, 60000, 1000);
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  TEST_ASSERT_TRUE(State::kIdle == systemcore_control_state());
}

// ---- the request -------------------------------------------------------------------------------

static void
test_the_request_connects_to_the_server_on_port_1740_and_writes_the_greeting_and_the_restart_command_in_one_write(
    void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(CONTROL_PORT, port);
  ip4_addr_t expected;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(SERVER_IP_TEXT, &expected));
  TEST_ASSERT_EQUAL_UINT32(expected.addr, addr->addr);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());

  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_output_calls(pcb));
  assert_the_request_bytes(pcb, 0x00);
  TEST_ASSERT_TRUE(State::kSending == systemcore_control_state());
}

static void test_the_reboot_command_has_its_own_request_byte(void) {
  struct tcp_pcb *pcb = start(Command::kReboot);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  assert_the_request_bytes(pcb, 0x01);
}

static void test_the_systemcore_closing_after_the_request_ends_it_successfully_and_frees_the_pcb(
    void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_accept(pcb);
  fake_clock_advance_ms(400);
  fake_tcp_peer_close(pcb);  // the Systemcore's own close, about 0.5 s after it opened
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kDone == systemcore_control_state());
}

static void test_a_close_that_has_to_abort_returns_err_abrt(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_accept(pcb);
  fake_tcp_fail_next_close(ERR_MEM, 1);
  fake_tcp_peer_close(pcb);  // the fake fails the test unless the callback returned ERR_ABRT
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kDone == systemcore_control_state());
}

static void test_a_systemcore_that_stays_open_is_closed_by_the_client_after_500_ms(void) {
  struct tcp_pcb *pcb = start(Command::kReboot);
  fake_tcp_accept(pcb);
  http_advance_polling(poll, LINGER_MS - 1, 50);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kSending == systemcore_control_state());
  http_advance_polling(poll, 1, 1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kDone == systemcore_control_state());
}

static void test_a_linger_close_that_fails_aborts_the_pcb(void) {
  struct tcp_pcb *pcb = start(Command::kReboot);
  fake_tcp_accept(pcb);
  fake_tcp_fail_next_close(ERR_MEM, 1);
  http_advance_polling(poll, LINGER_MS, 50);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kDone == systemcore_control_state());
}

static void test_the_alert_snapshot_is_acknowledged_and_dropped_at_every_segmentation(void) {
  uint8_t snapshot[300];
  for (size_t i = 0; i < sizeof snapshot; ++i) {
    snapshot[i] = (uint8_t)i;
  }
  for (size_t segment = 1; segment <= sizeof snapshot; segment += (segment < 8 ? 1 : 17)) {
    fake_lwip_reset();
    finish_any_request();
    struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
    fake_tcp_accept(pcb);
    TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, snapshot, sizeof snapshot, segment));
    assert_all_consumed(pcb);
    TEST_ASSERT_TRUE(State::kSending == systemcore_control_state());
    fake_tcp_peer_close(pcb);
    TEST_ASSERT_TRUE(State::kDone == systemcore_control_state());
  }
}

static void test_the_snapshot_in_chains_of_small_nodes_is_consumed(void) {
  uint8_t snapshot[300];
  memset(snapshot, 0x5a, sizeof snapshot);
  static const size_t kNodes[] = {1, 13, 256};
  for (size_t i = 0; i < sizeof kNodes / sizeof kNodes[0]; ++i) {
    fake_lwip_reset();
    finish_any_request();
    struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
    fake_tcp_accept(pcb);
    TEST_ASSERT_EQUAL_INT8(ERR_OK,
                           fake_tcp_deliver_chain(pcb, snapshot, sizeof snapshot, 128, kNodes[i]));
    assert_all_consumed(pcb);
    fake_tcp_peer_close(pcb);
  }
}

static void test_a_second_request_while_one_runs_is_refused_and_leaves_the_first_alone(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  // The refusal and its reason come back from the call itself, immediately. The getter knows nothing
  // of it (the first request has not failed): a caller that only consults it, or only later, never
  // learns this request was refused.
  TEST_ASSERT_EQUAL_INT((int)Failure::kAlreadyRunning,
                        (int)systemcore_control_request(Command::kReboot));
  TEST_ASSERT_EQUAL_INT((int)Failure::kOk, (int)systemcore_control_failure());
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_TRUE(State::kConnecting == systemcore_control_state());
  fake_tcp_accept(pcb);
  assert_the_request_bytes(pcb, 0x00);  // still the first command
  TEST_ASSERT_EQUAL_INT((int)Failure::kAlreadyRunning,
                        (int)systemcore_control_request(Command::kReboot));
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_a_finished_request_can_be_followed_by_another_once_cleared(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_accept(pcb);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(State::kDone == systemcore_control_state());
  systemcore_control_clear();
  TEST_ASSERT_TRUE(State::kIdle == systemcore_control_state());
  pcb = start(Command::kReboot);
  fake_tcp_accept(pcb);
  assert_the_request_bytes(pcb, 0x01);
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

// ---- failures ----------------------------------------------------------------------------------

static void test_connect_refused_fails_the_request_and_frees_the_pcb(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_refuse(pcb, ERR_RST);  // the err callback; lwIP has already freed the pcb
  TEST_ASSERT_TRUE(State::kFailed == systemcore_control_state());
  TEST_ASSERT_EQUAL_INT((int)Failure::kConnectFailed, (int)systemcore_control_failure());
}

static void test_a_close_before_the_request_was_written_is_a_failed_connect(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kFailed == systemcore_control_state());
  TEST_ASSERT_EQUAL_INT((int)Failure::kConnectFailed, (int)systemcore_control_failure());
}

static void test_a_reset_after_the_request_was_written_is_still_a_success(void) {
  struct tcp_pcb *pcb = start(Command::kReboot);
  fake_tcp_accept(pcb);
  fake_tcp_peer_reset(pcb);  // the close the Systemcore does anyway (or the reboot itself)
  TEST_ASSERT_TRUE(State::kSending == systemcore_control_state());
  http_advance_polling(poll, LINGER_MS, 50);
  TEST_ASSERT_TRUE(State::kDone == systemcore_control_state());
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_no_answer_to_the_connect_times_out_at_5_seconds_and_closes_the_pcb(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  http_advance_polling(poll, TIMEOUT_MS - 1, 100);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kConnecting == systemcore_control_state());
  http_advance_polling(poll, 1, 1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kFailed == systemcore_control_state());
  TEST_ASSERT_EQUAL_INT((int)Failure::kTimedOut, (int)systemcore_control_failure());
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_a_timeout_whose_close_fails_aborts_the_pcb(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_fail_next_close(ERR_MEM, 1);
  http_advance_polling(poll, TIMEOUT_MS, 100);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_no_free_pcb_fails_the_request_without_crashing(void) {
  fake_lwip_set_pcb_pool(0);
  TEST_ASSERT_EQUAL_INT((int)Failure::kConnectFailed,
                        (int)systemcore_control_request(Command::kRestartRobotCode));
  TEST_ASSERT_TRUE(State::kFailed == systemcore_control_state());
  TEST_ASSERT_EQUAL_INT((int)Failure::kConnectFailed, (int)systemcore_control_failure());
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
}

static void test_a_failing_tcp_connect_aborts_the_pcb_and_fails_the_request(void) {
  fake_tcp_set_connect_result(ERR_RTE);
  TEST_ASSERT_EQUAL_INT((int)Failure::kConnectFailed,
                        (int)systemcore_control_request(Command::kRestartRobotCode));
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_TRUE(fake_tcp_closed(fake_tcp_last_pcb()));
  TEST_ASSERT_TRUE(State::kFailed == systemcore_control_state());
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_a_request_that_cannot_be_written_closes_and_fails_with_write_failed(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kFailed == systemcore_control_state());
  TEST_ASSERT_EQUAL_INT((int)Failure::kWriteFailed, (int)systemcore_control_failure());
}

static void test_a_tcp_output_error_after_a_good_write_is_not_reported_as_a_failed_write(void) {
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  TEST_ASSERT_TRUE_MESSAGE(State::kSending == systemcore_control_state(),
                           "the queued command was reported as a failed write");
}

// ---- the clock ---------------------------------------------------------------------------------

// The session compares uint32 millisecond differences. A request started 1 s before the 2^32 ms wrap
// lingers 0.5 s (before the wrap) and, in a second case, times out 5 s later (after it).
static void test_the_linger_and_the_timeout_survive_the_uint32_clock_wrap(void) {
  http_put_clock_before_wrap(1000);
  struct tcp_pcb *pcb = start(Command::kRestartRobotCode);
  fake_tcp_accept(pcb);
  http_advance_polling(poll, LINGER_MS - 1, 50);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  http_advance_polling(poll, 1, 1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_TRUE(State::kDone == systemcore_control_state());

  systemcore_control_clear();
  http_put_clock_before_wrap(1000);
  pcb = start(Command::kRestartRobotCode);
  http_advance_polling(poll, TIMEOUT_MS - 1, 100);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  http_advance_polling(poll, 1, 1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT((int)Failure::kTimedOut, (int)systemcore_control_failure());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_request_is_refused_without_a_connection_while_the_robot_is_enabled);
  RUN_TEST(test_a_request_is_refused_while_contact_locked_with_an_unknown_robot);
  RUN_TEST(test_a_request_is_refused_while_a_driver_station_is_attached);
  RUN_TEST(test_a_request_with_no_server_address_or_no_usb_link_is_refused_without_a_connection);
  RUN_TEST(test_an_unknown_command_is_refused_without_a_connection);
  RUN_TEST(test_the_action_is_available_only_while_the_hub_is_connected);
  RUN_TEST(test_polling_alone_never_connects);
  RUN_TEST(
      test_the_request_connects_to_the_server_on_port_1740_and_writes_the_greeting_and_the_restart_command_in_one_write);
  RUN_TEST(test_the_reboot_command_has_its_own_request_byte);
  RUN_TEST(test_the_systemcore_closing_after_the_request_ends_it_successfully_and_frees_the_pcb);
  RUN_TEST(test_a_close_that_has_to_abort_returns_err_abrt);
  RUN_TEST(test_a_systemcore_that_stays_open_is_closed_by_the_client_after_500_ms);
  RUN_TEST(test_a_linger_close_that_fails_aborts_the_pcb);
  RUN_TEST(test_the_alert_snapshot_is_acknowledged_and_dropped_at_every_segmentation);
  RUN_TEST(test_the_snapshot_in_chains_of_small_nodes_is_consumed);
  RUN_TEST(test_a_second_request_while_one_runs_is_refused_and_leaves_the_first_alone);
  RUN_TEST(test_a_finished_request_can_be_followed_by_another_once_cleared);
  RUN_TEST(test_connect_refused_fails_the_request_and_frees_the_pcb);
  RUN_TEST(test_a_close_before_the_request_was_written_is_a_failed_connect);
  RUN_TEST(test_a_reset_after_the_request_was_written_is_still_a_success);
  RUN_TEST(test_no_answer_to_the_connect_times_out_at_5_seconds_and_closes_the_pcb);
  RUN_TEST(test_a_timeout_whose_close_fails_aborts_the_pcb);
  RUN_TEST(test_no_free_pcb_fails_the_request_without_crashing);
  RUN_TEST(test_a_failing_tcp_connect_aborts_the_pcb_and_fails_the_request);
  RUN_TEST(test_a_request_that_cannot_be_written_closes_and_fails_with_write_failed);
  RUN_TEST(test_a_tcp_output_error_after_a_good_write_is_not_reported_as_a_failed_write);
  RUN_TEST(test_the_linger_and_the_timeout_survive_the_uint32_clock_wrap);
  return UNITY_END();
}
