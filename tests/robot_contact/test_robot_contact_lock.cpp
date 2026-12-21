// When the board must be read-only: while the robot is enabled, and while it cannot be told apart
// from an enabled one. Pure, no NT4.
//
// BEHAVIOR: DISP-020 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "robot_contact/robot_contact_lock.h"

extern "C" {
#include "unity.h"
}

using namespace robot_contact;

namespace {

RobotState known(bool enabled) {
  RobotState state;
  state.known = true;
  state.enabled = enabled;
  return state;
}

const RobotState kUnknown;

}  // namespace

void setUp() {}
void tearDown() {}

static void test_a_fresh_board_with_no_connection_is_unlocked(void) {
  RobotContactLock lock;
  TEST_ASSERT_FALSE(lock.update(1000, false, kUnknown));
}

static void test_an_enabled_robot_locks_and_a_disabled_one_unlocks(void) {
  RobotContactLock lock;
  TEST_ASSERT_FALSE(lock.update(100, true, known(false)));
  TEST_ASSERT_TRUE(lock.update(200, true, known(true)));
  TEST_ASSERT_TRUE(lock.locked());
  TEST_ASSERT_FALSE(lock.update(300, true, known(false)));
  TEST_ASSERT_FALSE(lock.locked());
}

static void test_a_connection_whose_control_word_has_not_arrived_is_locked_then_unlocks(void) {
  RobotContactLock lock;
  TEST_ASSERT_TRUE(lock.update(10000, true, kUnknown));
  TEST_ASSERT_TRUE(lock.update(10000 + kUnknownGraceMs - 1, true, kUnknown));
  TEST_ASSERT_FALSE(lock.update(10000 + kUnknownGraceMs, true, kUnknown));
}

static void test_a_late_control_word_decides_the_lock_either_way(void) {
  RobotContactLock disabled;
  TEST_ASSERT_TRUE(disabled.update(50, true, kUnknown));
  TEST_ASSERT_FALSE(disabled.update(60, true, known(false)));

  RobotContactLock enabled;
  TEST_ASSERT_TRUE(enabled.update(50, true, kUnknown));
  TEST_ASSERT_TRUE(enabled.update(60, true, known(true)));
  // An enabled robot stays locked however long ago the connection opened.
  TEST_ASSERT_TRUE(enabled.update(60 + 10 * kUnknownGraceMs, true, known(true)));
}

static void test_losing_the_connection_during_an_enabled_robot_keeps_the_lock_for_a_while(void) {
  RobotContactLock lock;
  TEST_ASSERT_TRUE(lock.update(1000, true, known(true)));
  TEST_ASSERT_TRUE(lock.update(1250, false, kUnknown));
  TEST_ASSERT_TRUE(lock.update(1000 + kHoldAfterEnabledMs - 1, false, kUnknown));
  TEST_ASSERT_FALSE(lock.update(1000 + kHoldAfterEnabledMs, false, kUnknown));
}

static void test_losing_the_connection_to_a_disabled_robot_unlocks_at_once(void) {
  RobotContactLock lock;
  TEST_ASSERT_FALSE(lock.update(1000, true, known(false)));
  TEST_ASSERT_FALSE(lock.update(1250, false, kUnknown));
}

static void test_a_reconnect_starts_the_unknown_grace_over(void) {
  RobotContactLock lock;
  TEST_ASSERT_FALSE(lock.update(0, true, known(false)));
  TEST_ASSERT_FALSE(lock.update(100, false, kUnknown));
  TEST_ASSERT_TRUE(lock.update(20000, true, kUnknown));
  TEST_ASSERT_FALSE(lock.update(20000 + kUnknownGraceMs, true, kUnknown));
}

static void test_the_millisecond_clock_wrapping_does_not_unlock_early(void) {
  RobotContactLock lock;
  const uint32_t near_wrap = 0xFFFFFFFFu - 100u;
  TEST_ASSERT_TRUE(lock.update(near_wrap, true, known(true)));
  TEST_ASSERT_TRUE(lock.update(near_wrap + 5000u, false, kUnknown));  // wrapped past zero
  TEST_ASSERT_FALSE(lock.update(near_wrap + kHoldAfterEnabledMs, false, kUnknown));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_fresh_board_with_no_connection_is_unlocked);
  RUN_TEST(test_an_enabled_robot_locks_and_a_disabled_one_unlocks);
  RUN_TEST(test_a_connection_whose_control_word_has_not_arrived_is_locked_then_unlocks);
  RUN_TEST(test_a_late_control_word_decides_the_lock_either_way);
  RUN_TEST(test_losing_the_connection_during_an_enabled_robot_keeps_the_lock_for_a_while);
  RUN_TEST(test_losing_the_connection_to_a_disabled_robot_unlocks_at_once);
  RUN_TEST(test_a_reconnect_starts_the_unknown_grace_over);
  RUN_TEST(test_the_millisecond_clock_wrapping_does_not_unlock_early);
  return UNITY_END();
}
