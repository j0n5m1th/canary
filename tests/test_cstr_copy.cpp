// cstr_copy.h: the shared bounded copy (cut to fit, always terminated, a zero-size buffer untouched).

#include <cstring>

#include "cstr_copy.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_a_short_string_is_copied_whole(void) {
  char dst[8];
  cstr_copy(dst, sizeof(dst), "abc");
  TEST_ASSERT_EQUAL_STRING("abc", dst);
}

static void test_a_long_string_is_cut_and_terminated(void) {
  char dst[4];
  std::memset(dst, 'x', sizeof(dst));
  cstr_copy(dst, sizeof(dst), "abcdefgh");
  TEST_ASSERT_EQUAL_STRING("abc", dst);
}

static void test_an_exact_fit_keeps_every_byte_but_the_terminator_slot(void) {
  char dst[4];
  cstr_copy(dst, sizeof(dst), "abc");
  TEST_ASSERT_EQUAL_STRING("abc", dst);
  cstr_copy(dst, sizeof(dst), "abcd");
  TEST_ASSERT_EQUAL_STRING("abc", dst);
}

static void test_a_zero_size_destination_is_left_alone(void) {
  char dst[2] = {'q', 'r'};
  cstr_copy(dst, 0, "abc");
  cstr_copy_n(dst, 0, "abc", 3);
  TEST_ASSERT_EQUAL_CHAR('q', dst[0]);
  TEST_ASSERT_EQUAL_CHAR('r', dst[1]);
}

static void test_a_size_one_destination_holds_only_the_terminator(void) {
  char dst[1] = {'z'};
  cstr_copy(dst, sizeof(dst), "abc");
  TEST_ASSERT_EQUAL_CHAR('\0', dst[0]);
}

static void test_copy_n_takes_a_non_terminated_payload_prefix(void) {
  const char payload[] = {'a', 'b', 'c', 'd', 'e'};  // no NUL
  char dst[8];
  cstr_copy_n(dst, sizeof(dst), payload, 3);
  TEST_ASSERT_EQUAL_STRING("abc", dst);
  char small[3];
  cstr_copy_n(small, sizeof(small), payload, sizeof(payload));
  TEST_ASSERT_EQUAL_STRING("ab", small);
}

static void test_an_empty_source_yields_an_empty_string(void) {
  char dst[4] = {'x', 'x', 'x', 'x'};
  cstr_copy(dst, sizeof(dst), "");
  TEST_ASSERT_EQUAL_STRING("", dst);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_short_string_is_copied_whole);
  RUN_TEST(test_a_long_string_is_cut_and_terminated);
  RUN_TEST(test_an_exact_fit_keeps_every_byte_but_the_terminator_slot);
  RUN_TEST(test_a_zero_size_destination_is_left_alone);
  RUN_TEST(test_a_size_one_destination_holds_only_the_terminator);
  RUN_TEST(test_copy_n_takes_a_non_terminated_payload_prefix);
  RUN_TEST(test_an_empty_source_yields_an_empty_string);
  return UNITY_END();
}
