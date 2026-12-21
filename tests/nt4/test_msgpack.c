#include "nt4_msgpack.h"

#include <string.h>

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_read_uint_positive_fixint(void) {
  const uint8_t data[] = {0x2A};
  size_t pos = 0;
  uint64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(0x2A, value);
  TEST_ASSERT_EQUAL_size_t(1, pos);
}

static void test_read_uint_widths(void) {
  const uint8_t u8[] = {0xCC, 0xFF};
  const uint8_t u16[] = {0xCD, 0x01, 0x00};
  const uint8_t u32[] = {0xCE, 0x00, 0x01, 0x00, 0x00};
  const uint8_t u64[] = {0xCF, 0, 0, 0, 1, 0, 0, 0, 0};
  size_t pos;
  uint64_t value;

  pos = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(u8, sizeof(u8), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(0xFF, value);
  TEST_ASSERT_EQUAL_size_t(2, pos);

  pos = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(u16, sizeof(u16), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(0x0100, value);

  pos = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(u32, sizeof(u32), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(0x00010000, value);

  pos = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(u64, sizeof(u64), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(0x0100000000ULL, value);
}

static void test_read_uint_truncated_width_fails(void) {
  const uint8_t data[] = {0xCE, 0x00, 0x01};  // claims 4 bytes, only has 2
  size_t pos = 0;
  uint64_t value = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_uint(data, sizeof(data), &pos, &value));
}

static void test_read_uint_empty_buffer_fails(void) {
  size_t pos = 0;
  uint64_t value = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_uint(NULL, 0, &pos, &value));
}

static void test_read_uint_negative_fixint_marker_rejected(void) {
  // 0xE0..0xFF are negative fixints, not valid as an unsigned value here.
  const uint8_t data[] = {0xFF};
  size_t pos = 0;
  uint64_t value = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_uint(data, sizeof(data), &pos, &value));
}

static void test_read_uint_signed_marker_positive_decodes(void) {
  // ntcore stamps binary-frame records with full-width 0xD3 timestamps,
  // so signed markers must decode while non-negative.
  const uint8_t i8[] = {0xD0, 0x64};                                            // int8 100
  const uint8_t ts[] = {0xD3, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00};  // 2^32
  size_t pos;
  uint64_t value;

  pos = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(i8, sizeof(i8), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(100, value);
  TEST_ASSERT_EQUAL_size_t(2, pos);

  pos = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(ts, sizeof(ts), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(0x0100000000ULL, value);
  TEST_ASSERT_EQUAL_size_t(9, pos);
}

static void test_read_uint_signed_marker_negative_rejected(void) {
  // A signed marker with its width's sign bit set has no unsigned reading:
  // reject it instead of wrapping to a huge positive.
  const uint8_t i8[] = {0xD0, 0x9C};                                             // int8 -100
  const uint8_t i16[] = {0xD1, 0xFC, 0x18};                                      // int16 -1000
  const uint8_t i64[] = {0xD3, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};  // -1
  size_t pos;
  uint64_t value;

  pos = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_uint(i8, sizeof(i8), &pos, &value));

  pos = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_uint(i16, sizeof(i16), &pos, &value));

  pos = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_uint(i64, sizeof(i64), &pos, &value));
}

static void test_read_int_positive_fixint(void) {
  const uint8_t data[] = {0x10};
  size_t pos = 0;
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_int(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_INT64(16, value);
}

static void test_read_int_negative_fixint(void) {
  const uint8_t data[] = {0xFF};  // -1 as a negative fixint
  size_t pos = 0;
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_int(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_INT64(-1, value);
}

static void test_read_int_sign_extends_int8(void) {
  const uint8_t data[] = {0xD0, 0x9C};  // int8 -100
  size_t pos = 0;
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_int(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_INT64(-100, value);
}

static void test_read_int_sign_extends_int16(void) {
  const uint8_t data[] = {0xD1, 0xFC, 0x18};  // int16 -1000
  size_t pos = 0;
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_int(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_INT64(-1000, value);
}

static void test_read_int_sign_extends_int32(void) {
  const uint8_t data[] = {0xD2, 0xFF, 0xFF, 0xFC, 0x18};  // int32 -1000
  size_t pos = 0;
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_int(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_INT64(-1000, value);
}

static void test_read_int_full_width_int64(void) {
  const uint8_t data[] = {0xD3, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};  // -1
  size_t pos = 0;
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_int(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_INT64(-1, value);
}

static void test_read_int_via_unsigned_marker(void) {
  const uint8_t data[] = {0xCD, 0x03, 0xE8};  // uint16 1000
  size_t pos = 0;
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_int(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_INT64(1000, value);
}

static void test_read_double_valid(void) {
  // 3.5 as IEEE-754 double, big-endian on the wire.
  const uint8_t data[] = {0xCB, 0x40, 0x0C, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  size_t pos = 0;
  double value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_double(data, sizeof(data), &pos, &value));
  TEST_ASSERT_EQUAL_DOUBLE(3.5, value);
  TEST_ASSERT_EQUAL_size_t(9, pos);
}

static void test_read_double_wrong_marker_fails(void) {
  const uint8_t data[] = {0xCA, 0, 0, 0, 0, 0, 0, 0, 0};  // float32 marker, not float64
  size_t pos = 0;
  double value = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_double(data, sizeof(data), &pos, &value));
}

static void test_read_double_truncated_fails(void) {
  const uint8_t data[] = {0xCB, 0x40, 0x0C};
  size_t pos = 0;
  double value = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_double(data, sizeof(data), &pos, &value));
}

static void test_read_string_fixstr(void) {
  const uint8_t data[] = {0xA5, 'h', 'e', 'l', 'l', 'o'};
  size_t pos = 0;
  char out[16];
  TEST_ASSERT_TRUE(nt4_msgpack_read_string(data, sizeof(data), &pos, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("hello", out);
  TEST_ASSERT_EQUAL_size_t(6, pos);
}

static void test_read_string_str8(void) {
  const uint8_t data[] = {0xD9, 3, 'a', 'b', 'c'};
  size_t pos = 0;
  char out[16];
  TEST_ASSERT_TRUE(nt4_msgpack_read_string(data, sizeof(data), &pos, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("abc", out);
}

static void test_read_string_str16(void) {
  uint8_t data[3 + 300];
  data[0] = 0xDA;
  data[1] = (300 >> 8) & 0xFF;
  data[2] = 300 & 0xFF;
  memset(data + 3, 'x', 300);
  size_t pos = 0;
  char out[301];
  TEST_ASSERT_TRUE(nt4_msgpack_read_string(data, sizeof(data), &pos, out, sizeof(out)));
  TEST_ASSERT_EQUAL_size_t(300, strlen(out));
  TEST_ASSERT_EQUAL_size_t(303, pos);
}

static void test_read_string_empty(void) {
  const uint8_t data[] = {0xA0};
  size_t pos = 0;
  char out[4];
  TEST_ASSERT_TRUE(nt4_msgpack_read_string(data, sizeof(data), &pos, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
}

static void test_read_string_output_too_small_fails(void) {
  const uint8_t data[] = {0xA5, 'h', 'e', 'l', 'l', 'o'};
  size_t pos = 0;
  char out[4];  // "hello" + NUL needs 6
  TEST_ASSERT_FALSE(nt4_msgpack_read_string(data, sizeof(data), &pos, out, sizeof(out)));
}

static void test_read_string_truncated_data_fails(void) {
  const uint8_t data[] = {0xA5, 'h', 'e'};  // claims 5 bytes, only 2 present
  size_t pos = 0;
  char out[16];
  TEST_ASSERT_FALSE(nt4_msgpack_read_string(data, sizeof(data), &pos, out, sizeof(out)));
}

static void test_read_raw_bin8(void) {
  const uint8_t data[] = {0xC4, 3, 0xAA, 0xBB, 0xCC};
  size_t pos = 0;
  uint8_t out[16];
  size_t out_len = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_raw(data, sizeof(data), &pos, out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(3, out_len);
  TEST_ASSERT_EQUAL_UINT8(0xAA, out[0]);
  TEST_ASSERT_EQUAL_UINT8(0xBB, out[1]);
  TEST_ASSERT_EQUAL_UINT8(0xCC, out[2]);
  TEST_ASSERT_EQUAL_size_t(5, pos);
}

static void test_read_raw_bin16(void) {
  uint8_t data[3 + 300];
  data[0] = 0xC5;
  data[1] = (300 >> 8) & 0xFF;
  data[2] = 300 & 0xFF;
  memset(data + 3, 0x7E, 300);
  size_t pos = 0;
  uint8_t out[300];
  size_t out_len = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_raw(data, sizeof(data), &pos, out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(300, out_len);
  TEST_ASSERT_EQUAL_size_t(303, pos);
}

// Unlike read_string, a byte string of exactly out_size bytes fits --
// there's no NUL terminator to also make room for.
static void test_read_raw_exact_fit_succeeds(void) {
  const uint8_t data[] = {0xC4, 2, 0x01, 0x02};
  size_t pos = 0;
  uint8_t out[2];
  size_t out_len = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_raw(data, sizeof(data), &pos, out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(2, out_len);
}

static void test_read_raw_output_too_small_fails(void) {
  const uint8_t data[] = {0xC4, 3, 0x01, 0x02, 0x03};
  size_t pos = 0;
  uint8_t out[2];
  size_t out_len = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_raw(data, sizeof(data), &pos, out, sizeof(out), &out_len));
}

static void test_read_raw_truncated_data_fails(void) {
  const uint8_t data[] = {0xC4, 5, 0x01, 0x02};  // claims 5 bytes, only 2 present
  size_t pos = 0;
  uint8_t out[16];
  size_t out_len = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_raw(data, sizeof(data), &pos, out, sizeof(out), &out_len));
}

static void test_read_raw_wrong_marker_fails(void) {
  const uint8_t data[] = {0xA5, 'h', 'e', 'l', 'l', 'o'};  // fixstr, not bin
  size_t pos = 0;
  uint8_t out[16];
  size_t out_len = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_raw(data, sizeof(data), &pos, out, sizeof(out), &out_len));
}

static void test_read_string_array_fixarray_single_element(void) {
  // fixarray(1) [ "mjpg:http://10.0.0.2:1181/?action=stream" ] -- the real
  // shape confirmed against a live pyntcore server publishing WPILib
  // CameraServer's "/CameraPublisher/<name>/streams".
  const uint8_t data[] = {0x91, 0xD9, 40,  'm', 'j', 'p', 'g', ':', 'h', 't', 't',
                          'p',  ':',  '/', '/', '1', '0', '.', '0', '.', '0', '.',
                          '2',  ':',  '1', '1', '8', '1', '/', '?', 'a', 'c', 't',
                          'i',  'o',  'n', '=', 's', 't', 'r', 'e', 'a', 'm'};
  size_t pos = 0;
  uint8_t out[128];
  size_t element_count = 0;
  size_t total_len = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_array_strict(data, sizeof(data), &pos, out, sizeof(out),
                                                        4, &element_count, &total_len));
  TEST_ASSERT_EQUAL_size_t(1, element_count);
  TEST_ASSERT_EQUAL_STRING("mjpg:http://10.0.0.2:1181/?action=stream", (const char *)out);
  TEST_ASSERT_EQUAL_size_t(strlen((const char *)out) + 1, total_len);
}

static void test_read_string_array_multiple_elements_pack_back_to_back(void) {
  const uint8_t data[] = {0x92, 0xA3, 'a', 'b', 'c', 0xA2, 'd', 'e'};
  size_t pos = 0;
  uint8_t out[16];
  size_t element_count = 0;
  size_t total_len = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_array_strict(data, sizeof(data), &pos, out, sizeof(out),
                                                        4, &element_count, &total_len));
  TEST_ASSERT_EQUAL_size_t(2, element_count);
  TEST_ASSERT_EQUAL_size_t(7, total_len);  // "abc\0de\0"
  TEST_ASSERT_EQUAL_STRING("abc", (const char *)out);
  TEST_ASSERT_EQUAL_STRING("de", (const char *)(out + 4));
}

static void test_read_string_array_empty(void) {
  const uint8_t data[] = {0x90};  // fixarray(0)
  size_t pos = 0;
  uint8_t out[16];
  size_t element_count = 123;
  size_t total_len = 456;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_array_strict(data, sizeof(data), &pos, out, sizeof(out),
                                                        4, &element_count, &total_len));
  TEST_ASSERT_EQUAL_size_t(0, element_count);
  TEST_ASSERT_EQUAL_size_t(0, total_len);
}

static void test_read_string_array_array16(void) {
  // array16 header claiming 1 element -- exercises the wider-count marker,
  // not just fixarray's inline count.
  const uint8_t data[] = {0xDC, 0x00, 0x01, 0xA1, 'x'};
  size_t pos = 0;
  uint8_t out[16];
  size_t element_count = 0;
  size_t total_len = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_array_strict(data, sizeof(data), &pos, out, sizeof(out),
                                                        4, &element_count, &total_len));
  TEST_ASSERT_EQUAL_size_t(1, element_count);
  TEST_ASSERT_EQUAL_STRING("x", (const char *)out);
}

static void test_read_string_array_too_many_elements_fails(void) {
  const uint8_t data[] = {0x95, 0xA1, 'a', 0xA1, 'b', 0xA1,
                          'c',  0xA1, 'd', 0xA1, 'e'};  // 5 > max 4
  size_t pos = 0;
  uint8_t out[16];
  size_t element_count = 0;
  size_t total_len = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_string_array_strict(data, sizeof(data), &pos, out, sizeof(out),
                                                         4, &element_count, &total_len));
}

static void test_read_string_array_element_overflows_output_fails(void) {
  const uint8_t data[] = {0x91, 0xA5, 'h', 'e', 'l', 'l', 'o'};
  size_t pos = 0;
  uint8_t out[4];  // "hello" + NUL needs 6
  size_t element_count = 0;
  size_t total_len = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_string_array_strict(data, sizeof(data), &pos, out, sizeof(out),
                                                         4, &element_count, &total_len));
}

static void test_read_string_array_wrong_marker_fails(void) {
  const uint8_t data[] = {0xA5, 'h', 'e', 'l', 'l', 'o'};  // fixstr, not an array
  size_t pos = 0;
  uint8_t out[16];
  size_t element_count = 0;
  size_t total_len = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_string_array_strict(data, sizeof(data), &pos, out, sizeof(out),
                                                         4, &element_count, &total_len));
}

static void test_read_string_array_filtered_keeps_prefix_and_consumes_all(void) {
  // fixarray(3): "whep:x", "mjpg:a", "mjpg:b", then a trailing marker byte.
  const uint8_t data[] = {0x93, 0xA6, 'w', 'h',  'e', 'p', ':', 'x', 0xA6, 'm', 'j', 'p',
                          'g',  ':',  'a', 0xA6, 'm', 'j', 'p', 'g', ':',  'b', 0xC3};
  size_t pos = 0;
  uint8_t out[32];
  size_t count = 0, total = 0, dropped = 99;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_array_keep_prefix(
      data, sizeof(data), &pos, out, sizeof(out), 4, "mjpg:", &count, &total, &dropped));
  TEST_ASSERT_EQUAL_size_t(2, count);
  TEST_ASSERT_EQUAL_size_t(14, total);
  TEST_ASSERT_EQUAL_size_t(0, dropped);
  TEST_ASSERT_EQUAL_STRING("mjpg:a", (const char *)out);
  TEST_ASSERT_EQUAL_STRING("mjpg:b", (const char *)out + 7);
  TEST_ASSERT_EQUAL_size_t(sizeof(data) - 1, pos);
}

static void test_read_string_array_filtered_is_case_sensitive(void) {
  const uint8_t data[] = {0x91, 0xA6, 'M', 'J', 'P', 'G', ':', 'a'};
  size_t pos = 0;
  uint8_t out[16];
  size_t count = 9, total = 9;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_array_keep_prefix(
      data, sizeof(data), &pos, out, sizeof(out), 4, "mjpg:", &count, &total, NULL));
  TEST_ASSERT_EQUAL_size_t(0, count);
  TEST_ASSERT_EQUAL_size_t(0, total);
  TEST_ASSERT_EQUAL_size_t(sizeof(data), pos);
}

static void test_read_string_array_filtered_truncates_when_full(void) {
  const uint8_t data[] = {0x93, 0xA6, 'm', 'j', 'p',  'g', ':', 'a', 0xA6, 'm', 'j',
                          'p',  'g',  ':', 'b', 0xA6, 'm', 'j', 'p', 'g',  ':', 'c'};
  size_t pos = 0;
  uint8_t out[14];  // room for two 6-char entries + NULs only
  size_t count = 0, total = 0, dropped = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_array_keep_prefix(
      data, sizeof(data), &pos, out, sizeof(out), 4, "mjpg:", &count, &total, &dropped));
  TEST_ASSERT_EQUAL_size_t(2, count);
  TEST_ASSERT_EQUAL_size_t(1, dropped);
  TEST_ASSERT_EQUAL_size_t(sizeof(data), pos);
}

static void test_read_string_array_filtered_non_string_element_fails(void) {
  const uint8_t data[] = {0x91, 0x05};
  size_t pos = 0;
  uint8_t out[16];
  size_t count = 0, total = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_string_array_keep_prefix(
      data, sizeof(data), &pos, out, sizeof(out), 4, "mjpg:", &count, &total, NULL));
}

static void test_read_string_array_filtered_truncated_buffer_fails(void) {
  const uint8_t data[] = {0x92, 0xA6, 'm', 'j', 'p', 'g', ':', 'a'};  // claims 2, has 1
  size_t pos = 0;
  uint8_t out[16];
  size_t count = 0, total = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_string_array_keep_prefix(
      data, sizeof(data), &pos, out, sizeof(out), 4, "mjpg:", &count, &total, NULL));
}

static void test_write_string_fixstr_roundtrips_through_read(void) {
  uint8_t buf[16];
  const size_t len = nt4_msgpack_write_string("hello", 5, buf, sizeof(buf));
  TEST_ASSERT_GREATER_THAN(0, len);
  TEST_ASSERT_EQUAL_HEX8(0xA5, buf[0]);

  size_t pos = 0;
  char out[16];
  TEST_ASSERT_TRUE(nt4_msgpack_read_string(buf, len, &pos, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("hello", out);
  TEST_ASSERT_EQUAL_size_t(len, pos);
}

static void test_write_string_uses_str8_at_32_bytes(void) {
  char message[32];
  memset(message, 'a', sizeof(message));
  uint8_t buf[40];
  const size_t len = nt4_msgpack_write_string(message, sizeof(message), buf, sizeof(buf));
  TEST_ASSERT_GREATER_THAN(0, len);
  TEST_ASSERT_EQUAL_HEX8(0xD9, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(32, buf[1]);

  size_t pos = 0;
  char out[40];
  TEST_ASSERT_TRUE(nt4_msgpack_read_string(buf, len, &pos, out, sizeof(out)));
  TEST_ASSERT_EQUAL_size_t(32, strlen(out));
}

static void test_write_string_uses_str16_at_256_bytes(void) {
  char message[256];
  memset(message, 'b', sizeof(message));
  uint8_t buf[300];
  const size_t len = nt4_msgpack_write_string(message, sizeof(message), buf, sizeof(buf));
  TEST_ASSERT_GREATER_THAN(0, len);
  TEST_ASSERT_EQUAL_HEX8(0xDA, buf[0]);

  size_t pos = 0;
  char out[300];
  TEST_ASSERT_TRUE(nt4_msgpack_read_string(buf, len, &pos, out, sizeof(out)));
  TEST_ASSERT_EQUAL_size_t(256, strlen(out));
}

static void test_write_string_output_buffer_too_small_fails(void) {
  uint8_t buf[3];
  TEST_ASSERT_EQUAL_size_t(0, nt4_msgpack_write_string("hello", 5, buf, sizeof(buf)));
}

static void test_write_uint_roundtrips_through_read(void) {
  uint8_t buf[9];
  TEST_ASSERT_EQUAL_size_t(9, nt4_msgpack_write_uint(1700000000000000ULL, buf, sizeof(buf)));

  size_t pos = 0;
  uint64_t value = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(buf, sizeof(buf), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(1700000000000000ULL, value);
  TEST_ASSERT_EQUAL_size_t(9, pos);
}

static void test_write_uint_zero_roundtrips(void) {
  uint8_t buf[9];
  TEST_ASSERT_EQUAL_size_t(9, nt4_msgpack_write_uint(0, buf, sizeof(buf)));

  size_t pos = 0;
  uint64_t value = 123;  // seeded non-zero, to confirm the read actually overwrites it
  TEST_ASSERT_TRUE(nt4_msgpack_read_uint(buf, sizeof(buf), &pos, &value));
  TEST_ASSERT_EQUAL_UINT64(0, value);
}

static void test_write_uint_output_buffer_too_small_fails(void) {
  uint8_t buf[8];  // one byte short of the required 9
  TEST_ASSERT_EQUAL_size_t(0, nt4_msgpack_write_uint(42, buf, sizeof(buf)));
}

static void test_read_string_view_points_into_buffer(void) {
  const uint8_t data[] = {0xA3, 'a', 'b', 'c', 0xFF};
  size_t pos = 0;
  const char *text = NULL;
  size_t len = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_view(data, sizeof(data), &pos, &text, &len));
  TEST_ASSERT_EQUAL_PTR(data + 1, text);
  TEST_ASSERT_EQUAL_size_t(3, len);
  TEST_ASSERT_EQUAL_size_t(4, pos);
}

// BEHAVIOR: NT4-RX-001
static void test_read_string_accepts_str32(void) {
  const uint8_t data[] = {0xDB, 0x00, 0x00, 0x00, 0x02, 'h', 'i'};
  size_t pos = 0;
  char out[8];
  TEST_ASSERT_TRUE(nt4_msgpack_read_string(data, sizeof(data), &pos, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("hi", out);
  TEST_ASSERT_EQUAL_size_t(sizeof(data), pos);
}

static void test_read_string_view_rejects_length_past_end(void) {
  // A str32 claiming 4 GiB must fail cleanly, not overflow pos + len.
  const uint8_t data[] = {0xDB, 0xFF, 0xFF, 0xFF, 0xFF, 'x'};
  size_t pos = 0;
  const char *text = NULL;
  size_t len = 0;
  TEST_ASSERT_FALSE(nt4_msgpack_read_string_view(data, sizeof(data), &pos, &text, &len));
}

static void test_read_raw_view_points_into_buffer(void) {
  const uint8_t data[] = {0xC4, 0x02, 0x10, 0x20};
  size_t pos = 0;
  const uint8_t *bytes = NULL;
  size_t len = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_raw_view(data, sizeof(data), &pos, &bytes, &len));
  TEST_ASSERT_EQUAL_PTR(data + 2, bytes);
  TEST_ASSERT_EQUAL_size_t(2, len);
}

static void test_string_array_accepts_str32_elements(void) {
  const uint8_t data[] = {0x91, 0xDB, 0x00, 0x00, 0x00, 0x05, 'm', 'j', 'p', 'g', ':'};
  size_t pos = 0;
  uint8_t out[32];
  size_t count = 0, total = 0, dropped = 0;
  TEST_ASSERT_TRUE(nt4_msgpack_read_string_array_keep_prefix(
      data, sizeof(data), &pos, out, sizeof(out), 4, "mjpg:", &count, &total, &dropped));
  TEST_ASSERT_EQUAL_size_t(1, count);
  TEST_ASSERT_EQUAL_STRING("mjpg:", (const char *)out);
}

// Every msgpack type is stepped over to exactly its end.
// BEHAVIOR: NT4-RX-002
static void test_skip_steps_over_every_type(void) {
  static const uint8_t kValues[][12] = {
      {1, 0x05},                           // positive fixint
      {1, 0xFF},                           // negative fixint
      {1, 0xC0},                           // nil
      {1, 0xC3},                           // true
      {3, 0xCD, 0x12, 0x34},               // uint16
      {5, 0xCA, 0x3F, 0x80, 0x00, 0x00},   // float32
      {9, 0xCB, 0, 0, 0, 0, 0, 0, 0, 0},   // float64
      {4, 0xA3, 'a', 'b', 'c'},            // fixstr
      {4, 0xD9, 0x02, 'h', 'i'},           // str8
      {7, 0xDB, 0, 0, 0, 0x02, 'h', 'i'},  // str32
      {5, 0xC5, 0x00, 0x02, 0x01, 0x02},   // bin16
      {3, 0x92, 0x01, 0xC2},               // fixarray [1, false]
      {4, 0x81, 0xA1, 'k', 0x01},          // fixmap {"k": 1}
      {5, 0xDC, 0x00, 0x02, 0x01, 0x02},   // array16 [1, 2]
      {3, 0xD4, 0x01, 0x07},               // fixext1
      {5, 0xC7, 0x02, 0x01, 0xAA, 0xBB},   // ext8, 2 bytes
      {5, 0x91, 0x91, 0x91, 0x91, 0x00},   // nested arrays
  };
  for (size_t i = 0; i < sizeof(kValues) / sizeof(kValues[0]); ++i) {
    const uint8_t n = kValues[i][0];
    uint8_t buf[16];
    memcpy(buf, kValues[i] + 1, n);
    buf[n] = 0x2A;  // a following value the skip must not touch
    size_t pos = 0;
    TEST_ASSERT_EQUAL_MESSAGE(NT4_MSGPACK_SKIP_OK, nt4_msgpack_skip(buf, n + 1u, &pos), "result");
    TEST_ASSERT_EQUAL_size_t_MESSAGE(n, pos, "end");
    // Every proper prefix is truncated, never malformed or OK.
    for (size_t cut = 0; cut < n; ++cut) {
      size_t p = 0;
      TEST_ASSERT_EQUAL(NT4_MSGPACK_SKIP_TRUNCATED, nt4_msgpack_skip(buf, cut, &p));
    }
  }
}

static void test_skip_rejects_reserved_marker_and_deep_nesting(void) {
  const uint8_t reserved[] = {0xC1};
  size_t pos = 0;
  TEST_ASSERT_EQUAL(NT4_MSGPACK_SKIP_MALFORMED, nt4_msgpack_skip(reserved, 1, &pos));

  uint8_t deep[16];
  memset(deep, 0x91, sizeof(deep));  // 16 nested single-element arrays
  pos = 0;
  TEST_ASSERT_EQUAL(NT4_MSGPACK_SKIP_MALFORMED, nt4_msgpack_skip(deep, sizeof(deep), &pos));
}

// A hostile element count must end as soon as the buffer does.
static void test_skip_huge_count_is_truncated_quickly(void) {
  const uint8_t data[] = {0xDD, 0xFF, 0xFF, 0xFF, 0xFF, 0x01, 0x02};
  size_t pos = 0;
  TEST_ASSERT_EQUAL(NT4_MSGPACK_SKIP_TRUNCATED, nt4_msgpack_skip(data, sizeof(data), &pos));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_read_uint_positive_fixint);
  RUN_TEST(test_read_uint_widths);
  RUN_TEST(test_read_uint_truncated_width_fails);
  RUN_TEST(test_read_uint_empty_buffer_fails);
  RUN_TEST(test_read_uint_negative_fixint_marker_rejected);
  RUN_TEST(test_read_uint_signed_marker_positive_decodes);
  RUN_TEST(test_read_uint_signed_marker_negative_rejected);
  RUN_TEST(test_read_int_positive_fixint);
  RUN_TEST(test_read_int_negative_fixint);
  RUN_TEST(test_read_int_sign_extends_int8);
  RUN_TEST(test_read_int_sign_extends_int16);
  RUN_TEST(test_read_int_sign_extends_int32);
  RUN_TEST(test_read_int_full_width_int64);
  RUN_TEST(test_read_int_via_unsigned_marker);
  RUN_TEST(test_read_double_valid);
  RUN_TEST(test_read_double_wrong_marker_fails);
  RUN_TEST(test_read_double_truncated_fails);
  RUN_TEST(test_read_string_fixstr);
  RUN_TEST(test_read_string_str8);
  RUN_TEST(test_read_string_str16);
  RUN_TEST(test_read_string_empty);
  RUN_TEST(test_read_string_output_too_small_fails);
  RUN_TEST(test_read_string_truncated_data_fails);
  RUN_TEST(test_read_raw_bin8);
  RUN_TEST(test_read_raw_bin16);
  RUN_TEST(test_read_raw_exact_fit_succeeds);
  RUN_TEST(test_read_raw_output_too_small_fails);
  RUN_TEST(test_read_raw_truncated_data_fails);
  RUN_TEST(test_read_raw_wrong_marker_fails);
  RUN_TEST(test_read_string_array_fixarray_single_element);
  RUN_TEST(test_read_string_array_multiple_elements_pack_back_to_back);
  RUN_TEST(test_read_string_array_empty);
  RUN_TEST(test_read_string_array_array16);
  RUN_TEST(test_read_string_array_too_many_elements_fails);
  RUN_TEST(test_read_string_array_element_overflows_output_fails);
  RUN_TEST(test_read_string_array_wrong_marker_fails);
  RUN_TEST(test_read_string_array_filtered_keeps_prefix_and_consumes_all);
  RUN_TEST(test_read_string_array_filtered_is_case_sensitive);
  RUN_TEST(test_read_string_array_filtered_truncates_when_full);
  RUN_TEST(test_read_string_array_filtered_non_string_element_fails);
  RUN_TEST(test_read_string_array_filtered_truncated_buffer_fails);
  RUN_TEST(test_write_string_fixstr_roundtrips_through_read);
  RUN_TEST(test_write_string_uses_str8_at_32_bytes);
  RUN_TEST(test_write_string_uses_str16_at_256_bytes);
  RUN_TEST(test_write_string_output_buffer_too_small_fails);
  RUN_TEST(test_write_uint_roundtrips_through_read);
  RUN_TEST(test_write_uint_zero_roundtrips);
  RUN_TEST(test_write_uint_output_buffer_too_small_fails);
  RUN_TEST(test_read_string_view_points_into_buffer);
  RUN_TEST(test_read_string_accepts_str32);
  RUN_TEST(test_read_string_view_rejects_length_past_end);
  RUN_TEST(test_read_raw_view_points_into_buffer);
  RUN_TEST(test_string_array_accepts_str32_elements);
  RUN_TEST(test_skip_steps_over_every_type);
  RUN_TEST(test_skip_rejects_reserved_marker_and_deep_nesting);
  RUN_TEST(test_skip_huge_count_is_truncated_quickly);
  return UNITY_END();
}
