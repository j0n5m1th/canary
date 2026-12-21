#include "unity.h"

#include "nt4_topics.h"

void setUp(void) {
  nt4_topics_reset();
}

void tearDown(void) {}

static void test_timestamp_apis_are_noops_when_tracking_is_disabled(void) {
  nt4_topics_announce(7, "/x", "boolean");
  TEST_ASSERT_TRUE(nt4_topics_set_bool(7, true));

  uint32_t updated_ms = 123;
  TEST_ASSERT_FALSE(nt4_topics_get_updated_ms("/x", &updated_ms));
  TEST_ASSERT_EQUAL_UINT32(123, updated_ms);

  uint64_t source_timestamp_us = 456;
  TEST_ASSERT_FALSE(nt4_topics_set_source_timestamp_us(7, 789));
  TEST_ASSERT_FALSE(nt4_topics_get_source_timestamp_us("/x", &source_timestamp_us));
  TEST_ASSERT_EQUAL_UINT64(456, source_timestamp_us);

  // The no-op setter must not affect the underlying topic value.
  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/x", &value));
  TEST_ASSERT_TRUE(value);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_timestamp_apis_are_noops_when_tracking_is_disabled);
  return UNITY_END();
}
