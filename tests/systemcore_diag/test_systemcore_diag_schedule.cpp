// BEHAVIOR: SYSDIAG-001 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "systemcore_diag_schedule.h"

extern "C" {
#include "unity.h"
}

using systemcore_diag_schedule::HubAction;
using systemcore_diag_schedule::HubState;

void setUp() {}
void tearDown() {}

static void test_deadline_boundary(void) {
  TEST_ASSERT_FALSE(systemcore_diag_schedule::deadline_due(1));
  TEST_ASSERT_TRUE(systemcore_diag_schedule::deadline_due(0));
  TEST_ASSERT_TRUE(systemcore_diag_schedule::deadline_due(-1));
}

static void test_reached_is_wrap_safe(void) {
  using systemcore_diag_schedule::reached;
  TEST_ASSERT_FALSE(reached(999, 1000));
  TEST_ASSERT_TRUE(reached(1000, 1000));
  TEST_ASSERT_TRUE(reached(1001, 1000));
  const uint32_t at = 0xFFFFFFFFu - 5u;  // a deadline set just before the wrap
  TEST_ASSERT_FALSE(reached(at - 1u, at));
  TEST_ASSERT_TRUE(reached(at + 10u, at));  // now past zero
}

static void test_hub_ping_is_due_exactly_at_the_interval(void) {
  using systemcore_diag_schedule::hub_ping_due;
  TEST_ASSERT_FALSE(hub_ping_due(1000, 1000));
  TEST_ASSERT_FALSE(hub_ping_due(30999, 1000));
  TEST_ASSERT_TRUE(hub_ping_due(31000, 1000));
  TEST_ASSERT_TRUE(hub_ping_due(90000, 1000));
}

// uptime_ms() wraps every 2^32 ms: the comparison must hold with the last stamp before the wrap
// and now after it, and not fire early or at once.
static void test_hub_ping_is_wrap_safe(void) {
  using systemcore_diag_schedule::hub_ping_due;
  const uint32_t last = 0xFFFFFFFFu - 10000u;  // 10 s before the wrap
  TEST_ASSERT_FALSE(hub_ping_due(last + 29999u, last));
  TEST_ASSERT_TRUE(hub_ping_due(last + 30000u, last));
}

// Only the connecting state has this deadline, exactly at 10 s, and across the uint32 wrap.
static void test_hub_connect_timeout_applies_only_to_connecting_and_is_wrap_safe(void) {
  using systemcore_diag_schedule::hub_connect_timed_out;
  TEST_ASSERT_EQUAL_UINT32(10000, systemcore_diag_schedule::kHubConnectTimeoutMs);
  TEST_ASSERT_FALSE(hub_connect_timed_out(HubState::kConnecting, 10999, 1000));
  TEST_ASSERT_TRUE(hub_connect_timed_out(HubState::kConnecting, 11000, 1000));
  TEST_ASSERT_FALSE(hub_connect_timed_out(HubState::kWaitHttp, 99000, 1000));
  TEST_ASSERT_FALSE(hub_connect_timed_out(HubState::kOpen, 99000, 1000));
  TEST_ASSERT_FALSE(hub_connect_timed_out(HubState::kRetry, 99000, 1000));
  TEST_ASSERT_FALSE(hub_connect_timed_out(HubState::kIdle, 99000, 1000));
  const uint32_t since = 0xFFFFFFFFu - 5000u;
  TEST_ASSERT_FALSE(hub_connect_timed_out(HubState::kConnecting, since + 9999u, since));
  TEST_ASSERT_TRUE(hub_connect_timed_out(HubState::kConnecting, since + 10000u, since));
}

static void test_phonehome_reply_accepted_only_from_the_server(void) {
  TEST_ASSERT_TRUE(systemcore_diag_schedule::phonehome_reply_source_ok(0x0100000au, 0x0100000au));
  TEST_ASSERT_FALSE(systemcore_diag_schedule::phonehome_reply_source_ok(0x0200000au, 0x0100000au));
  TEST_ASSERT_FALSE(systemcore_diag_schedule::phonehome_reply_source_ok(0, 0));
  TEST_ASSERT_FALSE(systemcore_diag_schedule::phonehome_reply_source_ok(0x0100000au, 0));
}

static void test_hub_waits_for_primary_nt4_connection(void) {
  TEST_ASSERT_EQUAL_INT(HubAction::kWait,
                        systemcore_diag_schedule::hub_poll_action(false, HubState::kIdle, true));
  TEST_ASSERT_EQUAL_INT(HubAction::kReturnToIdle,
                        systemcore_diag_schedule::hub_poll_action(false, HubState::kOpen, true));
}

static void test_hub_connects_when_idle_or_retry_is_due(void) {
  TEST_ASSERT_EQUAL_INT(HubAction::kBeginConnect,
                        systemcore_diag_schedule::hub_poll_action(true, HubState::kIdle, false));
  TEST_ASSERT_EQUAL_INT(HubAction::kWait,
                        systemcore_diag_schedule::hub_poll_action(true, HubState::kRetry, false));
  TEST_ASSERT_EQUAL_INT(HubAction::kBeginConnect,
                        systemcore_diag_schedule::hub_poll_action(true, HubState::kRetry, true));
}

static void test_a_failed_attempt_waits_out_the_back_off_instead_of_retrying_every_poll(void) {
  const HubState parked = systemcore_diag_schedule::state_after_failed_attempt();
  // Parked in kIdle it would begin again immediately, on every poll; it must wait for the deadline.
  TEST_ASSERT_EQUAL_INT(HubAction::kBeginConnect,
                        systemcore_diag_schedule::hub_poll_action(true, HubState::kIdle, false));
  TEST_ASSERT_TRUE(parked != HubState::kIdle);
  TEST_ASSERT_EQUAL_INT(HubAction::kWait,
                        systemcore_diag_schedule::hub_poll_action(true, parked, false));
  TEST_ASSERT_EQUAL_INT(HubAction::kBeginConnect,
                        systemcore_diag_schedule::hub_poll_action(true, parked, true));
}

static void test_active_handshake_and_open_states_are_callback_driven(void) {
  TEST_ASSERT_EQUAL_INT(HubAction::kWait, systemcore_diag_schedule::hub_poll_action(
                                              true, HubState::kConnecting, true));
  TEST_ASSERT_EQUAL_INT(HubAction::kWait,
                        systemcore_diag_schedule::hub_poll_action(true, HubState::kWaitHttp, true));
  TEST_ASSERT_EQUAL_INT(HubAction::kWait,
                        systemcore_diag_schedule::hub_poll_action(true, HubState::kOpen, true));
}

static void test_client_intervals_remain_explicit(void) {
  TEST_ASSERT_EQUAL_UINT32(5000, systemcore_diag_schedule::kPhonehomeIntervalMs);
  TEST_ASSERT_EQUAL_UINT32(3000, systemcore_diag_schedule::kHubRetryMs);
  TEST_ASSERT_EQUAL_UINT32(4000, systemcore_diag_schedule::kDiagnosticsLogIntervalMs);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_reached_is_wrap_safe);
  RUN_TEST(test_hub_ping_is_due_exactly_at_the_interval);
  RUN_TEST(test_hub_ping_is_wrap_safe);
  RUN_TEST(test_hub_connect_timeout_applies_only_to_connecting_and_is_wrap_safe);
  RUN_TEST(test_deadline_boundary);
  RUN_TEST(test_phonehome_reply_accepted_only_from_the_server);
  RUN_TEST(test_hub_waits_for_primary_nt4_connection);
  RUN_TEST(test_hub_connects_when_idle_or_retry_is_due);
  RUN_TEST(test_a_failed_attempt_waits_out_the_back_off_instead_of_retrying_every_poll);
  RUN_TEST(test_active_handshake_and_open_states_are_callback_driven);
  RUN_TEST(test_client_intervals_remain_explicit);
  return UNITY_END();
}
