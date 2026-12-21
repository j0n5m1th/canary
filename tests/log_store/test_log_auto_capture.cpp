// When the board saves a support bundle by itself: once, after an FMS match has ended.

#include "log_store/log_auto_capture.h"

extern "C" {
#include "unity.h"
}

using log_store::AutoCapture;

void setUp() {}
void tearDown() {}

static constexpr uint32_t kSettle = AutoCapture::kSettleMs;

// update(known, enabled, fms, answering, busy, now)
static void test_nothing_happens_without_a_match(void) {
  AutoCapture a;
  TEST_ASSERT_FALSE(a.update(true, false, false, true, false, 0));
  TEST_ASSERT_FALSE(a.update(true, false, false, true, false, kSettle * 10));
  // An enabled robot without FMS (a pit test) is not a match.
  TEST_ASSERT_FALSE(a.update(true, true, false, true, false, 100));
  TEST_ASSERT_FALSE(a.update(true, false, false, true, false, 100 + kSettle * 2));
}

static void test_it_fires_once_after_the_robot_stays_disabled_following_a_match(void) {
  AutoCapture a;
  TEST_ASSERT_FALSE(a.update(true, true, true, true, false, 1000));
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, 150000));
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, 150000 + kSettle - 1));
  TEST_ASSERT_TRUE(a.update(true, false, true, true, false, 150000 + kSettle));
  a.on_result(true, 150000 + kSettle + 8000);
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, 150000 + kSettle * 4));
  TEST_ASSERT_FALSE(a.armed());
}

static void test_the_gap_between_autonomous_and_teleop_does_not_fire(void) {
  AutoCapture a;
  a.update(true, true, true, true, false, 0);
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, 15000));  // auto ended
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, 20000));
  TEST_ASSERT_FALSE(a.update(true, true, true, true, false, 25000));   // teleop began
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, 30000));  // match ended
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, 30000 + kSettle - 1));
  TEST_ASSERT_TRUE(a.update(true, false, true, true, false, 30000 + kSettle));
}

static void test_it_waits_for_a_systemcore_and_an_idle_fetcher(void) {
  AutoCapture a;
  a.update(true, true, true, true, false, 0);
  a.update(true, false, true, false, false, 1000);
  TEST_ASSERT_FALSE(
      a.update(true, false, true, false, false, 1000 + kSettle));              // nothing answering
  TEST_ASSERT_FALSE(a.update(true, false, true, true, true, 1000 + kSettle));  // already fetching
  TEST_ASSERT_TRUE(a.update(true, false, true, true, false, 1000 + kSettle));
}

static void test_an_unknown_robot_state_never_fires(void) {
  AutoCapture a;
  a.update(true, true, true, true, false, 0);
  TEST_ASSERT_FALSE(a.update(false, false, false, true, false, 1000));
  TEST_ASSERT_FALSE(a.update(false, false, false, true, false, 1000 + kSettle * 3));
}

static void test_a_failed_capture_is_retried_a_few_times_then_dropped(void) {
  AutoCapture a;
  a.update(true, true, true, true, false, 0);
  a.update(true, false, true, true, false, 1000);
  uint32_t t = 1000 + kSettle;
  TEST_ASSERT_TRUE(a.update(true, false, true, true, false, t));
  a.on_result(false, t);
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, t + AutoCapture::kRetryGapMs - 1));
  t += AutoCapture::kRetryGapMs;
  TEST_ASSERT_TRUE(a.update(true, false, true, true, false, t));
  a.on_result(false, t);
  t += AutoCapture::kRetryGapMs;
  TEST_ASSERT_TRUE(a.update(true, false, true, true, false, t));
  a.on_result(false, t);  // the third failure: give up
  t += AutoCapture::kRetryGapMs * 5;
  TEST_ASSERT_FALSE(a.update(true, false, true, true, false, t));
  TEST_ASSERT_FALSE(a.armed());
}

static void test_the_next_match_arms_it_again(void) {
  AutoCapture a;
  a.update(true, true, true, true, false, 0);
  a.update(true, false, true, true, false, 1000);
  TEST_ASSERT_TRUE(a.update(true, false, true, true, false, 1000 + kSettle));
  a.on_result(true, 1000 + kSettle);
  TEST_ASSERT_FALSE(a.armed());
  a.update(true, true, true, true, false, 200000);
  TEST_ASSERT_TRUE(a.armed());
  a.update(true, false, true, true, false, 400000);
  TEST_ASSERT_TRUE(a.update(true, false, true, true, false, 400000 + kSettle));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_happens_without_a_match);
  RUN_TEST(test_it_fires_once_after_the_robot_stays_disabled_following_a_match);
  RUN_TEST(test_the_gap_between_autonomous_and_teleop_does_not_fire);
  RUN_TEST(test_it_waits_for_a_systemcore_and_an_idle_fetcher);
  RUN_TEST(test_an_unknown_robot_state_never_fires);
  RUN_TEST(test_a_failed_capture_is_retried_a_few_times_then_dropped);
  RUN_TEST(test_the_next_match_arms_it_again);
  return UNITY_END();
}
