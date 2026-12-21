// src/nt4/networktables_ws.c, the real file, driven on the host through the fake lwIP
// (tests/fakes/netglue): connect, WebSocket upgrade, teardown and retry. Every case ends with the
// fake reporting no leaked pcb or pbuf, and with no lwIP contract violation (the fail hook turns a
// violation into a test failure).

#include "nt4_glue_fixture.h"

void setUp(void) {
  fake_lwip_set_fail_hook(fail_hook);
  fake_lwip_reset();
  fake_tusb_reset();
  nt4_clock_sync_reset();
  nt4_subscriptions_reset();
  nt4_topics_reset();
  wire_reset();
}

void tearDown(void) {
  arm_client();  // closes the client's pcb, if it still has one
  debug_log_set_sink(NULL);
  nt4_subscriptions_reset();
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(NULL);
}

// ---- connect and upgrade ----------------------------------------------------------------------

static void test_connect_success_happy_path(void) {
  TEST_ASSERT_TRUE(nt4_subscribe_permanent("/Canary/"));
  TEST_ASSERT_TRUE(nt4_subscribe("/SmartDashboard/Speed"));
  const uint32_t base = nt4_connect_attempts();  // a static: whatever an earlier case left
  arm_client();
  assert_status("Retrying");  // armed: the first attempt is due at once

  nt4_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  assert_status("Connecting");
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_EQUAL_UINT32(base + 1, nt4_connect_attempts());
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(SERVER_PORT, port);
  ip4_addr_t expected;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(SERVER_IP, &expected));
  TEST_ASSERT_EQUAL_UINT32(expected.addr, addr->addr);
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_write_calls(pcb));  // nothing is sent before the connect

  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  assert_status("Waiting HTTP");
  drain_wire();
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  TEST_ASSERT_TRUE(fake_tcp_output_calls(pcb) >= 1);
  TEST_ASSERT_TRUE(s_wire_len > 0);
  const char *request = (const char *)s_wire;
  TEST_ASSERT_EQUAL_INT(0, strncmp(request, "GET /nt/" CLIENT_NAME " HTTP/1.1\r\n", 25));
  TEST_ASSERT_TRUE(peer_contains(s_wire, s_wire_len, "Upgrade: websocket\r\n"));
  TEST_ASSERT_TRUE(peer_contains(s_wire, s_wire_len, "Sec-WebSocket-Key: " NT4_WS_KEY "\r\n"));
  TEST_ASSERT_TRUE(peer_contains(s_wire, s_wire_len, "Sec-WebSocket-Protocol: " NT4_WS_PROTOCOL));
  TEST_ASSERT_TRUE(peer_contains(s_wire, s_wire_len, "\r\n\r\n"));
  wire_reset();

  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  deliver_response(pcb, response, len, 0);
  assert_status("Connected");
  TEST_ASSERT_TRUE(nt4_is_connected());
  TEST_ASSERT_EQUAL_UINT32(0, nt4_connect_attempts());  // an open session clears the counter
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));

  parse_wire();
  // Both subscription classes go out first, then the board's six publisher declarations.
  const int sub_perm = first_text_frame_with("\"method\":\"subscribe\"");
  TEST_ASSERT_TRUE(sub_perm >= 0);
  TEST_ASSERT_EQUAL_INT(2, count_text_frames_with("\"method\":\"subscribe\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"/Canary/\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"/SmartDashboard/Speed\""));
  TEST_ASSERT_EQUAL_INT(0, count_text_frames_with("\"method\":\"unsubscribe\""));
  TEST_ASSERT_EQUAL_INT(6, count_text_frames_with("\"method\":\"publish\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"" NT4_ACTIVE_PAGE_TOPIC "\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"" NT4_STATUS_TOPIC_PREFIX "Info\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"" NT4_STATUS_TOPIC_PREFIX "Pages\""));
  TEST_ASSERT_TRUE(sub_perm < first_text_frame_with("\"method\":\"publish\""));
  TEST_ASSERT_TRUE(count_frames_with_opcode(0x2) >= 1);  // the first clock-sync ping
  TEST_ASSERT_EQUAL_INT(0, count_frames_with_opcode(0x8));
}

static void test_status_is_idle_until_started_and_rejects_a_bad_address(void) {
  nt4_start("not-an-ip", SERVER_PORT, CLIENT_NAME);
  assert_status("Idle");
  nt4_poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  TEST_ASSERT_FALSE(nt4_is_connected());
}

static void test_tud_not_ready_makes_no_connection(void) {
  const uint32_t base = nt4_connect_attempts();
  fake_tusb_set_ready(0);
  arm_client();
  nt4_poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  assert_status("Retrying");
  TEST_ASSERT_EQUAL_UINT32(base, nt4_connect_attempts());
  advance_polling(NT4_TRANSPORT_RETRY_MS * 3, 500);
  TEST_ASSERT_NULL(fake_tcp_last_pcb());  // still no tcp_new while the link is down
  fake_tusb_set_ready(1);
  advance_polling(NT4_TRANSPORT_RETRY_MS, 500);  // the rescheduled attempt is now due
  TEST_ASSERT_NOT_NULL(fake_tcp_last_pcb());
  assert_status("Connecting");
}

static void check_handshake_rejected(const char *status_line, const char *accept_value) {
  uint8_t response[512];
  struct tcp_pcb *pcb = connect_and_accept();
  const size_t len =
      peer_http_response(response, sizeof response, status_line, accept_value, PEER_ACCEPT_MIDDLE);
  TEST_ASSERT_TRUE(len > 0);
  deliver_response(pcb, response, len, 0);
  TEST_ASSERT_FALSE(nt4_is_connected());
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  assert_retries_after_delay();
}

static void test_handshake_wrong_accept_key_closes_and_retries(void) {
  check_handshake_rejected("HTTP/1.1 101 Switching Protocols", "AAAAAAAAAAAAAAAAAAAAAAAAAAA=");
}

static void test_handshake_missing_accept_header_closes_and_retries(void) {
  check_handshake_rejected("HTTP/1.1 101 Switching Protocols", NULL);
}

static void test_handshake_non_101_status_closes_and_retries(void) {
  check_handshake_rejected("HTTP/1.1 404 Not Found", PEER_ACCEPT_VALUE);
}

// The client starts the session when the TCP connection opens: with no upgrade response the session's
// upgrade timeout (10 s, strictly more) drops the link and the client retries. Fails if
// nt4_connected() does not call ws_session_begin().
static void test_a_peer_that_never_answers_the_upgrade_is_dropped_after_10_seconds(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  advance_polling(10000, 1000);
  assert_status("Waiting HTTP");
  advance_polling(1, 1);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

// The real nt4_validate_upgrade_response() through the session: Sec-WebSocket-Accept as the last
// header, the head delivered one byte per segment.
static void test_handshake_with_accept_last_is_accepted_one_byte_at_a_time(void) {
  uint8_t response[512];
  struct tcp_pcb *pcb = connect_and_accept();
  const size_t len =
      peer_http_response(response, sizeof response, "HTTP/1.1 101 Switching Protocols",
                         PEER_ACCEPT_VALUE, PEER_ACCEPT_LAST);
  TEST_ASSERT_TRUE(len > 0);
  deliver_response(pcb, response, len, 1);
  assert_status("Connected");
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
}

// ---- open connection: timeouts and teardown --------------------------------------------------

// BEHAVIOR: NT4-CONN-002
static void test_read_timeout_boundary(void) {
  open_connection();
  const uint32_t limit_ms = WS_SESSION_READ_TIMEOUT_MS;
  advance_polling(limit_ms - 1, 1000);  // polled at 1 ms short of the limit
  assert_status("Connected");
  advance_polling(1, 1);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(fake_tcp_last_pcb()));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_peer_fin_closes_and_retries(void) {
  struct tcp_pcb *pcb = open_connection();
  fake_tcp_peer_close(pcb);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  assert_retries_after_delay();
}

static void test_peer_fin_before_the_upgrade_completes(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_peer_close(pcb);
  assert_status("Retrying");
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_retries_after_delay();
}

// lwIP has already freed the pcb when it calls the err callback: the client must not touch it
// (the fake fails the test if it does).
static void test_peer_reset_does_not_touch_the_freed_pcb(void) {
  struct tcp_pcb *pcb = open_connection();
  silence_debug_sink();
  fake_tcp_peer_reset(pcb);
  assert_status("Retrying");
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_retries_after_delay();
}

// The same reset with the debug sink on, as a dev build runs: nt4_err() must forget the pcb
// before it logs, because the sink writes a DebugLog record to the pcb.
static void test_peer_reset_with_the_debug_sink_on_does_not_write_to_the_freed_pcb(void) {
  struct tcp_pcb *pcb = open_connection();
  fake_tcp_peer_reset(pcb);
  assert_status("Retrying");
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_reset_while_waiting_for_the_upgrade(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_peer_reset(pcb);
  assert_status("Retrying");
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_retries_after_delay();
}

static void test_connect_refused_retries(void) {
  struct tcp_pcb *pcb = begin_connect();
  fake_tcp_refuse(pcb, ERR_RST);
  assert_status("Retrying");
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_retries_after_delay();
}

// BEHAVIOR: NT4-CONN-009
static void test_tcp_connect_error_aborts_the_pcb_and_retries(void) {
  const uint32_t base = nt4_connect_attempts();
  fake_tcp_set_connect_result(ERR_RTE);
  arm_client();
  nt4_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT32(base + 1, nt4_connect_attempts());
  fake_tcp_set_connect_result(ERR_OK);
  assert_retries_after_delay();
}

// When tcp_close() fails the client falls back to tcp_abort(), and the callback it is in must then
// return ERR_ABRT (the fake checks that rule, and that nothing touches the pcb afterwards).
static void test_abort_fallback_returns_err_abrt_from_recv(void) {
  struct tcp_pcb *pcb = open_connection();
  uint8_t frame[64];
  const size_t len = peer_close_frame(frame, sizeof frame, 1000, "bye");
  fake_tcp_fail_next_close(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_ABRT, fake_tcp_deliver(pcb, frame, len, 0));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_status("Retrying");
}

static void test_abort_fallback_on_handshake_failure_returns_err_abrt(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  uint8_t response[512];
  const size_t len = peer_http_response(response, sizeof response, "HTTP/1.1 500 Oops",
                                        PEER_ACCEPT_VALUE, PEER_ACCEPT_MIDDLE);
  fake_tcp_fail_next_close(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_ABRT, fake_tcp_deliver(pcb, response, len, 0));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_status("Retrying");
}

static void test_restart_while_open_closes_the_old_pcb(void) {
  struct tcp_pcb *pcb = open_connection();
  arm_client();
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_status("Retrying");
}

// ---- reconnect and pool exhaustion ------------------------------------------------------------

// BEHAVIOR: CONN-010
static void test_reconnect_counter_and_fixed_retry_delay(void) {
  const uint32_t base = nt4_connect_attempts();
  arm_client();
  nt4_poll();  // attempt 1
  for (int attempt = 1; attempt <= 3; ++attempt) {
    TEST_ASSERT_EQUAL_UINT32(base + (uint32_t)attempt, nt4_connect_attempts());
    TEST_ASSERT_EQUAL_INT(attempt, fake_tcp_connect_attempts());
    fake_tcp_refuse(fake_tcp_last_pcb(), ERR_RST);
    assert_status("Retrying");
    advance_polling(NT4_TRANSPORT_RETRY_MS - 1, NT4_TRANSPORT_RETRY_MS);
    TEST_ASSERT_EQUAL_INT(attempt, fake_tcp_connect_attempts());  // the delay does not grow
    advance_polling(1, 1);
    assert_status("Connecting");
  }
  // Attempt 4 is in flight; it is accepted and upgraded: Open, counter cleared.
  TEST_ASSERT_EQUAL_UINT32(base + 4, nt4_connect_attempts());
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  deliver_response(pcb, response, len, 0);
  assert_status("Connected");
  TEST_ASSERT_EQUAL_UINT32(0, nt4_connect_attempts());
}

// BEHAVIOR: CONN-010
static void test_reconnects_after_an_open_session_ends(void) {
  struct tcp_pcb *first = open_connection();
  const uint32_t first_session = nt4_session_id();
  TEST_ASSERT_NOT_EQUAL_UINT32(0, first_session);
  TEST_ASSERT_EQUAL_UINT32(first_session, nt4_session_id());  // stable while it stays open
  silence_debug_sink();
  fake_tcp_peer_reset(first);
  assert_status("Retrying");
  TEST_ASSERT_EQUAL_UINT32(0, nt4_session_id());  // no session while the link is down
  advance_polling(NT4_TRANSPORT_RETRY_MS, NT4_TRANSPORT_RETRY_MS);
  struct tcp_pcb *second = fake_tcp_last_pcb();
  TEST_ASSERT_TRUE(second != first);
  assert_status("Connecting");
  TEST_ASSERT_EQUAL_UINT32(0, nt4_session_id());
  TEST_ASSERT_EQUAL_UINT32(1, nt4_connect_attempts());  // counted from zero again
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(second));
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  deliver_response(second, response, len, 0);
  assert_status("Connected");
  TEST_ASSERT_NOT_EQUAL_UINT32(first_session, nt4_session_id());  // a new session, a new id
  TEST_ASSERT_NOT_EQUAL_UINT32(0, nt4_session_id());
}

// BEHAVIOR: NT4-CONN-014
static void test_an_id_the_new_session_reuses_feeds_only_its_own_topic(void) {
  struct tcp_pcb *first = open_connection();
  nt4_topics_announce(5, "/old", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(5, 1));
  silence_debug_sink();
  fake_tcp_peer_reset(first);
  advance_polling(NT4_TRANSPORT_RETRY_MS, NT4_TRANSPORT_RETRY_MS);
  struct tcp_pcb *second = fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(second));
  uint8_t response[512];
  deliver_response(second, response, peer_handshake_ok(response, sizeof response), 0);
  assert_status("Connected");

  // The new server gives id 5 to another topic. /old is kept, but its id is not.
  nt4_topics_announce(5, "/new", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(5, 2));
  int64_t v = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/new", &v));
  TEST_ASSERT_EQUAL_INT64(2, v);
  TEST_ASSERT_TRUE(nt4_topics_get_int("/old", &v));
  TEST_ASSERT_EQUAL_INT64(1, v);
}

static void test_pcb_pool_exhausted_is_survived_and_retried(void) {
  const uint32_t base = nt4_connect_attempts();
  fake_lwip_set_pcb_pool(0);
  arm_client();
  nt4_poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());  // tcp_new() returned NULL
  assert_status("Retrying");
  TEST_ASSERT_EQUAL_UINT32(base, nt4_connect_attempts());  // no attempt was begun
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  advance_polling(NT4_TRANSPORT_RETRY_MS - 1, NT4_TRANSPORT_RETRY_MS);
  fake_lwip_set_pcb_pool(10);  // a pcb is free again, but the retry is not due yet
  nt4_poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  advance_polling(1, 1);
  TEST_ASSERT_NOT_NULL(fake_tcp_last_pcb());
  assert_status("Connecting");
}

// H1: the client's pcb must outrank every other connection's when the pcb pool is full.
static void test_client_pcb_priority_is_max(void) {
  struct tcp_pcb *pcb = begin_connect();
  TEST_ASSERT_EQUAL_INT(TCP_PRIO_MAX, fake_tcp_prio(pcb));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_connect_success_happy_path);
  RUN_TEST(test_status_is_idle_until_started_and_rejects_a_bad_address);
  RUN_TEST(test_tud_not_ready_makes_no_connection);
  RUN_TEST(test_handshake_wrong_accept_key_closes_and_retries);
  RUN_TEST(test_handshake_missing_accept_header_closes_and_retries);
  RUN_TEST(test_handshake_non_101_status_closes_and_retries);
  RUN_TEST(test_a_peer_that_never_answers_the_upgrade_is_dropped_after_10_seconds);
  RUN_TEST(test_handshake_with_accept_last_is_accepted_one_byte_at_a_time);
  RUN_TEST(test_read_timeout_boundary);
  RUN_TEST(test_peer_fin_closes_and_retries);
  RUN_TEST(test_peer_fin_before_the_upgrade_completes);
  RUN_TEST(test_peer_reset_does_not_touch_the_freed_pcb);
  RUN_TEST(test_peer_reset_with_the_debug_sink_on_does_not_write_to_the_freed_pcb);
  RUN_TEST(test_reset_while_waiting_for_the_upgrade);
  RUN_TEST(test_connect_refused_retries);
  RUN_TEST(test_tcp_connect_error_aborts_the_pcb_and_retries);
  RUN_TEST(test_abort_fallback_returns_err_abrt_from_recv);
  RUN_TEST(test_abort_fallback_on_handshake_failure_returns_err_abrt);
  RUN_TEST(test_restart_while_open_closes_the_old_pcb);
  RUN_TEST(test_reconnect_counter_and_fixed_retry_delay);
  RUN_TEST(test_reconnects_after_an_open_session_ends);
  RUN_TEST(test_an_id_the_new_session_reuses_feeds_only_its_own_topic);
  RUN_TEST(test_pcb_pool_exhausted_is_survived_and_retried);
  RUN_TEST(test_client_pcb_priority_is_max);
  return UNITY_END();
}
