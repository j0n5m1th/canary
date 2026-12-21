// BEHAVIOR: DISP-002 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "drivers/lcd147/st7789_pixel_ops.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_swap_rgb565_bytes_swaps_each_pixel(void) {
  // Two pixels: 0xF800 (red) and 0x07E0 (green), in RP2350 native
  // little-endian memory order.
  uint8_t data[] = {0x00, 0xF8, 0xE0, 0x07};
  st7789::swap_rgb565_bytes(data, sizeof(data));

  const uint8_t expected[] = {0xF8, 0x00, 0x07, 0xE0};
  TEST_ASSERT_EQUAL_MEMORY(expected, data, sizeof(expected));
}

static void test_swap_rgb565_bytes_is_its_own_inverse(void) {
  uint8_t data[] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};
  const uint8_t original[] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};

  st7789::swap_rgb565_bytes(data, sizeof(data));
  TEST_ASSERT_NOT_EQUAL(0, std::memcmp(data, original, sizeof(data)));

  st7789::swap_rgb565_bytes(data, sizeof(data));
  TEST_ASSERT_EQUAL_MEMORY(original, data, sizeof(data));
}

static void test_swap_rgb565_bytes_rounds_down_odd_length(void) {
  // A trailing odd byte is not part of a whole pixel and must be left
  // untouched rather than read/written out of bounds.
  uint8_t data[] = {0x00, 0xF8, 0xAB};
  st7789::swap_rgb565_bytes(data, sizeof(data));

  const uint8_t expected[] = {0xF8, 0x00, 0xAB};
  TEST_ASSERT_EQUAL_MEMORY(expected, data, sizeof(expected));
}

static void test_swap_rgb565_bytes_null_data_is_a_no_op(void) {
  // Must not crash.
  st7789::swap_rgb565_bytes(nullptr, 4);
  TEST_PASS();
}

static void test_swap_rgb565_bytes_zero_length_is_a_no_op(void) {
  uint8_t data[] = {0xAA, 0xBB};
  st7789::swap_rgb565_bytes(data, 0);
  const uint8_t expected[] = {0xAA, 0xBB};
  TEST_ASSERT_EQUAL_MEMORY(expected, data, sizeof(expected));
}

static void test_encode_address_window_big_endian_split(void) {
  uint8_t out[4];
  st7789::encode_address_window(0x0022, 0x00C5, out);  // 34..197
  const uint8_t expected[] = {0x00, 0x22, 0x00, 0xC5};
  TEST_ASSERT_EQUAL_MEMORY(expected, out, sizeof(expected));
}

static void test_encode_address_window_values_above_255(void) {
  uint8_t out[4];
  st7789::encode_address_window(0x0140, 0x0231, out);  // 320..561
  const uint8_t expected[] = {0x01, 0x40, 0x02, 0x31};
  TEST_ASSERT_EQUAL_MEMORY(expected, out, sizeof(expected));
}

static void test_encode_address_window_zero_start(void) {
  uint8_t out[4];
  st7789::encode_address_window(0, 171, out);
  const uint8_t expected[] = {0x00, 0x00, 0x00, 0xAB};
  TEST_ASSERT_EQUAL_MEMORY(expected, out, sizeof(expected));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_swap_rgb565_bytes_swaps_each_pixel);
  RUN_TEST(test_swap_rgb565_bytes_is_its_own_inverse);
  RUN_TEST(test_swap_rgb565_bytes_rounds_down_odd_length);
  RUN_TEST(test_swap_rgb565_bytes_null_data_is_a_no_op);
  RUN_TEST(test_swap_rgb565_bytes_zero_length_is_a_no_op);
  RUN_TEST(test_encode_address_window_big_endian_split);
  RUN_TEST(test_encode_address_window_values_above_255);
  RUN_TEST(test_encode_address_window_zero_start);
  return UNITY_END();
}
