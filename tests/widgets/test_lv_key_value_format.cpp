#include "lv_key_value_format.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_format_int_positive(void) {
  char buffer[12];
  const size_t written = lv_key_value::format_int(42, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_size_t(2, written);
  TEST_ASSERT_EQUAL_STRING("42", buffer);
}

static void test_format_int_negative(void) {
  char buffer[12];
  lv_key_value::format_int(-7, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("-7", buffer);
}

static void test_format_int_zero(void) {
  char buffer[12];
  lv_key_value::format_int(0, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("0", buffer);
}

static void test_format_int_extremes(void) {
  char buffer[12];

  lv_key_value::format_int(INT32_MAX, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("2147483647", buffer);

  lv_key_value::format_int(INT32_MIN, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("-2147483648", buffer);
}

static void test_format_int_buffer_too_small_fails(void) {
  char buffer[3];  // "-70" + NUL needs 4 bytes
  TEST_ASSERT_EQUAL_size_t(0, lv_key_value::format_int(-70, buffer, sizeof(buffer)));
}

static void test_format_double_default_precision(void) {
  char buffer[64];
  lv_key_value::format_double(3.14159, 2, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("3.14", buffer);
}

static void test_format_double_zero_decimal_places(void) {
  char buffer[64];
  lv_key_value::format_double(3.9, 0, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("4", buffer);  // rounds, no trailing point
}

static void test_format_double_negative(void) {
  char buffer[64];
  lv_key_value::format_double(-1.5, 1, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("-1.5", buffer);
}

static void test_format_double_high_precision(void) {
  char buffer[64];
  lv_key_value::format_double(1.0, 6, buffer, sizeof(buffer));
  TEST_ASSERT_EQUAL_STRING("1.000000", buffer);
}

static void test_format_double_buffer_too_small_fails(void) {
  char buffer[4];  // "3.14" + NUL needs 5 bytes
  TEST_ASSERT_EQUAL_size_t(0, lv_key_value::format_double(3.14159, 2, buffer, sizeof(buffer)));
}

static void test_bool_text(void) {
  TEST_ASSERT_EQUAL_STRING("true", lv_key_value::bool_text(true));
  TEST_ASSERT_EQUAL_STRING("false", lv_key_value::bool_text(false));
}

// BEHAVIOR: PAGE-052
static void test_append_unit_adds_the_unit_verbatim(void) {
  char buffer[16] = "12.5";
  TEST_ASSERT_TRUE(lv_key_value::append_unit(buffer, sizeof(buffer), " m/s"));
  TEST_ASSERT_EQUAL_STRING("12.5 m/s", buffer);
  char percent[16] = "87";
  TEST_ASSERT_TRUE(lv_key_value::append_unit(percent, sizeof(percent), "%"));
  TEST_ASSERT_EQUAL_STRING("87%", percent);
}

// BEHAVIOR: PAGE-052
static void test_append_unit_with_nothing_or_no_room_changes_nothing(void) {
  char buffer[16] = "12.5";
  TEST_ASSERT_TRUE(lv_key_value::append_unit(buffer, sizeof(buffer), nullptr));
  TEST_ASSERT_TRUE(lv_key_value::append_unit(buffer, sizeof(buffer), ""));
  TEST_ASSERT_EQUAL_STRING("12.5", buffer);
  char tight[8] = "12.5";
  TEST_ASSERT_FALSE(
      lv_key_value::append_unit(tight, sizeof(tight), " rpm"));  // 4 + 4 + NUL > 8: left alone
  TEST_ASSERT_EQUAL_STRING("12.5", tight);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_append_unit_adds_the_unit_verbatim);
  RUN_TEST(test_append_unit_with_nothing_or_no_room_changes_nothing);
  RUN_TEST(test_format_int_positive);
  RUN_TEST(test_format_int_negative);
  RUN_TEST(test_format_int_zero);
  RUN_TEST(test_format_int_extremes);
  RUN_TEST(test_format_int_buffer_too_small_fails);
  RUN_TEST(test_format_double_default_precision);
  RUN_TEST(test_format_double_zero_decimal_places);
  RUN_TEST(test_format_double_negative);
  RUN_TEST(test_format_double_high_precision);
  RUN_TEST(test_format_double_buffer_too_small_fails);
  RUN_TEST(test_bool_text);
  return UNITY_END();
}
