// BEHAVIOR: STACK-001
#include "unity.h"

#include "stack_watermark.h"

void setUp(void) {}
void tearDown(void) {}

static void test_seed_only_changes_requested_words(void) {
  uint32_t stack[12] = {0};

  stack_watermark_seed(&stack[2], &stack[8]);

  TEST_ASSERT_EQUAL_UINT32(0, stack[0]);
  TEST_ASSERT_EQUAL_UINT32(0, stack[1]);
  for (size_t i = 2; i < 8; ++i) {
    TEST_ASSERT_EQUAL_UINT32(STACK_WATERMARK_PATTERN, stack[i]);
  }
  TEST_ASSERT_EQUAL_UINT32(0, stack[8]);
  TEST_ASSERT_EQUAL_UINT32(0, stack[11]);
}

static void test_reports_deepest_overwritten_word_to_stack_top(void) {
  uint32_t stack[12] = {0};
  stack_watermark_seed(&stack[2], &stack[12]);

  TEST_ASSERT_EQUAL_UINT32(0, stack_watermark_used_bytes(&stack[2], &stack[12]));

  stack[7] = 0;
  TEST_ASSERT_EQUAL_UINT32(20, stack_watermark_used_bytes(&stack[2], &stack[12]));

  stack[4] = 0;
  TEST_ASSERT_EQUAL_UINT32(32, stack_watermark_used_bytes(&stack[2], &stack[12]));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_seed_only_changes_requested_words);
  RUN_TEST(test_reports_deepest_overwritten_word_to_stack_top);
  return UNITY_END();
}
