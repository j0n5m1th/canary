// When a /Canary/BootselMode value reboots the board. The board only subscribes to the
// topic, so a `true` already there as a connection opens must not send the next boot straight
// back into BOOTSEL.
// BEHAVIOR: BOOT-006 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "bootsel/bootsel_trigger_policy.h"

extern "C" {
#include "unity.h"
}

using bootsel_trigger::kConnectGraceMs;
using bootsel_trigger::Policy;

void setUp() {}
void tearDown() {}

static void test_a_true_written_after_the_grace_window_reboots(void) {
  Policy p;
  TEST_ASSERT_FALSE(p.update(true, false, false, 0));
  TEST_ASSERT_FALSE(p.update(true, true, false, kConnectGraceMs + 100));
  TEST_ASSERT_TRUE(p.update(true, true, true, kConnectGraceMs + 200));
}

static void test_a_true_that_arrives_with_the_connect_burst_is_ignored(void) {
  Policy p;
  TEST_ASSERT_FALSE(p.update(true, false, false, 1000));
  TEST_ASSERT_FALSE(p.update(true, true, true, 1050));
  // ...and stays ignored while it stays true, long after the window.
  TEST_ASSERT_FALSE(p.update(true, true, true, kConnectGraceMs + 5000));
  TEST_ASSERT_FALSE(p.update(true, true, true, 60000));
}

static void test_a_stale_true_is_rearmed_by_a_false_then_true(void) {
  Policy p;
  p.update(true, true, true, 100);
  TEST_ASSERT_FALSE(p.update(true, true, true, kConnectGraceMs + 100));
  TEST_ASSERT_FALSE(p.update(true, true, false, kConnectGraceMs + 200));
  TEST_ASSERT_TRUE(p.update(true, true, true, kConnectGraceMs + 300));
}

static void test_a_true_already_there_at_the_very_first_poll_is_ignored(void) {
  Policy p;
  TEST_ASSERT_FALSE(p.update(true, true, true, 0));
  TEST_ASSERT_FALSE(p.update(true, true, true, kConnectGraceMs + 1));
}

static void test_a_missing_topic_never_reboots_and_clears_staleness(void) {
  Policy p;
  p.update(true, true, true, 100);
  TEST_ASSERT_FALSE(p.update(true, false, false, kConnectGraceMs + 100));
  TEST_ASSERT_TRUE(p.update(true, true, true, kConnectGraceMs + 200));
}

static void test_nothing_reboots_while_disconnected(void) {
  Policy p;
  TEST_ASSERT_FALSE(p.update(false, true, true, 0));
  TEST_ASSERT_FALSE(p.update(false, true, true, 100000));
}

static void test_a_reconnect_starts_a_new_grace_window(void) {
  Policy p;
  p.update(true, false, false, 0);
  TEST_ASSERT_FALSE(p.update(false, true, true, 10000));
  // The topic still reads true across the reconnect (the table survives it): stale again.
  TEST_ASSERT_FALSE(p.update(true, true, true, 20000));
  TEST_ASSERT_FALSE(p.update(true, true, true, 20000 + kConnectGraceMs + 500));
}

static void test_the_grace_window_boundary(void) {
  Policy p;
  p.update(true, false, false, 5000);
  // Last tick inside the window is stale, the first tick at/after it is a real request.
  TEST_ASSERT_FALSE(p.update(true, true, true, 5000 + kConnectGraceMs - 1));
  Policy q;
  q.update(true, false, false, 5000);
  TEST_ASSERT_TRUE(q.update(true, true, true, 5000 + kConnectGraceMs));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_true_written_after_the_grace_window_reboots);
  RUN_TEST(test_a_true_that_arrives_with_the_connect_burst_is_ignored);
  RUN_TEST(test_a_stale_true_is_rearmed_by_a_false_then_true);
  RUN_TEST(test_a_true_already_there_at_the_very_first_poll_is_ignored);
  RUN_TEST(test_a_missing_topic_never_reboots_and_clears_staleness);
  RUN_TEST(test_nothing_reboots_while_disconnected);
  RUN_TEST(test_a_reconnect_starts_a_new_grace_window);
  RUN_TEST(test_the_grace_window_boundary);
  return UNITY_END();
}
