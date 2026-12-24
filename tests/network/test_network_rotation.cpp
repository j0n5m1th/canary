// network_rotation::Rotation: the boot-time walk through the network candidates. usb_netif.cpp does
// the netif / NT4 work each step asks for; the timing and the locking decision are here.

#include <initializer_list>

#include "network/network_rotation.h"

extern "C" {
#include "unity.h"
}

using network_rotation::kCandidateTimeoutMs;
using network_rotation::kUnlockAfterMs;
using network_rotation::Rotation;
using network_rotation::Step;

void setUp() {}
void tearDown() {}

static void test_first_candidate_waits_out_its_timeout(void) {
  Rotation rotation(3);
  rotation.applied(0, 1000);
  TEST_ASSERT_EQUAL_UINT32(1, rotation.attempts());
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kNone),
                    static_cast<int>(rotation.poll(false, 1000 + kCandidateTimeoutMs - 1)));
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kAdvance),
                    static_cast<int>(rotation.poll(false, 1000 + kCandidateTimeoutMs)));
}

static void test_advance_goes_round_the_list_and_counts_attempts(void) {
  Rotation rotation(3);
  uint32_t now = 0;
  rotation.applied(0, now);
  for (size_t expected : {1u, 2u, 0u, 1u}) {
    now += kCandidateTimeoutMs;
    TEST_ASSERT_EQUAL(static_cast<int>(Step::kAdvance),
                      static_cast<int>(rotation.poll(false, now)));
    TEST_ASSERT_EQUAL_UINT32(expected, rotation.next_index());
    rotation.applied(rotation.next_index(), now);
    TEST_ASSERT_EQUAL_UINT32(expected, rotation.index());
  }
  TEST_ASSERT_EQUAL_UINT32(5, rotation.attempts());
}

static void test_connection_locks_once_and_stops_the_rotation(void) {
  Rotation rotation(3);
  rotation.applied(1, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kLocked), static_cast<int>(rotation.poll(true, 10)));
  TEST_ASSERT_TRUE(rotation.locked());
  // reported once; the deadline passing afterwards, or a short disconnect, changes nothing
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kNone), static_cast<int>(rotation.poll(true, 20)));
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kNone),
                    static_cast<int>(rotation.poll(false, 10 * kCandidateTimeoutMs)));
  TEST_ASSERT_TRUE(rotation.locked());
  TEST_ASSERT_EQUAL_UINT32(1, rotation.index());
}

// A Systemcore reboot can give a still-powered board's adapter another name and address: a lock on
// the old one must not last for ever.
static void test_a_link_down_long_enough_resumes_the_rotation(void) {
  Rotation rotation(3);
  rotation.applied(0, 0);
  rotation.poll(true, 100);
  const uint32_t dropped = 50000;
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kNone), static_cast<int>(rotation.poll(false, dropped)));
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kNone),
                    static_cast<int>(rotation.poll(false, dropped + kUnlockAfterMs - 1)));
  TEST_ASSERT_TRUE(rotation.locked());
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kAdvance),
                    static_cast<int>(rotation.poll(false, dropped + kUnlockAfterMs)));
  TEST_ASSERT_FALSE(rotation.locked());
  TEST_ASSERT_TRUE(rotation.has_connected());
  TEST_ASSERT_EQUAL_UINT32(1, rotation.next_index());
  rotation.applied(1, dropped + kUnlockAfterMs);
  // and it locks again on whichever candidate answers
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kLocked),
                    static_cast<int>(rotation.poll(true, dropped + kUnlockAfterMs + 100)));
  TEST_ASSERT_EQUAL_UINT32(1, rotation.index());
}

static void test_a_reconnect_restarts_the_unlock_time(void) {
  Rotation rotation(3);
  rotation.applied(0, 0);
  rotation.poll(true, 100);
  rotation.poll(false, 1000);
  rotation.poll(true, 1000 + kUnlockAfterMs - 1);
  rotation.poll(false, 1000 + kUnlockAfterMs);
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kNone),
                    static_cast<int>(rotation.poll(false, 1000 + 2 * kUnlockAfterMs - 1)));
  TEST_ASSERT_TRUE(rotation.locked());
}

static void test_connection_just_before_the_deadline_still_locks(void) {
  Rotation rotation(3);
  rotation.applied(0, 0);
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kLocked),
                    static_cast<int>(rotation.poll(true, kCandidateTimeoutMs)));
}

static void test_ms_left_counts_down_then_goes_negative(void) {
  Rotation rotation(3);
  rotation.applied(0, 500);
  TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(kCandidateTimeoutMs), rotation.ms_left(500));
  TEST_ASSERT_EQUAL_INT32(0, rotation.ms_left(500 + kCandidateTimeoutMs));
  TEST_ASSERT_EQUAL_INT32(-250, rotation.ms_left(500 + kCandidateTimeoutMs + 250));
}

static void test_timing_survives_the_32_bit_millisecond_wrap(void) {
  Rotation rotation(2);
  const uint32_t start = 0xFFFFFFFFu - 1000u;  // the deadline lands after the counter wraps
  rotation.applied(0, start);
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kNone),
                    static_cast<int>(rotation.poll(false, start + 100)));
  TEST_ASSERT_EQUAL(static_cast<int>(Step::kAdvance),
                    static_cast<int>(rotation.poll(false, start + kCandidateTimeoutMs)));
}

static void test_a_single_candidate_retries_itself(void) {
  Rotation rotation(1);
  rotation.applied(0, 0);
  TEST_ASSERT_EQUAL_UINT32(0, rotation.next_index());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_first_candidate_waits_out_its_timeout);
  RUN_TEST(test_advance_goes_round_the_list_and_counts_attempts);
  RUN_TEST(test_connection_locks_once_and_stops_the_rotation);
  RUN_TEST(test_a_link_down_long_enough_resumes_the_rotation);
  RUN_TEST(test_a_reconnect_restarts_the_unlock_time);
  RUN_TEST(test_connection_just_before_the_deadline_still_locks);
  RUN_TEST(test_ms_left_counts_down_then_goes_negative);
  RUN_TEST(test_timing_survives_the_32_bit_millisecond_wrap);
  RUN_TEST(test_a_single_candidate_retries_itself);
  return UNITY_END();
}
