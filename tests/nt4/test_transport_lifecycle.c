// BEHAVIOR: NT4-CONN-009
#include "nt4_transport_lifecycle.h"

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_retry_waits_until_deadline(void) {
  TEST_ASSERT_EQUAL_INT(2000, NT4_TRANSPORT_RETRY_MS);
  TEST_ASSERT_FALSE(nt4_transport_retry_due(1));
  TEST_ASSERT_TRUE(nt4_transport_retry_due(0));
  TEST_ASSERT_TRUE(nt4_transport_retry_due(-1));
}

static void test_immediate_connect_failure_returns_to_retry_state(void) {
  TEST_ASSERT_EQUAL_INT(NT4_RETRY, nt4_transport_connect_attempt_failed());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_retry_waits_until_deadline);
  RUN_TEST(test_immediate_connect_failure_returns_to_retry_state);
  return UNITY_END();
}
