// The CANivore utilization estimate (canivore_estimate.h) and the unhealthy hold (canivore_hold.h).
//
// BEHAVIOR: SYSDIAG-009 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "canivore_estimate.h"
#include "canivore_hold.h"

extern "C" {
#include "unity.h"
}

void setUp(void) {}
void tearDown(void) {}

static void test_an_idle_bus_is_zero_percent(void) {
  TEST_ASSERT_EQUAL_UINT16(0, canivore_utilization_hundredths(0, 0, 0.5));
}

static void test_a_nonpositive_interval_gives_zero_rather_than_dividing(void) {
  TEST_ASSERT_EQUAL_UINT16(0, canivore_utilization_hundredths(100, 1000, 0.0));
  TEST_ASSERT_EQUAL_UINT16(0, canivore_utilization_hundredths(100, 1000, -1.0));
}

static void test_the_bench_capture_reads_about_two_percent(void) {
  // 0.5 s of the real bus: 88 received frames of 3548 bytes and 60 transmitted of 476. The CANivore's own
  // display said 2 %.
  const uint16_t hundredths = canivore_utilization_hundredths(88 + 60, 3548 + 476, 0.5);
  TEST_ASSERT_UINT16_WITHIN(40, 210, hundredths);
}

static void test_a_full_bus_is_clamped_at_one_hundred_percent(void) {
  TEST_ASSERT_EQUAL_UINT16(10000, canivore_utilization_hundredths(100000, 6400000, 1.0));
}

static void test_more_payload_costs_more_wire_time(void) {
  TEST_ASSERT_TRUE(canivore_busy_seconds(100, 6400) > canivore_busy_seconds(100, 800));
  TEST_ASSERT_TRUE(canivore_busy_seconds(200, 800) > canivore_busy_seconds(100, 800));
}

static void test_the_hold_ignores_a_sequence_it_meets_first(void) {
  canivore::Hold hold;
  TEST_ASSERT_FALSE(hold.unhealthy(7, 1000));
  TEST_ASSERT_FALSE(hold.unhealthy(7, 1500));
}

static void test_a_new_error_event_holds_unhealthy_for_the_hold_time_then_clears(void) {
  canivore::Hold hold;
  TEST_ASSERT_FALSE(hold.unhealthy(1, 0));
  TEST_ASSERT_TRUE(hold.unhealthy(2, 100));
  TEST_ASSERT_TRUE(hold.unhealthy(2, 100 + canivore::kUnhealthyHoldMs - 1));
  TEST_ASSERT_FALSE(hold.unhealthy(2, 100 + canivore::kUnhealthyHoldMs));
}

static void test_another_event_inside_the_hold_extends_it(void) {
  canivore::Hold hold;
  TEST_ASSERT_FALSE(hold.unhealthy(1, 0));
  TEST_ASSERT_TRUE(hold.unhealthy(2, 100));
  TEST_ASSERT_TRUE(hold.unhealthy(3, 4000));
  TEST_ASSERT_TRUE(hold.unhealthy(3, 4000 + canivore::kUnhealthyHoldMs - 1));
  TEST_ASSERT_FALSE(hold.unhealthy(3, 4000 + canivore::kUnhealthyHoldMs));
}

static void test_the_hold_survives_the_clock_wrapping(void) {
  canivore::Hold hold;
  TEST_ASSERT_FALSE(hold.unhealthy(1, 0xFFFFF000u));
  TEST_ASSERT_TRUE(hold.unhealthy(2, 0xFFFFF800u));
  TEST_ASSERT_TRUE(hold.unhealthy(2, 0x00000100u));  // ~2.3 s later, across the wrap
  TEST_ASSERT_FALSE(hold.unhealthy(2, 0x00001000u));
}

static void test_reset_forgets_the_hold(void) {
  canivore::Hold hold;
  TEST_ASSERT_FALSE(hold.unhealthy(1, 0));
  TEST_ASSERT_TRUE(hold.unhealthy(2, 10));
  hold.reset();
  TEST_ASSERT_FALSE(hold.unhealthy(2, 20));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_an_idle_bus_is_zero_percent);
  RUN_TEST(test_a_nonpositive_interval_gives_zero_rather_than_dividing);
  RUN_TEST(test_the_bench_capture_reads_about_two_percent);
  RUN_TEST(test_a_full_bus_is_clamped_at_one_hundred_percent);
  RUN_TEST(test_more_payload_costs_more_wire_time);
  RUN_TEST(test_the_hold_ignores_a_sequence_it_meets_first);
  RUN_TEST(test_a_new_error_event_holds_unhealthy_for_the_hold_time_then_clears);
  RUN_TEST(test_another_event_inside_the_hold_extends_it);
  RUN_TEST(test_the_hold_survives_the_clock_wrapping);
  RUN_TEST(test_reset_forgets_the_hold);
  return UNITY_END();
}
