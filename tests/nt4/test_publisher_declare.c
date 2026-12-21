// BEHAVIOR: NT4-CONN-013
#include "nt4_publisher_declare.h"

#include <string.h>

#include "unity.h"

#define COUNT 6

static unsigned s_calls[COUNT];
static nt4_pub_result_t s_next[COUNT];  // what the next send of each index reports

void setUp(void) {
  memset(s_calls, 0, sizeof s_calls);
  for (unsigned i = 0; i < COUNT; ++i) {
    s_next[i] = NT4_PUB_SENT;
  }
}
void tearDown(void) {}

static nt4_pub_result_t fake_send(unsigned index) {
  ++s_calls[index];
  return s_next[index];
}

static unsigned total_calls(void) {
  unsigned n = 0;
  for (unsigned i = 0; i < COUNT; ++i) {
    n += s_calls[i];
  }
  return n;
}

static void test_everything_sent_is_complete_with_nothing_left_to_retry(void) {
  uint32_t done = 0;
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));
  TEST_ASSERT_TRUE(nt4_pub_complete(done, COUNT));
  TEST_ASSERT_EQUAL_UINT(COUNT, total_calls());
  for (unsigned i = 0; i < COUNT; ++i) {
    TEST_ASSERT_EQUAL_UINT(1, s_calls[i]);
  }
}

static void test_a_retry_leaves_the_set_incomplete_and_only_that_one_is_resent(void) {
  uint32_t done = 0;
  s_next[3] = NT4_PUB_RETRY;
  TEST_ASSERT_TRUE(nt4_pub_declare(&done, COUNT, fake_send));
  TEST_ASSERT_FALSE(nt4_pub_complete(done, COUNT));
  TEST_ASSERT_EQUAL_UINT32(((1u << COUNT) - 1u) & ~(1u << 3), done);

  s_next[3] = NT4_PUB_SENT;
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));
  TEST_ASSERT_TRUE(nt4_pub_complete(done, COUNT));
  for (unsigned i = 0; i < COUNT; ++i) {
    TEST_ASSERT_EQUAL_UINT(i == 3 ? 2 : 1, s_calls[i]);
  }
}

static void test_a_retry_that_keeps_failing_is_reported_every_time_until_it_goes_out(void) {
  uint32_t done = 0;
  s_next[0] = NT4_PUB_RETRY;
  for (int attempt = 0; attempt < 5; ++attempt) {
    TEST_ASSERT_TRUE(nt4_pub_declare(&done, COUNT, fake_send));
    TEST_ASSERT_FALSE(nt4_pub_complete(done, COUNT));
  }
  TEST_ASSERT_EQUAL_UINT(5, s_calls[0]);
  TEST_ASSERT_EQUAL_UINT(1, s_calls[1]);
  s_next[0] = NT4_PUB_SENT;
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));
  TEST_ASSERT_TRUE(nt4_pub_complete(done, COUNT));
}

static void test_a_permanent_failure_counts_as_done(void) {
  uint32_t done = 0;
  s_next[2] = NT4_PUB_FAILED;
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));
  TEST_ASSERT_TRUE(nt4_pub_complete(done, COUNT));
  TEST_ASSERT_EQUAL_UINT(1, s_calls[2]);
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));  // never tried again
  TEST_ASSERT_EQUAL_UINT(COUNT, total_calls());
}

static void test_a_complete_set_sends_nothing(void) {
  uint32_t done = (1u << COUNT) - 1u;
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));
  TEST_ASSERT_EQUAL_UINT(0, total_calls());
}

static void test_a_bit_already_set_is_not_resent(void) {
  uint32_t done = 1u << 1;  // a release image marks the debug log done before connecting
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));
  TEST_ASSERT_EQUAL_UINT(0, s_calls[1]);
  TEST_ASSERT_EQUAL_UINT(COUNT - 1, total_calls());
  TEST_ASSERT_TRUE(nt4_pub_complete(done, COUNT));
}

static void test_clearing_the_mask_starts_over(void) {
  uint32_t done = 0;
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));
  done = 0;  // a new connection
  TEST_ASSERT_FALSE(nt4_pub_complete(done, COUNT));
  TEST_ASSERT_FALSE(nt4_pub_declare(&done, COUNT, fake_send));
  TEST_ASSERT_EQUAL_UINT(2 * COUNT, total_calls());
}

static void test_settled_means_sent_or_failed_for_good(void) {
  TEST_ASSERT_TRUE(nt4_pub_settled(NT4_PUB_SENT));
  TEST_ASSERT_TRUE(nt4_pub_settled(NT4_PUB_FAILED));
  TEST_ASSERT_FALSE(nt4_pub_settled(NT4_PUB_RETRY));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_everything_sent_is_complete_with_nothing_left_to_retry);
  RUN_TEST(test_a_retry_leaves_the_set_incomplete_and_only_that_one_is_resent);
  RUN_TEST(test_a_retry_that_keeps_failing_is_reported_every_time_until_it_goes_out);
  RUN_TEST(test_a_permanent_failure_counts_as_done);
  RUN_TEST(test_a_complete_set_sends_nothing);
  RUN_TEST(test_a_bit_already_set_is_not_resent);
  RUN_TEST(test_clearing_the_mask_starts_over);
  RUN_TEST(test_settled_means_sent_or_failed_for_good);
  return UNITY_END();
}
