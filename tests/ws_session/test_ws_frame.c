#include "ws_session/ws_frame.h"

#include <string.h>

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_parse_header_incomplete_with_zero_bytes(void) {
  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INCOMPLETE, ws_parse_header(NULL, 0, &header));
}

static void test_parse_header_incomplete_waiting_for_extended_length(void) {
  const uint8_t data[] = {0x82, 0xFE};  // binary frame, 126-length marker, no length bytes yet
  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INCOMPLETE, ws_parse_header(data, sizeof(data), &header));
}

static void test_parse_header_incomplete_waiting_for_payload(void) {
  const uint8_t data[] = {0x81, 0x05, 'h', 'i'};  // says 5 bytes of text, only 2 present
  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INCOMPLETE, ws_parse_header(data, sizeof(data), &header));
}

static void test_parse_header_small_unmasked_text(void) {
  const uint8_t data[] = {0x81, 0x02, 'h', 'i'};
  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(data, sizeof(data), &header));
  TEST_ASSERT_EQUAL_INT(WS_OP_TEXT, header.opcode);
  TEST_ASSERT_FALSE(header.masked);
  TEST_ASSERT_EQUAL_size_t(2, header.payload_offset);
  TEST_ASSERT_EQUAL_size_t(2, header.payload_len);
  TEST_ASSERT_EQUAL_size_t(4, header.frame_len);
}

static void test_parse_header_extended_16bit_length(void) {
  uint8_t data[4 + 300];
  data[0] = 0x82;  // binary
  data[1] = 126;
  data[2] = (300 >> 8) & 0xFF;
  data[3] = 300 & 0xFF;
  memset(data + 4, 0xAB, 300);

  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(data, sizeof(data), &header));
  TEST_ASSERT_EQUAL_size_t(4, header.payload_offset);
  TEST_ASSERT_EQUAL_size_t(300, header.payload_len);
  TEST_ASSERT_EQUAL_size_t(304, header.frame_len);
}

// A 127-form header for `len` payload bytes, mask bit optional, then `present` payload bytes.
static size_t wide_frame(uint8_t *out, uint64_t len, bool masked, size_t present) {
  out[0] = 0x82;
  out[1] = (uint8_t)(0x7F | (masked ? 0x80 : 0));
  for (int i = 0; i < 8; ++i) {
    out[2 + i] = (uint8_t)(len >> (56 - 8 * i));
  }
  size_t pos = 10;
  if (masked) {
    memset(out + pos, 0x55, 4);
    pos += 4;
  }
  memset(out + pos, 0xAB, present);
  return pos + present;
}

static uint8_t s_wide[70100];

static void test_parse_header_64bit_length_needs_all_ten_header_bytes(void) {
  ws_frame_header_t header;
  const size_t len = wide_frame(s_wide, 70000, false, 0);
  for (size_t n = 2; n < len; ++n) {
    TEST_ASSERT_EQUAL_INT(WS_PARSE_INCOMPLETE, ws_parse_header(s_wide, n, &header));
  }
}

static void test_parse_header_64bit_length_waits_for_the_payload(void) {
  ws_frame_header_t header;
  const size_t len = wide_frame(s_wide, 70000, false, 1000);
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INCOMPLETE, ws_parse_header(s_wide, len, &header));
  const size_t almost = wide_frame(s_wide, 70000, false, 69999);
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INCOMPLETE, ws_parse_header(s_wide, almost, &header));
}

static void test_parse_header_64bit_length_whole_frame(void) {
  ws_frame_header_t header;
  const size_t len = wide_frame(s_wide, 70000, false, 70000);
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(s_wide, len, &header));
  TEST_ASSERT_EQUAL_INT(WS_OP_BINARY, header.opcode);
  TEST_ASSERT_FALSE(header.masked);
  TEST_ASSERT_EQUAL_size_t(10, header.payload_offset);
  TEST_ASSERT_EQUAL_size_t(70000, header.payload_len);
  TEST_ASSERT_EQUAL_size_t(70010, header.frame_len);
}

static void test_parse_header_64bit_length_masked_accounts_for_mask_key(void) {
  ws_frame_header_t header;
  const size_t len = wide_frame(s_wide, 70000, true, 70000);
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(s_wide, len, &header));
  TEST_ASSERT_TRUE(header.masked);
  TEST_ASSERT_EQUAL_size_t(14, header.payload_offset);
  TEST_ASSERT_EQUAL_size_t(70000, header.payload_len);
  TEST_ASSERT_EQUAL_size_t(70014, header.frame_len);
}

static void test_parse_header_64bit_form_may_carry_a_short_payload(void) {
  const uint8_t data[] = {0x81, 0x7F, 0, 0, 0, 0, 0, 0, 0, 2, 'h', 'i'};
  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(data, sizeof(data), &header));
  TEST_ASSERT_EQUAL_size_t(10, header.payload_offset);
  TEST_ASSERT_EQUAL_size_t(2, header.payload_len);
  TEST_ASSERT_EQUAL_size_t(12, header.frame_len);
}

static void test_parse_header_64bit_length_at_the_cap_is_accepted(void) {
  ws_frame_header_t header;
  const size_t len = wide_frame(s_wide, WS_MAX_PAYLOAD_LEN, false, 0);
  // Only the header is here, so the frame is incomplete, not invalid.
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INCOMPLETE, ws_parse_header(s_wide, len, &header));
}

static void test_parse_header_64bit_length_with_top_bit_set_is_invalid(void) {
  ws_frame_header_t header;
  size_t len = wide_frame(s_wide, 70000, false, 0);
  s_wide[2] = 0x80;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INVALID, ws_parse_header(s_wide, len, &header));
  len = wide_frame(s_wide, 70000, false, 0);
  s_wide[2] = 0xFF;  // 0xFF00... also has the top bit set
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INVALID, ws_parse_header(s_wide, len, &header));
}

static void test_parse_header_64bit_length_over_the_cap_is_invalid(void) {
  ws_frame_header_t header;
  size_t len = wide_frame(s_wide, (uint64_t)WS_MAX_PAYLOAD_LEN + 1, false, 0);
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INVALID, ws_parse_header(s_wide, len, &header));
  // A high byte set far above the 32-bit range must not wrap into range.
  len = wide_frame(s_wide, ((uint64_t)1 << 32) + 5, false, 0);
  TEST_ASSERT_EQUAL_INT(WS_PARSE_INVALID, ws_parse_header(s_wide, len, &header));
}

static void test_parse_header_masked_frame_accounts_for_mask_key(void) {
  const uint8_t mask[4] = {0x11, 0x22, 0x33, 0x44};
  uint8_t masked_payload[2] = {(uint8_t)('h' ^ mask[0]), (uint8_t)('i' ^ mask[1])};
  const uint8_t data[] = {0x81,    0x82,    mask[0],           mask[1],
                          mask[2], mask[3], masked_payload[0], masked_payload[1]};
  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(data, sizeof(data), &header));
  TEST_ASSERT_TRUE(header.masked);
  TEST_ASSERT_EQUAL_size_t(6, header.payload_offset);
  TEST_ASSERT_EQUAL_size_t(2, header.payload_len);
  TEST_ASSERT_EQUAL_size_t(8, header.frame_len);
}

static void test_parse_header_reports_fin_bit(void) {
  const uint8_t final_frame[] = {0x81, 0x01, 'x'};     // FIN + text
  const uint8_t first_fragment[] = {0x01, 0x01, 'x'};  // text, FIN clear
  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(final_frame, sizeof(final_frame), &header));
  TEST_ASSERT_TRUE(header.fin);
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK,
                        ws_parse_header(first_fragment, sizeof(first_fragment), &header));
  TEST_ASSERT_FALSE(header.fin);
}

static void test_peek_frame_len_before_payload_arrives(void) {
  // 16-bit length 5000: far more payload than is buffered.
  const uint8_t data[] = {0x82, 0x7E, 0x13, 0x88};
  size_t frame_len = 0;
  TEST_ASSERT_TRUE(ws_peek_frame_len(data, sizeof(data), &frame_len, NULL));
  TEST_ASSERT_EQUAL_size_t(4 + 5000, frame_len);

  const uint8_t small_masked[] = {0x81, 0x85};  // masked, 5-byte payload
  TEST_ASSERT_TRUE(ws_peek_frame_len(small_masked, sizeof(small_masked), &frame_len, NULL));
  TEST_ASSERT_EQUAL_size_t(2 + 4 + 5, frame_len);
}

static void test_peek_frame_len_reports_the_header_length(void) {
  size_t frame_len = 0;
  size_t header_len = 0;
  const uint8_t short_form[] = {0x81, 0x05};
  TEST_ASSERT_TRUE(ws_peek_frame_len(short_form, sizeof(short_form), &frame_len, &header_len));
  TEST_ASSERT_EQUAL_size_t(7, frame_len);
  TEST_ASSERT_EQUAL_size_t(2, header_len);
  const uint8_t medium[] = {0x82, 0x7E, 0x13, 0x88};
  TEST_ASSERT_TRUE(ws_peek_frame_len(medium, sizeof(medium), &frame_len, &header_len));
  TEST_ASSERT_EQUAL_size_t(5004, frame_len);
  TEST_ASSERT_EQUAL_size_t(4, header_len);
  const uint8_t masked[] = {0x81, 0x85};
  TEST_ASSERT_TRUE(ws_peek_frame_len(masked, sizeof(masked), &frame_len, &header_len));
  TEST_ASSERT_EQUAL_size_t(6, header_len);  // includes the mask key
  // The header length is optional.
  TEST_ASSERT_TRUE(ws_peek_frame_len(masked, sizeof(masked), &frame_len, NULL));
}

static void test_peek_frame_len_64bit_form(void) {
  size_t frame_len = 0;
  size_t header_len = 0;
  const size_t n = wide_frame(s_wide, 70000, false, 0);
  TEST_ASSERT_TRUE(ws_peek_frame_len(s_wide, n, &frame_len, &header_len));
  TEST_ASSERT_EQUAL_size_t(70010, frame_len);
  TEST_ASSERT_EQUAL_size_t(10, header_len);
  const size_t m = wide_frame(s_wide, 70000, true, 0);
  TEST_ASSERT_TRUE(ws_peek_frame_len(s_wide, m, &frame_len, &header_len));
  TEST_ASSERT_EQUAL_size_t(70014, frame_len);
  TEST_ASSERT_EQUAL_size_t(14, header_len);
}

static void test_peek_frame_len_needs_the_whole_header(void) {
  size_t frame_len = 0;
  const uint8_t one_byte[] = {0x82};
  const uint8_t no_ext_len[] = {0x82, 0x7E, 0x13};
  TEST_ASSERT_FALSE(ws_peek_frame_len(one_byte, sizeof(one_byte), &frame_len, NULL));
  TEST_ASSERT_FALSE(ws_peek_frame_len(no_ext_len, sizeof(no_ext_len), &frame_len, NULL));
  const size_t n = wide_frame(s_wide, 70000, false, 0);
  for (size_t have = 2; have < n; ++have) {
    TEST_ASSERT_FALSE(ws_peek_frame_len(s_wide, have, &frame_len, NULL));
  }
}

static void test_peek_frame_len_rejects_an_invalid_64bit_length(void) {
  size_t frame_len = 0;
  const size_t n = wide_frame(s_wide, (uint64_t)WS_MAX_PAYLOAD_LEN + 1, false, 0);
  TEST_ASSERT_FALSE(ws_peek_frame_len(s_wide, n, &frame_len, NULL));
  const size_t m = wide_frame(s_wide, 70000, false, 0);
  s_wide[2] = 0x80;
  TEST_ASSERT_FALSE(ws_peek_frame_len(s_wide, m, &frame_len, NULL));
}

// The transmit buffer is sized payload max + WS_CLIENT_FRAME_OVERHEAD_MAX
// (networktables_ws.c): a maximum-size payload must fit exactly.
static void test_client_frame_overhead_max_is_exact(void) {
  static char payload[1024];
  static uint8_t frame[1024 + WS_CLIENT_FRAME_OVERHEAD_MAX];
  memset(payload, 'a', sizeof(payload));
  TEST_ASSERT_EQUAL_size_t(sizeof(frame),
                           ws_build_text_frame(payload, sizeof(payload), frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_size_t(0,
                           ws_build_text_frame(payload, sizeof(payload), frame, sizeof(frame) - 1));
}

static void test_unmask_roundtrips(void) {
  uint8_t payload[5] = {'h', 'e', 'l', 'l', 'o'};
  const uint8_t mask[4] = {0xDE, 0xAD, 0xBE, 0xEF};
  ws_unmask(payload, sizeof(payload), mask);
  TEST_ASSERT_NOT_EQUAL(0, memcmp(payload, "hello", 5));
  ws_unmask(payload, sizeof(payload), mask);  // masking is its own inverse
  TEST_ASSERT_EQUAL_MEMORY("hello", payload, 5);
}

static void test_build_text_frame_roundtrips_through_parse(void) {
  const char *message = "hello nt4";
  uint8_t frame[64];
  const size_t frame_len = ws_build_text_frame(message, strlen(message), frame, sizeof(frame));
  TEST_ASSERT_GREATER_THAN(0, frame_len);
  TEST_ASSERT_EQUAL_HEX8(0x81, frame[0]);    // FIN + text
  TEST_ASSERT_TRUE((frame[1] & 0x80) != 0);  // client frames must be masked

  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(frame, frame_len, &header));
  TEST_ASSERT_EQUAL_INT(WS_OP_TEXT, header.opcode);
  TEST_ASSERT_TRUE(header.masked);
  TEST_ASSERT_EQUAL_size_t(strlen(message), header.payload_len);

  uint8_t *payload = frame + header.payload_offset;
  const uint8_t *mask = frame + header.payload_offset - 4;
  ws_unmask(payload, header.payload_len, mask);
  TEST_ASSERT_EQUAL_MEMORY(message, payload, strlen(message));
}

static void test_build_text_frame_uses_extended_length_at_126_bytes(void) {
  char message[126];
  memset(message, 'a', sizeof(message));
  uint8_t frame[200];
  const size_t frame_len = ws_build_text_frame(message, sizeof(message), frame, sizeof(frame));
  TEST_ASSERT_GREATER_THAN(0, frame_len);
  TEST_ASSERT_EQUAL_UINT8(126, frame[1] & 0x7F);  // extended-length marker
  TEST_ASSERT_EQUAL_UINT8(0, frame[2]);
  TEST_ASSERT_EQUAL_UINT8(126, frame[3]);
}

static void test_build_text_frame_rejects_output_buffer_too_small(void) {
  uint8_t frame[4];  // not enough room for header + mask + payload
  TEST_ASSERT_EQUAL_size_t(0, ws_build_text_frame("hello", 5, frame, sizeof(frame)));
}

static void test_build_binary_frame_roundtrips_through_parse(void) {
  const uint8_t payload[] = {0x94, 0x01, 0x00, 0x04, 0xA2, 'h', 'i'};
  uint8_t frame[64];
  const size_t frame_len = ws_build_binary_frame(payload, sizeof(payload), frame, sizeof(frame));
  TEST_ASSERT_GREATER_THAN(0, frame_len);
  TEST_ASSERT_EQUAL_HEX8(0x82, frame[0]);    // FIN + binary
  TEST_ASSERT_TRUE((frame[1] & 0x80) != 0);  // client frames must be masked

  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(frame, frame_len, &header));
  TEST_ASSERT_EQUAL_INT(WS_OP_BINARY, header.opcode);
  TEST_ASSERT_TRUE(header.masked);
  TEST_ASSERT_EQUAL_size_t(sizeof(payload), header.payload_len);

  uint8_t *unmasked = frame + header.payload_offset;
  const uint8_t *mask = frame + header.payload_offset - 4;
  ws_unmask(unmasked, header.payload_len, mask);
  TEST_ASSERT_EQUAL_MEMORY(payload, unmasked, sizeof(payload));
}

static void test_build_binary_frame_rejects_output_buffer_too_small(void) {
  const uint8_t payload[] = {1, 2, 3, 4, 5};
  uint8_t frame[4];
  TEST_ASSERT_EQUAL_size_t(0,
                           ws_build_binary_frame(payload, sizeof(payload), frame, sizeof(frame)));
}

static void test_build_pong_frame_roundtrips(void) {
  const uint8_t ping_payload[] = {1, 2, 3, 4};
  uint8_t frame[16];
  const size_t frame_len =
      ws_build_pong_frame(ping_payload, sizeof(ping_payload), frame, sizeof(frame));
  TEST_ASSERT_GREATER_THAN(0, frame_len);
  TEST_ASSERT_EQUAL_HEX8(0x8A, frame[0]);  // FIN + pong

  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(frame, frame_len, &header));
  TEST_ASSERT_EQUAL_INT(WS_OP_PONG, header.opcode);

  uint8_t *payload = frame + header.payload_offset;
  const uint8_t *mask = frame + header.payload_offset - 4;
  ws_unmask(payload, header.payload_len, mask);
  TEST_ASSERT_EQUAL_MEMORY(ping_payload, payload, sizeof(ping_payload));
}

static void test_build_pong_frame_rejects_oversized_control_payload(void) {
  uint8_t payload[126] = {0};  // control frames are capped at 125 bytes
  uint8_t frame[256];
  TEST_ASSERT_EQUAL_size_t(0, ws_build_pong_frame(payload, sizeof(payload), frame, sizeof(frame)));
}

static void test_build_ping_frame_is_an_empty_masked_ping(void) {
  uint8_t frame[8];
  const size_t frame_len = ws_build_ping_frame(frame, sizeof(frame));
  TEST_ASSERT_EQUAL_size_t(6, frame_len);
  TEST_ASSERT_EQUAL_HEX8(0x89, frame[0]);  // FIN + ping
  ws_frame_header_t header;
  TEST_ASSERT_EQUAL_INT(WS_PARSE_OK, ws_parse_header(frame, frame_len, &header));
  TEST_ASSERT_EQUAL_INT(WS_OP_PING, header.opcode);
  TEST_ASSERT_TRUE(header.masked);
  TEST_ASSERT_EQUAL_size_t(0, header.payload_len);
  TEST_ASSERT_EQUAL_size_t(0, ws_build_ping_frame(frame, 5));  // does not fit
}

// Same frame as ws_build_binary_frame(), built around a payload already
// in place: short (7-bit length) and long (16-bit length) forms.
// BEHAVIOR: NT4-RX-004
static void test_finish_binary_frame_in_place_matches_copying_builder(void) {
  static const size_t kLengths[] = {0, 5, 125, 126, 480, 1000};
  for (size_t k = 0; k < sizeof(kLengths) / sizeof(kLengths[0]); ++k) {
    const size_t n = kLengths[k];
    uint8_t payload[1000];
    for (size_t i = 0; i < n; ++i) {
      payload[i] = (uint8_t)(i * 7 + 1);
    }
    uint8_t expected[1016];
    const size_t expected_len = ws_build_binary_frame(payload, n, expected, sizeof(expected));
    TEST_ASSERT_GREATER_THAN(0, expected_len);

    uint8_t buf[WS_CLIENT_FRAME_OVERHEAD_MAX + 1000];
    memcpy(buf + WS_CLIENT_FRAME_OVERHEAD_MAX, payload, n);
    size_t offset = 99;
    const size_t frame_len = ws_finish_binary_frame_in_place(buf, n, &offset);
    TEST_ASSERT_EQUAL_size_t(expected_len, frame_len);
    TEST_ASSERT_EQUAL_size_t(WS_CLIENT_FRAME_OVERHEAD_MAX + n, offset + frame_len);
    TEST_ASSERT_EQUAL_MEMORY(expected, buf + offset, frame_len);
  }
}

static void test_finish_binary_frame_in_place_rejects_oversize(void) {
  uint8_t buf[16];
  size_t offset = 0;
  TEST_ASSERT_EQUAL_size_t(0, ws_finish_binary_frame_in_place(buf, 0x10000u, &offset));
}

static void test_find_header_terminator_locates_crlfcrlf(void) {
  const char *response =
      "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n\r\nbody-starts-here";
  const size_t term = ws_find_header_terminator(response, strlen(response));
  TEST_ASSERT_NOT_EQUAL((size_t)-1, term);
  TEST_ASSERT_EQUAL_STRING("\r\n\r\nbody-starts-here", response + term);
}

static void test_find_header_terminator_not_yet_present(void) {
  const char *partial = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: web";
  TEST_ASSERT_EQUAL_size_t((size_t)-1, ws_find_header_terminator(partial, strlen(partial)));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_find_header_terminator_locates_crlfcrlf);
  RUN_TEST(test_find_header_terminator_not_yet_present);
  RUN_TEST(test_parse_header_incomplete_with_zero_bytes);
  RUN_TEST(test_parse_header_reports_fin_bit);
  RUN_TEST(test_peek_frame_len_before_payload_arrives);
  RUN_TEST(test_peek_frame_len_reports_the_header_length);
  RUN_TEST(test_peek_frame_len_64bit_form);
  RUN_TEST(test_peek_frame_len_needs_the_whole_header);
  RUN_TEST(test_peek_frame_len_rejects_an_invalid_64bit_length);
  RUN_TEST(test_client_frame_overhead_max_is_exact);
  RUN_TEST(test_parse_header_incomplete_waiting_for_extended_length);
  RUN_TEST(test_parse_header_incomplete_waiting_for_payload);
  RUN_TEST(test_parse_header_small_unmasked_text);
  RUN_TEST(test_parse_header_extended_16bit_length);
  RUN_TEST(test_parse_header_64bit_length_needs_all_ten_header_bytes);
  RUN_TEST(test_parse_header_64bit_length_waits_for_the_payload);
  RUN_TEST(test_parse_header_64bit_length_whole_frame);
  RUN_TEST(test_parse_header_64bit_length_masked_accounts_for_mask_key);
  RUN_TEST(test_parse_header_64bit_form_may_carry_a_short_payload);
  RUN_TEST(test_parse_header_64bit_length_at_the_cap_is_accepted);
  RUN_TEST(test_parse_header_64bit_length_with_top_bit_set_is_invalid);
  RUN_TEST(test_parse_header_64bit_length_over_the_cap_is_invalid);
  RUN_TEST(test_parse_header_masked_frame_accounts_for_mask_key);
  RUN_TEST(test_unmask_roundtrips);
  RUN_TEST(test_build_text_frame_roundtrips_through_parse);
  RUN_TEST(test_build_text_frame_uses_extended_length_at_126_bytes);
  RUN_TEST(test_build_text_frame_rejects_output_buffer_too_small);
  RUN_TEST(test_build_binary_frame_roundtrips_through_parse);
  RUN_TEST(test_build_binary_frame_rejects_output_buffer_too_small);
  RUN_TEST(test_build_pong_frame_roundtrips);
  RUN_TEST(test_build_pong_frame_rejects_oversized_control_payload);
  RUN_TEST(test_build_ping_frame_is_an_empty_masked_ping);
  RUN_TEST(test_finish_binary_frame_in_place_matches_copying_builder);
  RUN_TEST(test_finish_binary_frame_in_place_rejects_oversize);
  return UNITY_END();
}
