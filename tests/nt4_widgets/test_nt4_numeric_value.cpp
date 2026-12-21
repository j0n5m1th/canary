#include <cstdint>
#include <cstring>

#include "fake_networktables_ws.h"
#include "nt4_numeric_value.h"

extern "C" {
#include "unity.h"
}

namespace {
constexpr char kTopic[] = "/test/Numeric";
}

void setUp(void) {
  fake_nt4_clear_numeric_values();
}
void tearDown(void) {}

static void test_double_precedes_int(void) {
  fake_nt4_set_numeric_values(kTopic, true, 3.25, true, 17);

  nt4_topic_ref_t ref{};
  NT4NumericValue value{};
  TEST_ASSERT_TRUE(nt4_read_numeric_value(&ref, kTopic, &value));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NT4NumericValueType::kDouble),
                        static_cast<int>(value.type));
  TEST_ASSERT_EQUAL_DOUBLE(3.25, value.as_double);
}

static void test_int_fallback_preserves_int64(void) {
  constexpr int64_t kExactInt64 = INT64_C(9007199254740993);
  fake_nt4_set_numeric_values(kTopic, false, 0.0, true, kExactInt64);

  nt4_topic_ref_t ref{};
  NT4NumericValue value{};
  TEST_ASSERT_TRUE(nt4_read_numeric_value(&ref, kTopic, &value));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(NT4NumericValueType::kInt), static_cast<int>(value.type));
  TEST_ASSERT_EQUAL_INT64(kExactInt64, value.as_int);
}

static void test_missing_value_returns_false(void) {
  nt4_topic_ref_t ref{};
  NT4NumericValue value{};

  TEST_ASSERT_FALSE(nt4_read_numeric_value(&ref, kTopic, &value));
}

static void test_bound_topic_reads_through_its_own_name(void) {
  fake_nt4_set_numeric_values(kTopic, true, 3.25, true, 17);

  NT4BoundTopic topic;
  topic.set(kTopic);
  TEST_ASSERT_EQUAL_STRING(kTopic, topic.name());

  NT4NumericValue value{};
  TEST_ASSERT_TRUE(nt4_read_numeric_value(topic, &value));
  TEST_ASSERT_EQUAL_DOUBLE(3.25, value.as_double);
}

static void test_bound_topic_missing_value_returns_false(void) {
  NT4BoundTopic topic;
  topic.set(kTopic);
  NT4NumericValue value{};
  TEST_ASSERT_FALSE(nt4_read_numeric_value(topic, &value));
}

static void test_bound_topic_name_is_null_safe_and_truncated(void) {
  NT4BoundTopic topic;
  topic.set(nullptr);
  TEST_ASSERT_EQUAL_STRING("", topic.name());

  char longest[NT4BoundTopic::kNameMax + 20];
  std::memset(longest, 'a', sizeof(longest) - 1);
  longest[sizeof(longest) - 1] = '\0';
  topic.set(longest);
  TEST_ASSERT_EQUAL_UINT(NT4BoundTopic::kNameMax - 1, std::strlen(topic.name()));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_double_precedes_int);
  RUN_TEST(test_int_fallback_preserves_int64);
  RUN_TEST(test_missing_value_returns_false);
  RUN_TEST(test_bound_topic_reads_through_its_own_name);
  RUN_TEST(test_bound_topic_missing_value_returns_false);
  RUN_TEST(test_bound_topic_name_is_null_safe_and_truncated);
  return UNITY_END();
}
