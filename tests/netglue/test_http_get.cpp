// src/network/http_get.cpp, the real file, through the fake lwIP: the shared one-shot GET the five
// short-lived clients ride on. The client tests exercise it through a client's own state; these
// cases pin the callback contract http_get.h promises from underneath, above all that on_done's
// `err` is lwIP's error for the kinds that have one.

#include <cstring>

#include "fake_clock.h"
#include "fake_lwip.h"
#include "http_client_fixture.h"
#include "lwip/def.h"
#include "lwip/err.h"
#include "lwip/ip4_addr.h"
#include "network/http_get.h"
#include "unity.h"

static HttpGet s_get;
static int s_done_count;
static HttpGetResult s_done_result;
static int s_done_err;
static bool s_build_fails;
static char s_body[64];
static size_t s_body_len;

static size_t build_request(void *, char *out, size_t cap) {
  if (s_build_fails) {
    return 0;
  }
  static const char kRequest[] = "GET / HTTP/1.1\r\nHost: 10.0.0.2\r\nConnection: close\r\n\r\n";
  const size_t n = strlen(kRequest);
  TEST_ASSERT_TRUE(n < cap);  // http_get.cpp's request cap is 192; this one is far shorter.
  memcpy(out, kRequest, n);
  return n;
}

static bool on_data(void *, const uint8_t *data, size_t len) {
  TEST_ASSERT_TRUE(s_body_len + len < sizeof s_body);  // Unity bails out of the test on failure
  memcpy(s_body + s_body_len, data, len);
  s_body_len += len;
  s_body[s_body_len] = '\0';
  return true;
}

static void on_done(void *, HttpGetResult result, int err) {
  ++s_done_count;
  s_done_result = result;
  s_done_err = err;
}

static const HttpGetCallbacks kCallbacks = {build_request, on_data, on_done};

// Opens the exchange and hands back its pcb; the peer is not accepted yet.
static struct tcp_pcb *start_exchange(void) {
  ip4_addr_t host;
  ip4_addr_set_u32(&host, PP_HTONL(LWIP_MAKEU32(10, 0, 0, 2)));
  TEST_ASSERT_EQUAL_UINT8(
      static_cast<unsigned>(HttpGetStart::kStarted),
      static_cast<unsigned>(http_get_start(&s_get, &host, 80, 3000, &kCallbacks, nullptr)));
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  return pcb;
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  fake_lwip_reset();
  s_done_count = 0;
  s_done_result = HttpGetResult::kPeerClosed;
  s_done_err = 12345;  // anything on_done did not actually report stays wrong
  s_build_fails = false;
  s_body_len = 0;
  s_body[0] = '\0';
}

void tearDown(void) {
  if (http_get_active(&s_get)) {
    http_get_abort(&s_get);
  }
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

// The send stage refused the bytes: nothing was queued, the exchange ends, and on_done gets the
// error lwIP gave (http_get.h: "err is lwIP's error for the kinds that have one").
static void test_a_write_lwip_refuses_ends_the_exchange_with_that_error(void) {
  struct tcp_pcb *pcb = start_exchange();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kSendFailed),
                          static_cast<unsigned>(s_done_result));
  TEST_ASSERT_EQUAL_INT(ERR_MEM, s_done_err);
  TEST_ASSERT_FALSE(http_get_active(&s_get));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

// A hard tcp_output() error (anything but tcp_queue.h's transient pair) says the pcb is in
// trouble: the same ending, again carrying lwIP's own number.
static void test_a_hard_output_error_after_a_good_write_ends_it_with_that_error(void) {
  struct tcp_pcb *pcb = start_exchange();
  fake_tcp_fail_next_output(ERR_RST, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kSendFailed),
                          static_cast<unsigned>(s_done_result));
  TEST_ASSERT_EQUAL_INT(ERR_RST, s_done_err);
}

// A request that could not even be built has no lwIP error to report: the kind stays kSendFailed
// and the number is 0.
static void test_a_request_that_cannot_be_built_reports_no_lwip_error(void) {
  s_build_fails = true;
  struct tcp_pcb *pcb = start_exchange();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kSendFailed),
                          static_cast<unsigned>(s_done_result));
  TEST_ASSERT_EQUAL_INT(0, s_done_err);
}

// tcp_queue.h's classification through http_get: a transient flush error leaves the queued request
// to lwIP's timers, so the exchange must keep running and complete normally.
static void test_a_transient_output_error_abandons_nothing(void) {
  struct tcp_pcb *pcb = start_exchange();
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_done_count);
  TEST_ASSERT_TRUE(http_get_active(&s_get));
  char response[160];
  const size_t len = http_response(response, sizeof response, "HTTP/1.1 200 OK", "{}");
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, len));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kPeerClosed),
                          static_cast<unsigned>(s_done_result));
}

// ---- the response head: HttpGet reads it, the client sees body bytes and one terminal result -------

static void expect_done(HttpGetResult result, int err) {
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(result), static_cast<unsigned>(s_done_result));
  TEST_ASSERT_EQUAL_INT(err, s_done_err);
  TEST_ASSERT_FALSE(http_get_active(&s_get));
}

static struct tcp_pcb *accepted_exchange(void) {
  struct tcp_pcb *pcb = start_exchange();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  return pcb;
}

// The client is handed the body and nothing else, however TCP cuts the response: a 200 head split at
// every byte still ends exactly where the body starts.
static void test_the_client_gets_the_body_and_never_the_head(void) {
  char response[160];
  const size_t len = http_response(response, sizeof response, "HTTP/1.1 200 OK", "{\"a\":1}");
  for (size_t piece = 1; piece <= len; piece += 7) {
    setUp();
    struct tcp_pcb *pcb = accepted_exchange();
    TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, piece));
    fake_tcp_peer_close(pcb);
    TEST_ASSERT_EQUAL_UINT(7, s_body_len);
    TEST_ASSERT_EQUAL_STRING("{\"a\":1}", s_body);
    expect_done(HttpGetResult::kPeerClosed, 0);
  }
}

// A service that answers, but not 2xx, is a terminal result of its own: the body of its error page is
// never delivered (a 404 with a JSON body is not a reading) and the status code is on_done's err.
static void test_an_answer_that_is_not_2xx_ends_as_http_error_before_any_body_byte(void) {
  const char *const statuses[] = {"HTTP/1.1 404 Not Found", "HTTP/1.1 503 Service Unavailable",
                                  "HTTP/1.1 302 Found", "HTTP/1.0 199 Odd"};
  const int codes[] = {404, 503, 302, 199};
  for (size_t i = 0; i < 4; ++i) {
    setUp();
    struct tcp_pcb *pcb = accepted_exchange();
    char response[200];
    const size_t len = http_response(response, sizeof response, statuses[i], "{\"version\":\"1\"}");
    (void)fake_tcp_deliver(pcb, response, len, 0);
    TEST_ASSERT_EQUAL_UINT(0, s_body_len);
    expect_done(HttpGetResult::kHttpError, codes[i]);
    TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  }
}

// Any 2xx is an answer to read, not only 200.
static void test_any_2xx_status_delivers_its_body(void) {
  struct tcp_pcb *pcb = accepted_exchange();
  char response[160];
  const size_t len =
      http_response(response, sizeof response, "HTTP/1.1 203 Non-Authoritative", "ok");
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_STRING("ok", s_body);
  expect_done(HttpGetResult::kPeerClosed, 0);
}

static void test_bytes_that_are_not_an_http_head_end_as_http_error_with_status_0(void) {
  struct tcp_pcb *pcb = accepted_exchange();
  static const char kJunk[] = "SSH-2.0-OpenSSH_9.2\r\n";
  (void)fake_tcp_deliver(pcb, kJunk, sizeof(kJunk) - 1, 0);
  TEST_ASSERT_EQUAL_UINT(0, s_body_len);
  expect_done(HttpGetResult::kHttpError, 0);
}

// "The response is whole" is only claimed when it is: a close before the head ends, or before the
// Content-Length bytes have come, is kTruncated.
static void test_a_close_before_the_head_ends_is_truncated(void) {
  struct tcp_pcb *pcb = accepted_exchange();
  static const char kHead[] = "HTTP/1.1 200 OK\r\nContent-Le";
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, kHead, sizeof(kHead) - 1, 0));
  fake_tcp_peer_close(pcb);
  expect_done(HttpGetResult::kTruncated, 0);
}

static void test_a_close_with_no_bytes_at_all_is_truncated(void) {
  struct tcp_pcb *pcb = accepted_exchange();
  fake_tcp_peer_close(pcb);
  expect_done(HttpGetResult::kTruncated, 0);
}

static void test_a_close_before_content_length_bytes_arrived_is_truncated(void) {
  struct tcp_pcb *pcb = accepted_exchange();
  char response[160];
  const size_t len = http_response(response, sizeof response, "HTTP/1.1 200 OK", "{\"a\":12345}");
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len - 4, 0));
  fake_tcp_peer_close(pcb);
  expect_done(HttpGetResult::kTruncated, 0);
}

// No Content-Length: the close is the end of the body.
static void test_a_head_with_no_content_length_ends_whole_at_the_close(void) {
  struct tcp_pcb *pcb = accepted_exchange();
  static const char kResponse[] = "HTTP/1.0 200 OK\r\nServer: x\r\n\r\nbody";
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, kResponse, sizeof(kResponse) - 1, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_STRING("body", s_body);
  expect_done(HttpGetResult::kPeerClosed, 0);
}

// A chunked body has no Content-Length and its framing reaches the client unchanged, so a close is never
// "whole" (a client that trusts only kPeerClosed ignores it). Identity encoding is still whole.
static void test_a_chunked_body_closed_by_the_peer_is_truncated_not_whole(void) {
  struct tcp_pcb *pcb = accepted_exchange();
  static const char kResponse[] =
      "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n0\r\n\r\n";
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, kResponse, sizeof(kResponse) - 1, 0));
  fake_tcp_peer_close(pcb);
  expect_done(HttpGetResult::kTruncated, 0);
}

static void test_an_identity_transfer_encoding_ends_whole_at_the_close(void) {
  struct tcp_pcb *pcb = accepted_exchange();
  static const char kResponse[] = "HTTP/1.1 200 OK\r\nTransfer-Encoding: identity\r\n\r\nbody";
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, kResponse, sizeof(kResponse) - 1, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_STRING("body", s_body);
  expect_done(HttpGetResult::kPeerClosed, 0);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_write_lwip_refuses_ends_the_exchange_with_that_error);
  RUN_TEST(test_a_hard_output_error_after_a_good_write_ends_it_with_that_error);
  RUN_TEST(test_a_request_that_cannot_be_built_reports_no_lwip_error);
  RUN_TEST(test_a_transient_output_error_abandons_nothing);
  RUN_TEST(test_the_client_gets_the_body_and_never_the_head);
  RUN_TEST(test_an_answer_that_is_not_2xx_ends_as_http_error_before_any_body_byte);
  RUN_TEST(test_any_2xx_status_delivers_its_body);
  RUN_TEST(test_bytes_that_are_not_an_http_head_end_as_http_error_with_status_0);
  RUN_TEST(test_a_close_before_the_head_ends_is_truncated);
  RUN_TEST(test_a_close_with_no_bytes_at_all_is_truncated);
  RUN_TEST(test_a_close_before_content_length_bytes_arrived_is_truncated);
  RUN_TEST(test_a_head_with_no_content_length_ends_whole_at_the_close);
  RUN_TEST(test_a_chunked_body_closed_by_the_peer_is_truncated_not_whole);
  RUN_TEST(test_an_identity_transfer_encoding_ends_whole_at_the_close);
  return UNITY_END();
}
