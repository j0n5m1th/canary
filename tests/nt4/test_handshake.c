// BEHAVIOR: NT4-CONN-001 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "nt4_handshake.h"
#include "ws_session/ws_frame.h"

#include <string.h>

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_build_upgrade_request_contains_required_fields(void) {
  char req[512];
  const size_t len = nt4_build_upgrade_request("canary", "192.168.7.2", 5810, req, sizeof(req));
  TEST_ASSERT_GREATER_THAN(0, len);
  TEST_ASSERT_EQUAL_size_t(strlen(req), len);
  TEST_ASSERT_NOT_NULL(strstr(req, "GET /nt/canary HTTP/1.1\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(req, "Host: 192.168.7.2:5810\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(req, "Upgrade: websocket\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(req, "Sec-WebSocket-Key: " NT4_WS_KEY "\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(req, "Sec-WebSocket-Protocol: " NT4_WS_PROTOCOL "\r\n"));
  TEST_ASSERT_NOT_NULL(strstr(req, "\r\n\r\n"));  // terminated header block
}

static void test_build_upgrade_request_rejects_buffer_too_small(void) {
  char req[8];
  TEST_ASSERT_EQUAL_size_t(
      0, nt4_build_upgrade_request("canary", "192.168.7.2", 5810, req, sizeof(req)));
}

// RFC 6455 section 1.3 gives this exact Sec-WebSocket-Key / -Accept pair
// as its worked example -- independently confirmed against Python's
// hashlib (sha1(key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"), base64)
// during development. NT4_WS_KEY was chosen to be this literal RFC
// example key specifically so this known-answer pair could be used
// instead of computing SHA-1 at runtime (see nt4_handshake.h). If
// NT4_WS_KEY is ever changed, this test (and the hardcoded accept value
// in nt4_handshake.c) must be updated together, using the same formula.
static void test_validate_upgrade_response_accepts_rfc6455_example(void) {
  TEST_ASSERT_EQUAL_STRING("dGhlIHNhbXBsZSBub25jZQ==", NT4_WS_KEY);
  const char *response =
      "HTTP/1.1 101 Switching Protocols\r\n"
      "Upgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"
      "\r\n";
  TEST_ASSERT_TRUE(nt4_validate_upgrade_response(response));
}

static void test_validate_upgrade_response_rejects_wrong_accept(void) {
  const char *response =
      "HTTP/1.1 101 Switching Protocols\r\n"
      "Sec-WebSocket-Accept: not-the-right-value=====\r\n"
      "\r\n";
  TEST_ASSERT_FALSE(nt4_validate_upgrade_response(response));
}

static void test_validate_upgrade_response_rejects_non_101_status(void) {
  const char *response =
      "HTTP/1.1 400 Bad Request\r\n"
      "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"
      "\r\n";
  TEST_ASSERT_FALSE(nt4_validate_upgrade_response(response));
}

static void test_validate_upgrade_response_rejects_missing_accept_header(void) {
  const char *response = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n\r\n";
  TEST_ASSERT_FALSE(nt4_validate_upgrade_response(response));
}

static void test_validate_upgrade_response_tolerates_extra_leading_whitespace(void) {
  const char *response =
      "HTTP/1.1 101 Switching Protocols\r\n"
      "Sec-WebSocket-Accept:    s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"
      "\r\n";
  TEST_ASSERT_TRUE(nt4_validate_upgrade_response(response));
}

// The accept value is the last header. The block is cut after the blank line; cut at the blank
// line's first CR (the hub client's old behavior) the accept line loses its CR and is rejected.
static void test_validate_upgrade_response_accept_as_last_header(void) {
  const char *block =
      "HTTP/1.1 101 Switching Protocols\r\n"
      "Upgrade: websocket\r\n"
      "Connection: Upgrade\r\n"
      "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"
      "\r\n";
  const size_t block_len = strlen(block);
  char whole[256];
  memcpy(whole, block, block_len + 1);
  TEST_ASSERT_EQUAL_size_t(block_len - 4, ws_find_header_terminator(whole, block_len));
  whole[block_len] = '\0';
  TEST_ASSERT_TRUE(nt4_validate_upgrade_response(whole));

  char cut_early[256];
  memcpy(cut_early, block, block_len + 1);
  cut_early[block_len - 4] = '\0';
  TEST_ASSERT_FALSE(nt4_validate_upgrade_response(cut_early));
}

// "101 Switching Protocols" must be the status line, not text elsewhere.
static void test_validate_upgrade_response_requires_101_status_line(void) {
  const char *response =
      "HTTP/1.1 200 OK\r\n"
      "X-Note: HTTP/1.1 101 Switching Protocols\r\n"
      "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"
      "\r\n";
  TEST_ASSERT_FALSE(nt4_validate_upgrade_response(response));
  const char *other =
      "HTTP/1.0 101 Switching Protocols\r\n"
      "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n"
      "\r\n";
  TEST_ASSERT_FALSE(nt4_validate_upgrade_response(other));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_build_upgrade_request_contains_required_fields);
  RUN_TEST(test_build_upgrade_request_rejects_buffer_too_small);
  RUN_TEST(test_validate_upgrade_response_accepts_rfc6455_example);
  RUN_TEST(test_validate_upgrade_response_rejects_wrong_accept);
  RUN_TEST(test_validate_upgrade_response_rejects_non_101_status);
  RUN_TEST(test_validate_upgrade_response_rejects_missing_accept_header);
  RUN_TEST(test_validate_upgrade_response_tolerates_extra_leading_whitespace);
  RUN_TEST(test_validate_upgrade_response_requires_101_status_line);
  RUN_TEST(test_validate_upgrade_response_accept_as_last_header);
  return UNITY_END();
}
