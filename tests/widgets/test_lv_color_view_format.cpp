#include "lv_color_view_format.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_parse_hex_color_six_digit(void) {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(lv_color_view::parse_hex_color("#66bf0d", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x66bf0d, rgb);
}

static void test_parse_hex_color_is_case_insensitive(void) {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(lv_color_view::parse_hex_color("#66BF0D", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x66bf0d, rgb);
}

static void test_parse_hex_color_eight_digit_ignores_alpha(void) {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(lv_color_view::parse_hex_color("#66bf0dff", &rgb));
  TEST_ASSERT_EQUAL_HEX32(0x66bf0d, rgb);
}

static void test_parse_hex_color_missing_hash_fails(void) {
  uint32_t rgb = 0;
  TEST_ASSERT_FALSE(lv_color_view::parse_hex_color("66bf0d", &rgb));
}

static void test_parse_hex_color_wrong_length_fails(void) {
  uint32_t rgb = 0;
  TEST_ASSERT_FALSE(lv_color_view::parse_hex_color("#fff", &rgb));
  TEST_ASSERT_FALSE(lv_color_view::parse_hex_color("#66bf0d0", &rgb));
}

static void test_parse_hex_color_non_hex_digit_fails(void) {
  uint32_t rgb = 0;
  TEST_ASSERT_FALSE(lv_color_view::parse_hex_color("#66bfzd", &rgb));
}

static void test_parse_hex_color_null_input_fails(void) {
  uint32_t rgb = 0;
  TEST_ASSERT_FALSE(lv_color_view::parse_hex_color(nullptr, &rgb));
}

static void test_palette_slot_for_state(void) {
  TEST_ASSERT_TRUE(lv_color_view::palette_slot_for_state(0) == lv_color_view::PaletteSlot::kGood);
  TEST_ASSERT_TRUE(lv_color_view::palette_slot_for_state(1) ==
                   lv_color_view::PaletteSlot::kWarning);
  TEST_ASSERT_TRUE(lv_color_view::palette_slot_for_state(2) == lv_color_view::PaletteSlot::kDanger);
  TEST_ASSERT_TRUE(lv_color_view::palette_slot_for_state(3) == lv_color_view::PaletteSlot::kInfo);
}

static void test_palette_slot_for_state_out_of_range_is_pending(void) {
  TEST_ASSERT_TRUE(lv_color_view::palette_slot_for_state(4) ==
                   lv_color_view::PaletteSlot::kPending);
  TEST_ASSERT_TRUE(lv_color_view::palette_slot_for_state(-1) ==
                   lv_color_view::PaletteSlot::kPending);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_hex_color_six_digit);
  RUN_TEST(test_parse_hex_color_is_case_insensitive);
  RUN_TEST(test_parse_hex_color_eight_digit_ignores_alpha);
  RUN_TEST(test_parse_hex_color_missing_hash_fails);
  RUN_TEST(test_parse_hex_color_wrong_length_fails);
  RUN_TEST(test_parse_hex_color_non_hex_digit_fails);
  RUN_TEST(test_parse_hex_color_null_input_fails);
  RUN_TEST(test_palette_slot_for_state);
  RUN_TEST(test_palette_slot_for_state_out_of_range_is_pending);
  return UNITY_END();
}
