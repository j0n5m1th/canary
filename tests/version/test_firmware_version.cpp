// The firmware version strings and their formatter, built once as a development build and once
// as a release build.
//
// BEHAVIOR: DEVST-004 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include <string.h>

#include "firmware_version.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

#if CANARY_RELEASE
#define EXPECT_FULL "v1.2.3 (abc1234)"
#define EXPECT_KIND "release"
#else
#define EXPECT_FULL "v1.2.3-dev (abc1234)"
#define EXPECT_KIND "dev"
#endif

static void test_accessors_return_the_build_definitions(void) {
  TEST_ASSERT_EQUAL_STRING("1.2.3", firmware_version());
  TEST_ASSERT_EQUAL_STRING("abc1234", firmware_git_sha());
  TEST_ASSERT_EQUAL_STRING(EXPECT_KIND, firmware_build_kind());
}

static void test_release_epoch_is_the_build_definition(void) {
  TEST_ASSERT_EQUAL_UINT32(7u, firmware_release_epoch());
}

static void test_format_matches_the_build_kind(void) {
  char buf[40];
  size_t n = firmware_version_format(buf, sizeof buf);
  TEST_ASSERT_EQUAL_STRING(EXPECT_FULL, buf);
  TEST_ASSERT_EQUAL_UINT(strlen(EXPECT_FULL), n);
}

static void test_format_truncates_and_stays_terminated(void) {
  const size_t full = strlen(EXPECT_FULL);
  for (size_t size = 1; size < full + 2; ++size) {
    char buf[40];
    memset(buf, 'X', sizeof buf);
    size_t n = firmware_version_format(buf, size);
    TEST_ASSERT_EQUAL_UINT(full, n);
    size_t expect_len = size - 1 < full ? size - 1 : full;
    TEST_ASSERT_EQUAL_UINT(expect_len, strlen(buf));
    TEST_ASSERT_EQUAL_INT(0, strncmp(buf, EXPECT_FULL, expect_len));
    TEST_ASSERT_EQUAL_CHAR('X', buf[size]);  // nothing written past out_size
  }
}

static void test_format_tolerates_null_and_zero_size(void) {
  char buf[4] = {'X', 'X', 'X', 'X'};
  TEST_ASSERT_EQUAL_UINT(strlen(EXPECT_FULL), firmware_version_format(buf, 0));
  TEST_ASSERT_EQUAL_CHAR('X', buf[0]);
  TEST_ASSERT_EQUAL_UINT(strlen(EXPECT_FULL), firmware_version_format(NULL, 10));
  TEST_ASSERT_EQUAL_UINT(strlen(EXPECT_FULL), firmware_version_format(NULL, 0));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_accessors_return_the_build_definitions);
  RUN_TEST(test_release_epoch_is_the_build_definition);
  RUN_TEST(test_format_matches_the_build_kind);
  RUN_TEST(test_format_truncates_and_stays_terminated);
  RUN_TEST(test_format_tolerates_null_and_zero_size);
  return UNITY_END();
}
