// BEHAVIOR: BOOT-005 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "boot_trace_policy.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_during_boot_every_mark_feeds_the_watchdog(void) {
  boot_trace_feed_state_t state = {false};
  // Each boot stage ends in a mark, and each must feed: that is what gives each stage its own
  // 4 s allowance instead of the whole boot sharing one.
  for (int stage = 0; stage < 40; ++stage) {
    TEST_ASSERT_TRUE(boot_trace_mark_should_feed(&state));
  }
}

static void test_once_the_main_loop_runs_marks_stop_feeding_it(void) {
  boot_trace_feed_state_t state = {false};
  boot_trace_note_main_loop_started(&state);
  // canary_usb_task() feeds it every iteration from here; the many hot-loop marks must not
  // each cost a peripheral write.
  for (int mark = 0; mark < 1000; ++mark) {
    TEST_ASSERT_FALSE(boot_trace_mark_should_feed(&state));
  }
}

static void test_a_new_boot_state_feeds_and_starting_is_one_way(void) {
  boot_trace_feed_state_t fresh = {false};
  TEST_ASSERT_TRUE(boot_trace_mark_should_feed(&fresh));

  boot_trace_feed_state_t state = {false};
  boot_trace_note_main_loop_started(&state);
  boot_trace_note_main_loop_started(&state);  // calling it again changes nothing
  TEST_ASSERT_FALSE(boot_trace_mark_should_feed(&state));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_during_boot_every_mark_feeds_the_watchdog);
  RUN_TEST(test_once_the_main_loop_runs_marks_stop_feeding_it);
  RUN_TEST(test_a_new_boot_state_feeds_and_starting_is_one_way);
  return UNITY_END();
}
