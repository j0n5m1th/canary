// Host tests for the shared I2C failure tracker (src/drivers/common/i2c_bus.h):
// the latch rules both I2C drivers on the shared bus rely on -- one NACK must
// never flag the bus, a timeout or a full run of failures must.

#include "drivers/common/i2c_bus.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

// The two negative SDK results a transfer fails with, spelled as numbers:
// PICO_ERROR_GENERIC (-1, NACK/abort) and PICO_ERROR_TIMEOUT (-2). The
// header is pico-free, and note() takes the timeout as a flag, so the test
// supplies it directly.
constexpr int kNack = -1;
constexpr int kTimeout = -2;

static void test_success_clears_the_run_and_touches_nothing_else(void) {
  I2cFailureTracker tracker;
  TEST_ASSERT_EQUAL_UINT16(0, tracker.failures());
  TEST_ASSERT_EQUAL_UINT32(0, tracker.consecutive());
  TEST_ASSERT_EQUAL_INT(0, tracker.last_failure());
  TEST_ASSERT_FALSE(tracker.take_bus_error());

  TEST_ASSERT_FALSE(tracker.note(kNack, 1, false));  // one failure to have anything to clear
  TEST_ASSERT_TRUE(tracker.note(1, 1, false));
  TEST_ASSERT_EQUAL_UINT32(0, tracker.consecutive());
  // The success itself changed nothing else: the lifetime counters still
  // show only the earlier failure.
  TEST_ASSERT_EQUAL_UINT16(1, tracker.failures());
  TEST_ASSERT_EQUAL_INT(kNack, tracker.last_failure());
}

static void test_one_nack_is_recorded_but_does_not_latch_the_bus(void) {
  // The touch controller NACKs a read every ~13 s in normal operation, so
  // one NACK must not ask the board layer to recover the bus.
  I2cFailureTracker tracker;
  TEST_ASSERT_FALSE(tracker.note(kNack, 1, false));
  TEST_ASSERT_EQUAL_UINT32(1, tracker.consecutive());
  TEST_ASSERT_EQUAL_UINT16(1, tracker.failures());
  TEST_ASSERT_EQUAL_INT(kNack, tracker.last_failure());
  TEST_ASSERT_FALSE_MESSAGE(tracker.take_bus_error(), "a lone NACK must not flag the bus");
}

static void test_a_full_run_of_failures_latches_the_bus(void) {
  I2cFailureTracker tracker;
  for (uint32_t i = 1; i < kFailuresBeforeBusError; ++i) {
    TEST_ASSERT_FALSE(tracker.note(kNack, 1, false));
    TEST_ASSERT_FALSE_MESSAGE(tracker.take_bus_error(), "too few failures to flag the bus");
  }
  TEST_ASSERT_FALSE(tracker.note(kNack, 1, false));
  TEST_ASSERT_EQUAL_UINT32(kFailuresBeforeBusError, tracker.consecutive());
  TEST_ASSERT_TRUE_MESSAGE(tracker.take_bus_error(),
                           "kFailuresBeforeBusError in a row must flag the bus");
}

static void test_a_single_timeout_latches_the_bus_immediately(void) {
  // A timeout means a device is holding the bus: no waiting out the run.
  I2cFailureTracker tracker;
  TEST_ASSERT_FALSE(tracker.note(kTimeout, 1, true));
  TEST_ASSERT_EQUAL_INT(kTimeout, tracker.last_failure());
  TEST_ASSERT_TRUE_MESSAGE(tracker.take_bus_error(), "a timeout must flag the bus at once");
}

static void test_a_success_mid_run_forces_a_fresh_run_to_latch(void) {
  I2cFailureTracker tracker;
  for (uint32_t i = 0; i < kFailuresBeforeBusError - 1; ++i) {
    TEST_ASSERT_FALSE(tracker.note(kNack, 1, false));
  }
  TEST_ASSERT_TRUE(tracker.note(1, 1, false));  // one good transfer in between
  // The same number of failures again is not enough: the run restarted.
  for (uint32_t i = 1; i < kFailuresBeforeBusError; ++i) {
    TEST_ASSERT_FALSE(tracker.note(kNack, 1, false));
    TEST_ASSERT_FALSE_MESSAGE(tracker.take_bus_error(), "a broken run must not latch");
  }
  TEST_ASSERT_FALSE(tracker.note(kNack, 1, false));
  TEST_ASSERT_TRUE(tracker.take_bus_error());
}

static void test_take_bus_error_returns_the_latch_once(void) {
  I2cFailureTracker tracker;
  TEST_ASSERT_FALSE(tracker.note(kTimeout, 1, true));
  TEST_ASSERT_TRUE(tracker.take_bus_error());
  TEST_ASSERT_FALSE_MESSAGE(tracker.take_bus_error(), "take must clear the latch");
}

static void test_reset_failure_state_clears_latch_and_run_but_keeps_counters(void) {
  // The address-probe contract: the IMU's init() probes two addresses and
  // expects a NACK at one of them, then calls this. The board must see no
  // bus fault, but the trace's lifetime counters keep counting.
  I2cFailureTracker tracker;
  for (uint32_t i = 0; i < kFailuresBeforeBusError; ++i) {
    TEST_ASSERT_FALSE(tracker.note(kNack, 1, false));
  }
  TEST_ASSERT_TRUE(tracker.consecutive() >= kFailuresBeforeBusError);  // latched, untaken

  tracker.reset_failure_state();
  TEST_ASSERT_EQUAL_UINT32(0, tracker.consecutive());
  TEST_ASSERT_FALSE_MESSAGE(tracker.take_bus_error(),
                            "reset must clear a latched bus error, not just hide it");
  TEST_ASSERT_EQUAL_UINT16(kFailuresBeforeBusError, tracker.failures());
  TEST_ASSERT_EQUAL_INT(kNack, tracker.last_failure());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_success_clears_the_run_and_touches_nothing_else);
  RUN_TEST(test_one_nack_is_recorded_but_does_not_latch_the_bus);
  RUN_TEST(test_a_full_run_of_failures_latches_the_bus);
  RUN_TEST(test_a_single_timeout_latches_the_bus_immediately);
  RUN_TEST(test_a_success_mid_run_forces_a_fresh_run_to_latch);
  RUN_TEST(test_take_bus_error_returns_the_latch_once);
  RUN_TEST(test_reset_failure_state_clears_latch_and_run_but_keeps_counters);
  return UNITY_END();
}
