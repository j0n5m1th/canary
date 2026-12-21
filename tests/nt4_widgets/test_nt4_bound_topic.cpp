// NT4BoundTopic and nt4_copy_topic_name: the name buffer's copy rules, and that every read goes
// through the topic's own stored name against the fake's refcounted topic table — including after
// the object is re-pointed at another topic (the cached nt4_topic_ref_t must never pair one
// topic's name with another topic's lookup). Generation is 0 while valueless and moves on updates.
#include <cstdint>
#include <cstring>

#include "fake_networktables_ws.h"
#include "nt4_bound_topic.h"

extern "C" {
#include "unity.h"
}

namespace {
constexpr char kTopic[] = "/test/Bound";
constexpr char kOther[] = "/test/Other";

// 79 bytes of 'a': set() must keep name() at 63 chars, NUL-terminated.
const char *long_name() {
  static char buf[80];
  static const bool filled = [] {
    std::memset(buf, 'a', sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    return true;
  }();
  (void)filled;
  return buf;
}
}  // namespace

void setUp(void) {
  fake_nt4_clear_numeric_values();
  fake_nt4_clear_bool();
  fake_nt4_clear_raw();
  fake_nt4_clear_all_strings();
  fake_nt4_clear_samples();
}

void tearDown(void) {}

// ---- nt4_copy_topic_name ------------------------------------------------------

static void test_copy_null_becomes_empty(void) {
  char buf[8] = {'x', 'x', 'x', 'x', 'x', 'x', 'x', 'x'};
  nt4_copy_topic_name(buf, nullptr);
  TEST_ASSERT_EQUAL_STRING("", buf);
}

static void test_copy_truncates_and_keeps_terminator(void) {
  char buf[4];
  nt4_copy_topic_name(buf, "abcdef");
  TEST_ASSERT_EQUAL_STRING("abc", buf);
  TEST_ASSERT_EQUAL_UINT8('\0', static_cast<uint8_t>(buf[3]));
}

static void test_copy_short_name_fits(void) {
  char buf[16];
  nt4_copy_topic_name(buf, "/a/b");
  TEST_ASSERT_EQUAL_STRING("/a/b", buf);
}

// ---- name storage -------------------------------------------------------------

static void test_set_truncates_at_kNameMax(void) {
  NT4BoundTopic topic;
  topic.set(long_name());
  TEST_ASSERT_EQUAL_INT((int)NT4BoundTopic::kNameMax - 1, (int)std::strlen(topic.name()));
  TEST_ASSERT_EQUAL_UINT8('\0', static_cast<uint8_t>(topic.name()[NT4BoundTopic::kNameMax - 1]));
}

static void test_set_null_clears_name(void) {
  NT4BoundTopic topic;
  topic.set(kTopic);
  topic.set(nullptr);
  TEST_ASSERT_EQUAL_STRING("", topic.name());
}

// ---- reads forward through the stored name ------------------------------------

static void test_get_double_and_int(void) {
  fake_nt4_set_numeric_values(kTopic, true, 3.25, true, 17);

  NT4BoundTopic topic;
  topic.set(kTopic);
  double d = 0.0;
  int64_t i = 0;
  TEST_ASSERT_TRUE(topic.get_double(&d));
  TEST_ASSERT_EQUAL_DOUBLE(3.25, d);
  TEST_ASSERT_TRUE(topic.get_int(&i));
  TEST_ASSERT_EQUAL_INT64(INT64_C(17), i);
}

static void test_get_bool_and_string_and_raw(void) {
  fake_nt4_set_bool(kTopic, true);
  fake_nt4_set_string(kTopic, "hello");
  const uint8_t raw[] = {0xDE, 0xAD};
  fake_nt4_set_raw(kTopic, raw, sizeof(raw));

  NT4BoundTopic topic;
  topic.set(kTopic);
  bool b = false;
  char str[16] = "";
  uint8_t out[8] = {0};
  size_t len = 0;
  TEST_ASSERT_TRUE(topic.get_bool(&b));
  TEST_ASSERT_TRUE(b);
  TEST_ASSERT_TRUE(topic.get_string(str, sizeof(str)));
  TEST_ASSERT_EQUAL_STRING("hello", str);
  TEST_ASSERT_TRUE(topic.get_raw(out, sizeof(out), &len));
  TEST_ASSERT_EQUAL_INT((int)sizeof(raw), (int)len);
  TEST_ASSERT_EQUAL_UINT8(0xDE, out[0]);
}

static void test_unknown_topic_reads_fail(void) {
  NT4BoundTopic topic;
  topic.set("/test/NoSuchTopic");
  double d = 0.0;
  bool b = true;
  char str[8] = "junk";
  uint8_t out[8] = {0};
  size_t len = 99;
  TEST_ASSERT_FALSE(topic.get_double(&d));
  TEST_ASSERT_FALSE(topic.get_bool(&b));
  TEST_ASSERT_FALSE(topic.get_string(str, sizeof(str)));
  TEST_ASSERT_FALSE(topic.get_raw(out, sizeof(out), &len));
  TEST_ASSERT_EQUAL_UINT32(0, topic.generation());
}

static void test_repointed_topic_reads_the_new_name(void) {
  // The fake resolves reads by name alone, so this pins the forwarding contract: every read goes
  // through the object's stored name, never one captured earlier. (The cached nt4_topic_ref_t's
  // staleness handling is nt4_topics.c's own concern, tested there.)
  fake_nt4_set_sample_double(kTopic, 1.0);
  fake_nt4_set_sample_double(kOther, 2.0);

  NT4BoundTopic topic;
  topic.set(kTopic);
  double d = 0.0;
  TEST_ASSERT_TRUE(topic.get_double(&d));
  TEST_ASSERT_EQUAL_DOUBLE(1.0, d);

  topic.set(kOther);
  d = 0.0;
  TEST_ASSERT_TRUE(topic.get_double(&d));
  TEST_ASSERT_EQUAL_DOUBLE(2.0, d);
}

// ---- generation ---------------------------------------------------------------

static void test_generation_zero_until_value_then_moves(void) {
  NT4BoundTopic topic;
  topic.set(kTopic);
  TEST_ASSERT_EQUAL_UINT32(0, topic.generation());

  fake_nt4_set_bool(kTopic, true);
  const uint32_t first = topic.generation();
  TEST_ASSERT_TRUE(first != 0);

  // A robot update moves the generation again; a no-change poll must not read values by itself.
  fake_nt4_set_bool(kTopic, false);
  const uint32_t second = topic.generation();
  TEST_ASSERT_TRUE(second != first);

  fake_nt4_clear_bool();
  TEST_ASSERT_EQUAL_UINT32(0, topic.generation());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_copy_null_becomes_empty);
  RUN_TEST(test_copy_truncates_and_keeps_terminator);
  RUN_TEST(test_copy_short_name_fits);
  RUN_TEST(test_set_truncates_at_kNameMax);
  RUN_TEST(test_set_null_clears_name);
  RUN_TEST(test_get_double_and_int);
  RUN_TEST(test_get_bool_and_string_and_raw);
  RUN_TEST(test_unknown_topic_reads_fail);
  RUN_TEST(test_repointed_topic_reads_the_new_name);
  RUN_TEST(test_generation_zero_until_value_then_moves);
  return UNITY_END();
}
