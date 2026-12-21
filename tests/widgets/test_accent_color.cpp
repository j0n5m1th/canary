// BEHAVIOR: PAGE-037, PAGE-038 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "accent_color.h"

#include <cstdint>
#include <cstring>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

// ---------------------------------------------------------------------------
// parse_hex tests
// ---------------------------------------------------------------------------

static void test_parse_hex_with_hash_prefix() {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(accent_color::parse_hex("#66bf0d", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x66bf0d, rgb);
}

static void test_parse_hex_without_hash_prefix() {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(accent_color::parse_hex("66BF0D", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x66bf0d, rgb);
}

static void test_parse_hex_lowercase() {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(accent_color::parse_hex("#ff6600", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0xff6600, rgb);
}

static void test_parse_hex_uppercase() {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(accent_color::parse_hex("#FF6600", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0xff6600, rgb);
}

static void test_parse_hex_mixed_case() {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(accent_color::parse_hex("#FfAaBb", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0xffaabb, rgb);
}

static void test_parse_hex_rejects_nullptr_text() {
  uint32_t rgb = 0x12345678;
  TEST_ASSERT_FALSE(accent_color::parse_hex(nullptr, &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rgb);  // untouched
}

static void test_parse_hex_rejects_nullptr_output() {
  TEST_ASSERT_FALSE(accent_color::parse_hex("#66bf0d", nullptr));
}

static void test_parse_hex_rejects_empty_string() {
  uint32_t rgb = 0x12345678;
  TEST_ASSERT_FALSE(accent_color::parse_hex("", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rgb);
}

static void test_parse_hex_rejects_5_digits() {
  uint32_t rgb = 0x12345678;
  TEST_ASSERT_FALSE(accent_color::parse_hex("#12345", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rgb);
}

static void test_parse_hex_rejects_7_digits() {
  uint32_t rgb = 0x12345678;
  TEST_ASSERT_FALSE(accent_color::parse_hex("#1234567", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rgb);
}

static void test_parse_hex_rejects_non_hex_characters() {
  uint32_t rgb = 0x12345678;
  TEST_ASSERT_FALSE(accent_color::parse_hex("#12345g", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rgb);
}

static void test_parse_hex_rejects_leading_space() {
  uint32_t rgb = 0x12345678;
  TEST_ASSERT_FALSE(accent_color::parse_hex(" #112233", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rgb);
}

static void test_parse_hex_rejects_0x_prefix() {
  uint32_t rgb = 0x12345678;
  TEST_ASSERT_FALSE(accent_color::parse_hex("0x112233", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rgb);
}

static void test_parse_hex_rejects_double_hash() {
  uint32_t rgb = 0x12345678;
  TEST_ASSERT_FALSE(accent_color::parse_hex("##112233", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rgb);
}

// ---------------------------------------------------------------------------
// darker tests
// ---------------------------------------------------------------------------

static void test_darker_reduces_all_channels() {
  // darker(0xffffff) = 0xffffff - 0xffffff/5 = (255-51, 255-51, 255-51) = 0xcccccc
  TEST_ASSERT_EQUAL_HEX32(0xcccccc, accent_color::darker(0xffffff));
}

static void test_darker_of_black_is_black() {
  TEST_ASSERT_EQUAL_HEX32(0x000000, accent_color::darker(0x000000));
}

static void test_darker_scales_by_4_5() {
  // darker(0x50) = 0x50 - 0x50/5 = 80 - 16 = 64 = 0x40
  TEST_ASSERT_EQUAL_HEX32(0x404040, accent_color::darker(0x505050));
}

// ---------------------------------------------------------------------------
// lighter tests
// ---------------------------------------------------------------------------

static void test_lighter_increases_all_channels() {
  // lighter(0x000000) = 0x000000 + (0xff - 0x000000)/5 = (51, 51, 51) = 0x333333
  TEST_ASSERT_EQUAL_HEX32(0x333333, accent_color::lighter(0x000000));
}

static void test_lighter_of_white_is_white() {
  TEST_ASSERT_EQUAL_HEX32(0xffffff, accent_color::lighter(0xffffff));
}

static void test_lighter_scales_by_1_2() {
  // lighter(0xaa) = 0xaa + (0xff - 0xaa)/5 = 170 + 17 = 187 = 0xbb
  TEST_ASSERT_EQUAL_HEX32(0xbbbbbb, accent_color::lighter(0xaaaaaa));
}

// ---------------------------------------------------------------------------
// resolve tests
// ---------------------------------------------------------------------------

static void test_resolve_returns_default_when_have_value_is_false() {
  uint32_t result = accent_color::resolve("anything", false);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, result);
}

static void test_resolve_returns_default_when_text_is_nullptr() {
  uint32_t result = accent_color::resolve(nullptr, true);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, result);
}

static void test_resolve_returns_default_when_both_are_false() {
  uint32_t result = accent_color::resolve(nullptr, false);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, result);
}

static void test_resolve_parses_valid_hex_string() {
  uint32_t result = accent_color::resolve("#ff6600", true);
  TEST_ASSERT_EQUAL_HEX32(0xff6600, result);
}

static void test_resolve_parses_hex_without_hash() {
  uint32_t result = accent_color::resolve("112233", true);
  TEST_ASSERT_EQUAL_HEX32(0x112233, result);
}

static void test_resolve_returns_default_for_invalid_hex() {
  uint32_t result = accent_color::resolve("banana", true);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, result);
}

static void test_resolve_returns_default_for_empty_string() {
  uint32_t result = accent_color::resolve("", true);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, result);
}

static void test_is_light_picks_dark_text_for_yellow_and_light_text_for_green() {
  TEST_ASSERT_TRUE(accent_color::is_light(0xccc000));
  TEST_ASSERT_TRUE(accent_color::is_light(0xffffff));
  TEST_ASSERT_FALSE(accent_color::is_light(0x4da10c));
  TEST_ASSERT_FALSE(accent_color::is_light(0x000000));
}

int main(void) {
  UNITY_BEGIN();

  // parse_hex tests
  RUN_TEST(test_parse_hex_with_hash_prefix);
  RUN_TEST(test_parse_hex_without_hash_prefix);
  RUN_TEST(test_parse_hex_lowercase);
  RUN_TEST(test_parse_hex_uppercase);
  RUN_TEST(test_parse_hex_mixed_case);
  RUN_TEST(test_parse_hex_rejects_nullptr_text);
  RUN_TEST(test_parse_hex_rejects_nullptr_output);
  RUN_TEST(test_parse_hex_rejects_empty_string);
  RUN_TEST(test_parse_hex_rejects_5_digits);
  RUN_TEST(test_parse_hex_rejects_7_digits);
  RUN_TEST(test_parse_hex_rejects_non_hex_characters);
  RUN_TEST(test_parse_hex_rejects_leading_space);
  RUN_TEST(test_parse_hex_rejects_0x_prefix);
  RUN_TEST(test_parse_hex_rejects_double_hash);

  // darker tests
  RUN_TEST(test_darker_reduces_all_channels);
  RUN_TEST(test_darker_of_black_is_black);
  RUN_TEST(test_darker_scales_by_4_5);

  // lighter tests
  RUN_TEST(test_lighter_increases_all_channels);
  RUN_TEST(test_lighter_of_white_is_white);
  RUN_TEST(test_lighter_scales_by_1_2);

  // resolve tests
  RUN_TEST(test_resolve_returns_default_when_have_value_is_false);
  RUN_TEST(test_resolve_returns_default_when_text_is_nullptr);
  RUN_TEST(test_resolve_returns_default_when_both_are_false);
  RUN_TEST(test_resolve_parses_valid_hex_string);
  RUN_TEST(test_resolve_parses_hex_without_hash);
  RUN_TEST(test_resolve_returns_default_for_invalid_hex);
  RUN_TEST(test_resolve_returns_default_for_empty_string);
  RUN_TEST(test_is_light_picks_dark_text_for_yellow_and_light_text_for_green);

  return UNITY_END();
}
