#include "poll_rate_limiter.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_first_call_is_always_ready(void) {
  PollRateLimiter limiter(100);
  TEST_ASSERT_TRUE(limiter.ready(12345));
}

static void test_second_call_before_interval_elapses_is_not_ready(void) {
  PollRateLimiter limiter(100);
  TEST_ASSERT_TRUE(limiter.ready(1000));
  TEST_ASSERT_FALSE(limiter.ready(1050));
  TEST_ASSERT_FALSE(limiter.ready(1099));
}

static void test_ready_again_once_interval_elapses(void) {
  PollRateLimiter limiter(100);
  TEST_ASSERT_TRUE(limiter.ready(1000));
  TEST_ASSERT_TRUE(limiter.ready(1100));
}

static void test_baseline_resets_from_the_call_that_actually_fired(void) {
  // Not from wall-clock multiples of interval_ms -- a call at 1100 that
  // fires resets the baseline to 1100, so the next one isn't ready
  // again until 1200, not 1200 rounded from the *original* 1000.
  PollRateLimiter limiter(100);
  TEST_ASSERT_TRUE(limiter.ready(1000));
  TEST_ASSERT_TRUE(limiter.ready(1150));   // fires late, resets baseline to 1150
  TEST_ASSERT_FALSE(limiter.ready(1200));  // only 50ms since the 1150 baseline
  TEST_ASSERT_TRUE(limiter.ready(1250));
}

static void test_zero_interval_is_ready_every_call(void) {
  PollRateLimiter limiter(0);
  TEST_ASSERT_TRUE(limiter.ready(1000));
  TEST_ASSERT_TRUE(limiter.ready(1000));
  TEST_ASSERT_TRUE(limiter.ready(1001));
}

static void test_change_after_a_quiet_spell_fires_immediately(void) {
  PollRateLimiter limiter(200);
  TEST_ASSERT_TRUE(limiter.ready_on_change(1000, 5));   // first call
  TEST_ASSERT_FALSE(limiter.ready_on_change(1100, 5));  // unchanged
  TEST_ASSERT_TRUE(limiter.ready_on_change(1337, 6));   // changed, 337 ms since baseline
  TEST_ASSERT_FALSE(limiter.ready_on_change(1338, 6));
}

static void test_fast_changes_are_coalesced_to_one_per_interval(void) {
  PollRateLimiter limiter(200);
  TEST_ASSERT_TRUE(limiter.ready_on_change(1000, 1));
  uint32_t fires = 0;
  for (uint32_t t = 1001; t <= 2000; ++t) {
    if (limiter.ready_on_change(t, t))
      ++fires;  // changes every ms
  }
  TEST_ASSERT_EQUAL_UINT32(5, fires);  // 1200, 1400, ..., 2000
}

static void test_throttled_change_fires_once_the_interval_passes(void) {
  PollRateLimiter limiter(200);
  TEST_ASSERT_TRUE(limiter.ready_on_change(1000, 1));
  TEST_ASSERT_FALSE(limiter.ready_on_change(1050, 2));  // pending
  TEST_ASSERT_FALSE(limiter.ready_on_change(1199, 2));
  TEST_ASSERT_TRUE(limiter.ready_on_change(1200, 2));  // trailing edge
}

static void test_first_value_after_none_fires_at_once(void) {
  PollRateLimiter limiter(200);
  TEST_ASSERT_TRUE(limiter.ready_on_change(1000, 0));  // no value yet
  TEST_ASSERT_TRUE(limiter.ready_on_change(1010, 1));  // value arrives
}

static void test_unchanged_value_is_refreshed_slowly_without_moving_the_baseline(void) {
  PollRateLimiter limiter(200);
  TEST_ASSERT_TRUE(limiter.ready_on_change(1000, 1));
  TEST_ASSERT_FALSE(limiter.ready_on_change(1999, 1));
  TEST_ASSERT_TRUE(limiter.ready_on_change(2000, 1));  // idle refresh
  TEST_ASSERT_TRUE(limiter.ready_on_change(2001, 2));  // a change is not delayed by it
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_first_call_is_always_ready);
  RUN_TEST(test_second_call_before_interval_elapses_is_not_ready);
  RUN_TEST(test_ready_again_once_interval_elapses);
  RUN_TEST(test_baseline_resets_from_the_call_that_actually_fired);
  RUN_TEST(test_zero_interval_is_ready_every_call);
  RUN_TEST(test_change_after_a_quiet_spell_fires_immediately);
  RUN_TEST(test_fast_changes_are_coalesced_to_one_per_interval);
  RUN_TEST(test_throttled_change_fires_once_the_interval_passes);
  RUN_TEST(test_first_value_after_none_fires_at_once);
  RUN_TEST(test_unchanged_value_is_refreshed_slowly_without_moving_the_baseline);
  return UNITY_END();
}
