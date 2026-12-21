// The Robot-contact module's NT4 side: subscribing to the ControlWord and turning its value (or its
// absence) into the Robot state and the lock, against the NT4 fake. The decode itself is
// test_robot_state and the lock's rules are test_robot_contact_lock; this checks the plumbing
// around them, and the gate and port-1740 answers the rest of the firmware asks.
//
// BEHAVIOR: DISP-014, DISP-020 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "robot_contact/robot_contact.h"

#include <cstring>

#include "fake_networktables_ws.h"
#include "nt4/networktables_ws.h"

extern "C" {
#include "unity.h"
}

using namespace robot_contact;

namespace {

constexpr uint64_t kEnabled = 1ull << 58;
constexpr uint64_t kFms = 1ull << 60;
constexpr uint64_t kDs = 1ull << 61;

void publish_control_word(uint64_t word) {
  uint8_t raw[8];
  std::memcpy(raw, &word, sizeof(raw));
  fake_nt4_set_raw(kControlWordTopic, raw, sizeof(raw));
}

// The poll derives at most every 250 ms by the (fake) clock, which advances 1 ms per call, so poll
// past one tick: whatever the NT4 side holds has been delivered.
void poll_through_a_tick() {
  for (int i = 0; i < 300; ++i) {
    robot_contact_poll();
  }
}

}  // namespace

void setUp() {
  fake_nt4_set_status("Idle");
  fake_nt4_clear_raw();
  detail::g_locked = false;
  detail::g_state = RobotState{};
  robot_contact_poll();
}

void tearDown() {}

static void test_it_subscribes_to_the_control_word_once_and_shares_the_slot(void) {
  const size_t before = fake_nt4_subscription_count();
  robot_contact_init();
  TEST_ASSERT_EQUAL_UINT(before + 1, fake_nt4_subscription_count());
  // The FMS page subscribes the same name: refcounted, so no second slot.
  TEST_ASSERT_TRUE(nt4_subscribe(kControlWordTopic));
  TEST_ASSERT_EQUAL_UINT(before + 1, fake_nt4_subscription_count());
  nt4_unsubscribe(kControlWordTopic);
  TEST_ASSERT_EQUAL_UINT(before + 1, fake_nt4_subscription_count());  // ours is permanent
}

static void test_a_connected_enabled_robot_in_a_match_is_reported(void) {
  fake_nt4_set_status("Connected");
  publish_control_word(kEnabled | kDs | kFms);
  poll_through_a_tick();
  TEST_ASSERT_TRUE(state().known);
  TEST_ASSERT_TRUE(state().enabled);
  TEST_ASSERT_TRUE(state().fms_attached);
  // The Robot-contact lock follows the enabled robot (robot_contact/robot_contact_lock.h).
  TEST_ASSERT_TRUE(locked());
}

static void test_a_connected_disabled_robot_is_reported_disabled(void) {
  fake_nt4_set_status("Connected");
  publish_control_word(kDs);
  poll_through_a_tick();
  TEST_ASSERT_TRUE(state().known);
  TEST_ASSERT_FALSE(state().enabled);
  TEST_ASSERT_FALSE(state().fms_attached);
  TEST_ASSERT_FALSE(locked());
}

static void test_a_change_in_the_robots_state_is_picked_up(void) {
  fake_nt4_set_status("Connected");
  publish_control_word(kDs);
  poll_through_a_tick();
  TEST_ASSERT_FALSE(state().enabled);
  TEST_ASSERT_FALSE(locked());
  publish_control_word(kEnabled | kDs);
  poll_through_a_tick();
  TEST_ASSERT_TRUE(state().enabled);
  TEST_ASSERT_TRUE(locked());
  publish_control_word(kDs);
  poll_through_a_tick();
  TEST_ASSERT_FALSE(locked());
  publish_control_word(kEnabled | kDs);  // leave it enabled for the next test
  poll_through_a_tick();
}

static void test_while_not_connected_the_robot_is_unknown_even_if_a_stale_value_remains(void) {
  // A topic's last value survives an NT4 disconnect; it must not be trusted.
  publish_control_word(kEnabled | kDs | kFms);
  fake_nt4_set_status("Idle");
  poll_through_a_tick();
  TEST_ASSERT_FALSE(state().known);
  TEST_ASSERT_FALSE(state().enabled);
  TEST_ASSERT_FALSE(state().fms_attached);
  // ...but a connection that drops under an ENABLED robot is not a disabled robot: still locked.
  TEST_ASSERT_TRUE(locked());
}

static void test_a_cached_value_is_not_trusted_after_a_reconnect_until_it_is_stored_again(void) {
  fake_nt4_set_status("Connected");
  publish_control_word(kDs);  // disabled
  poll_through_a_tick();
  TEST_ASSERT_TRUE(state().known);
  TEST_ASSERT_FALSE(locked());

  // The link drops and comes back. The topic still holds the old (disabled) word, but the robot may
  // have enabled meanwhile: it is unknown, so the lock holds, until the word is stored again.
  fake_nt4_set_status("Idle");
  poll_through_a_tick();
  fake_nt4_set_status("Connected");
  poll_through_a_tick();
  TEST_ASSERT_FALSE(state().known);
  TEST_ASSERT_TRUE(locked());

  publish_control_word(kEnabled | kDs);  // the fresh value arrives
  poll_through_a_tick();
  TEST_ASSERT_TRUE(state().known);
  TEST_ASSERT_TRUE(state().enabled);
  TEST_ASSERT_TRUE(locked());
}

static void test_the_lock_is_evaluated_as_soon_as_the_connection_comes_up(void) {
  fake_nt4_set_status("Idle");
  robot_contact_poll();  // this pass uses up the read-rate tick
  fake_nt4_set_status("Connected");
  robot_contact_poll();  // the very next call, well inside the 250 ms tick
  TEST_ASSERT_TRUE_MESSAGE(locked(), "the robot is unknown: locked from the first pass");
}

static void test_connected_but_no_value_yet_is_unknown(void) {
  fake_nt4_set_status("Connected");
  poll_through_a_tick();
  TEST_ASSERT_FALSE(state().known);
  TEST_ASSERT_FALSE(state().enabled);
  // Not yet known, so treated as possibly enabled (the grace after connecting).
  TEST_ASSERT_TRUE(locked());
}

static void test_a_malformed_short_value_is_unknown(void) {
  fake_nt4_set_status("Connected");
  const uint8_t short_value[3] = {0xFF, 0xFF, 0xFF};
  fake_nt4_set_raw(kControlWordTopic, short_value, sizeof(short_value));
  poll_through_a_tick();
  TEST_ASSERT_FALSE(state().known);
}

// Polls until the next read of the ControlWord topic; returns how many calls that took (the fake
// clock advances 1 ms per call).
static int calls_until_the_next_read(void) {
  const unsigned before = fake_nt4_raw_ref_read_count();
  int calls = 0;
  while (fake_nt4_raw_ref_read_count() == before && calls < 2000) {
    robot_contact_poll();
    ++calls;
  }
  return calls;
}

static void test_it_reads_at_a_modest_rate_not_every_call(void) {
  fake_nt4_set_status("Connected");
  publish_control_word(kDs);
  poll_through_a_tick();
  calls_until_the_next_read();  // line up on a tick
  TEST_ASSERT_GREATER_OR_EQUAL_INT_MESSAGE(240, calls_until_the_next_read(),
                                           "polling faster than every 250 ms");
}

static void test_the_gate_and_the_port_1740_answer_follow_the_lock_and_the_driver_station(void) {
  fake_nt4_set_status("Connected");
  publish_control_word(kDs);  // a disabled robot with a Driver Station attached
  poll_through_a_tick();
  TEST_ASSERT_TRUE(may_contact_robot());
  TEST_ASSERT_TRUE(driver_station_attached(state()));
  TEST_ASSERT_FALSE_MESSAGE(may_use_port_1740(), "port 1740 is the Driver Station's one slot");

  publish_control_word(0);  // the Driver Station is gone: unlocked, and the port is free
  poll_through_a_tick();
  TEST_ASSERT_TRUE(may_contact_robot());
  TEST_ASSERT_FALSE(driver_station_attached(state()));
  TEST_ASSERT_TRUE(may_use_port_1740());

  publish_control_word(kEnabled | kDs);
  poll_through_a_tick();
  TEST_ASSERT_FALSE(may_contact_robot());
  TEST_ASSERT_FALSE(may_use_port_1740());
  TEST_ASSERT_FALSE_MESSAGE(driver_station_attached(RobotState{}),
                            "an unknown robot has no Driver Station");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_it_subscribes_to_the_control_word_once_and_shares_the_slot);
  RUN_TEST(test_a_connected_enabled_robot_in_a_match_is_reported);
  RUN_TEST(test_a_connected_disabled_robot_is_reported_disabled);
  RUN_TEST(test_a_change_in_the_robots_state_is_picked_up);
  RUN_TEST(test_while_not_connected_the_robot_is_unknown_even_if_a_stale_value_remains);
  RUN_TEST(test_a_cached_value_is_not_trusted_after_a_reconnect_until_it_is_stored_again);
  RUN_TEST(test_the_lock_is_evaluated_as_soon_as_the_connection_comes_up);
  RUN_TEST(test_connected_but_no_value_yet_is_unknown);
  RUN_TEST(test_a_malformed_short_value_is_unknown);
  RUN_TEST(test_it_reads_at_a_modest_rate_not_every_call);
  RUN_TEST(test_the_gate_and_the_port_1740_answer_follow_the_lock_and_the_driver_station);
  return UNITY_END();
}
