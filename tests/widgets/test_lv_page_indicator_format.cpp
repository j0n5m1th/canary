// BEHAVIOR: PAGE-012 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "lv_page_indicator_format.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

using namespace lv_page_indicator;

void setUp() {}
void tearDown() {}

static void test_opacity_is_full_through_the_hold(void) {
  TEST_ASSERT_EQUAL_UINT8(255, opacity_at(0));
  TEST_ASSERT_EQUAL_UINT8(255, opacity_at(kHoldMs / 2));
  TEST_ASSERT_EQUAL_UINT8(255, opacity_at(kHoldMs - 1));
}

static void test_opacity_fades_monotonically_to_zero(void) {
  uint8_t previous = 255;
  for (uint32_t t = kHoldMs; t <= kTotalMs; ++t) {
    const uint8_t now = opacity_at(t);
    TEST_ASSERT_TRUE_MESSAGE(now <= previous, "opacity must never increase during the fade");
    previous = now;
  }
  TEST_ASSERT_EQUAL_UINT8(0, opacity_at(kTotalMs));
  TEST_ASSERT_EQUAL_UINT8(0, opacity_at(kTotalMs + 5000));
}

static void test_opacity_is_stepped_to_bound_redraws(void) {
  // Few distinct values across the fade, so the pill is invalidated a
  // handful of times, not once per main-loop iteration.
  uint8_t last = 255;
  int distinct = 0;
  for (uint32_t t = kHoldMs; t < kTotalMs; ++t) {
    const uint8_t now = opacity_at(t);
    if (now != last) {
      ++distinct;
      last = now;
    }
    TEST_ASSERT_TRUE(now == 255 || now % kOpacityStep == 0);
  }
  TEST_ASSERT_TRUE(distinct <= 18);
  TEST_ASSERT_TRUE(distinct >= 8);
}

static void test_is_expired_matches_total_duration(void) {
  TEST_ASSERT_FALSE(is_expired(kTotalMs - 1));
  TEST_ASSERT_TRUE(is_expired(kTotalMs));
}

static void test_dot_count_is_one_per_page_up_to_the_cap(void) {
  TEST_ASSERT_EQUAL_UINT(0, dot_count(0));
  TEST_ASSERT_EQUAL_UINT(1, dot_count(1));
  TEST_ASSERT_EQUAL_UINT(kMaxDots, dot_count(kMaxDots));
  TEST_ASSERT_EQUAL_UINT(kMaxDots, dot_count(kMaxDots + 1));
  TEST_ASSERT_EQUAL_UINT(kMaxDots, dot_count(500));
}

static void test_active_dot_is_one_to_one_when_pages_fit(void) {
  for (size_t i = 0; i < 5; ++i) {
    TEST_ASSERT_EQUAL_UINT(i, active_dot(i, 5));
  }
  TEST_ASSERT_EQUAL_UINT(0, active_dot(0, 1));
}

static void test_active_dot_spreads_across_dots_when_pages_exceed_cap(void) {
  const size_t pages = 30;
  TEST_ASSERT_EQUAL_UINT(0, active_dot(0, pages));
  TEST_ASSERT_EQUAL_UINT(kMaxDots - 1, active_dot(pages - 1, pages));
  size_t previous = 0;
  for (size_t i = 0; i < pages; ++i) {
    const size_t dot = active_dot(i, pages);
    TEST_ASSERT_TRUE(dot < kMaxDots);
    TEST_ASSERT_TRUE_MESSAGE(dot >= previous, "lit dot must not move backwards");
    previous = dot;
  }
}

static void test_active_dot_clamps_out_of_range_input(void) {
  TEST_ASSERT_EQUAL_UINT(4, active_dot(99, 5));
  TEST_ASSERT_EQUAL_UINT(kMaxDots - 1, active_dot(999, 30));
  TEST_ASSERT_EQUAL_UINT(0, active_dot(3, 0));
}

static void test_short_names_pass_through(void) {
  char out[32];
  format_name("FMS", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("FMS", out);
}

static void test_name_at_the_limit_is_untouched(void) {
  char out[32];
  const char *exact = "123456789012345678";  // kMaxNameChars == 18
  TEST_ASSERT_EQUAL_UINT(kMaxNameChars, std::strlen(exact));
  format_name(exact, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING(exact, out);
}

static void test_long_names_are_truncated_with_an_ellipsis(void) {
  char out[32];
  format_name("AVeryLongDiscoveredCameraName", out, sizeof(out));
  TEST_ASSERT_EQUAL_UINT(kMaxNameChars, std::strlen(out));
  TEST_ASSERT_EQUAL_STRING("AVeryLongDiscov...", out);
}

static void test_name_never_overruns_a_small_buffer(void) {
  char out[6];
  std::memset(out, 'X', sizeof(out));
  format_name("AVeryLongDiscoveredCameraName", out, sizeof(out));
  TEST_ASSERT_TRUE(std::strlen(out) < sizeof(out));
  char tiny[1];
  format_name("abc", tiny, sizeof(tiny));
  TEST_ASSERT_EQUAL_CHAR('\0', tiny[0]);
}

static void test_truncation_does_not_split_a_utf8_character(void) {
  char out[64];
  // 14 ASCII bytes then 2-byte characters: a naive cut lands mid-sequence.
  format_name("abcdefghijklmn\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", out, sizeof(out));
  for (const char *p = out; *p != '\0'; ++p) {
    if (static_cast<unsigned char>(*p) >= 0xC0) {
      const unsigned char next = static_cast<unsigned char>(p[1]);
      TEST_ASSERT_TRUE_MESSAGE(next >= 0x80 && next < 0xC0,
                               "lead byte without its continuation byte");
    }
  }
}

static void test_null_inputs_are_safe(void) {
  char out[8] = "zzz";
  format_name(nullptr, out, sizeof(out));
  TEST_ASSERT_EQUAL_CHAR('\0', out[0]);
  format_name("abc", nullptr, 8);
  format_name("abc", out, 0);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_opacity_is_full_through_the_hold);
  RUN_TEST(test_opacity_fades_monotonically_to_zero);
  RUN_TEST(test_opacity_is_stepped_to_bound_redraws);
  RUN_TEST(test_is_expired_matches_total_duration);
  RUN_TEST(test_dot_count_is_one_per_page_up_to_the_cap);
  RUN_TEST(test_active_dot_is_one_to_one_when_pages_fit);
  RUN_TEST(test_active_dot_spreads_across_dots_when_pages_exceed_cap);
  RUN_TEST(test_active_dot_clamps_out_of_range_input);
  RUN_TEST(test_short_names_pass_through);
  RUN_TEST(test_name_at_the_limit_is_untouched);
  RUN_TEST(test_long_names_are_truncated_with_an_ellipsis);
  RUN_TEST(test_name_never_overruns_a_small_buffer);
  RUN_TEST(test_truncation_does_not_split_a_utf8_character);
  RUN_TEST(test_null_inputs_are_safe);
  return UNITY_END();
}
