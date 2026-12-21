// src/ws_session/ws_session.c, the real file, driven on the host: the one WebSocket session both NT4
// clients run on (ADR 0017). The peer is scripted through the fake lwIP (pbuf chains, segmentation,
// tcp_recved accounting); what the session sends goes to a test-defined send function, the second
// adapter of the seam, so a full send buffer or a hard failure is one assignment away. What the
// two clients share (segmentation, buffer-full skipping, pings and
// pongs, close frames, the 64-bit length form, the timeouts) is tested here once; their own tests keep
// only what is the client's own (src/nt4/networktables_ws.c, systemcore_diag_client.cpp).

#include <stdio.h>
#include <string.h>

#include "debug_log.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip_tcp_close.h"
#include "nt4_peer_script.h"
#include "unity.h"
#include "ws_session/ws_frame.h"
#include "ws_session/ws_session.h"

#define BUF_SIZE 1536  // the Hub's size; capacity is one byte less
#define CAPACITY (BUF_SIZE - 1)
#define RECORD_LEN 10  // the streaming handler's record: 0xAA, id, 8 bytes of padding

// ---- the client under the session -------------------------------------------------------------

static char s_buf[BUF_SIZE];
static ws_session_t s_session;
static uint32_t s_now_us;  // the session's microsecond clock
#define MS(n) ((uint32_t)(n) * 1000u)
static struct tcp_pcb *s_pcb;

typedef struct {
  char kind;  // 'T' text, 'B' binary
  size_t len;
  unsigned sum;
} message_t;

static message_t s_msgs[512];
static unsigned s_msg_count;
static unsigned s_opened;
static unsigned s_closed;
static char s_close_reason[96];
static char s_accepted_head[512];
static bool s_accept_result;
static bool
    s_end_in_text;  // the text handler ends the connection, as a client closing itself would

static uint8_t s_wire[8192];  // what the session sent
static size_t s_wire_len;
static err_t s_send_error;
static unsigned s_send_error_count;
static unsigned s_send_calls;

// The resend op: each call is logged (the kind), and answers s_resend_error for the first
// s_resend_error_count calls, ERR_OK after.
static uint8_t s_resent[16];
static unsigned s_resend_calls;
static err_t s_resend_error;
static unsigned s_resend_error_count;

static unsigned s_records;
static unsigned s_record_sum;
static unsigned s_stream_calls;
static bool s_saw_buffer_full;

static char s_log[4096];
static size_t s_log_len;

static void capture_log(const char *line) {
  const size_t n = strlen(line);
  if (s_log_len + n < sizeof s_log) {
    memcpy(s_log + s_log_len, line, n + 1);
    s_log_len += n;
  }
}

static int log_count(const char *needle) {
  int n = 0;
  for (const char *at = s_log; (at = strstr(at, needle)) != NULL; at += strlen(needle)) {
    ++n;
  }
  return n;
}

static void fail_hook(const char *msg) {
  TEST_FAIL_MESSAGE(msg);
}

static err_t op_send(void *ctx, const void *data, size_t len) {
  (void)ctx;
  ++s_send_calls;
  if (s_send_error_count > 0) {
    --s_send_error_count;
    return s_send_error;
  }
  TEST_ASSERT_TRUE(s_wire_len + len <= sizeof s_wire);
  memcpy(s_wire + s_wire_len, data, len);
  s_wire_len += len;
  return ERR_OK;
}

static err_t op_resend(void *ctx, uint8_t kind) {
  (void)ctx;
  TEST_ASSERT_TRUE(s_resend_calls < sizeof s_resent);
  s_resent[s_resend_calls++] = kind;
  if (s_resend_error_count > 0) {
    --s_resend_error_count;
    return s_resend_error;
  }
  return ERR_OK;
}

static bool op_accept_upgrade(void *ctx, const char *head) {
  (void)ctx;
  snprintf(s_accepted_head, sizeof s_accepted_head, "%s", head);
  return s_accept_result;
}

static void op_on_open(void *ctx) {
  (void)ctx;
  ++s_opened;
}

static void record(char kind, const uint8_t *payload, size_t len) {
  TEST_ASSERT_TRUE(s_msg_count < sizeof s_msgs / sizeof s_msgs[0]);
  message_t *m = &s_msgs[s_msg_count++];
  m->kind = kind;
  m->len = len;
  m->sum = 0;
  for (size_t i = 0; i < len; ++i) {
    m->sum += payload[i];
  }
}

static void op_on_text(void *ctx, const char *payload, size_t len) {
  (void)ctx;
  record('T', (const uint8_t *)payload, len);
  if (s_end_in_text) {
    ws_session_end(&s_session);
  }
}

static void op_on_binary(void *ctx, const uint8_t *payload, size_t len) {
  (void)ctx;
  record('B', payload, len);
}

static size_t op_on_stream(void *ctx, const uint8_t *data, size_t avail, size_t frame_left,
                           bool buffer_full, bool *give_up) {
  (void)ctx;
  ++s_stream_calls;
  s_saw_buffer_full = s_saw_buffer_full || buffer_full;
  size_t used = 0;
  while (avail - used >= RECORD_LEN) {
    if (data[used] == 0xFF) {  // a bad record: the rest of the frame is not worth reading
      *give_up = true;
      return used;
    }
    ++s_records;
    s_record_sum += data[used + 1];
    used += RECORD_LEN;
  }
  if (avail == frame_left && used < avail) {  // the frame ends in a cut-off record
    *give_up = true;
  }
  return used;
}

static void op_on_close(void *ctx, const char *reason) {
  (void)ctx;
  ++s_closed;
  snprintf(s_close_reason, sizeof s_close_reason, "%s", reason);
}

static const ws_session_ops_t kPlainOps = {
    .send = op_send,
    .resend = op_resend,
    .accept_upgrade = op_accept_upgrade,
    .on_open = op_on_open,
    .on_text = op_on_text,
    .on_binary = op_on_binary,
    .on_binary_stream = NULL,
    .on_close = op_on_close,
    .log_tag = "Test",
};

static const ws_session_ops_t kStreamingOps = {
    .send = op_send,
    .resend = op_resend,
    .accept_upgrade = op_accept_upgrade,
    .on_open = op_on_open,
    .on_text = op_on_text,
    .on_binary = op_on_binary,
    .on_binary_stream = op_on_stream,
    .on_close = op_on_close,
    .log_tag = "Test",
};

static err_t cb_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  (void)arg;
  (void)err;
  if (p == NULL) {
    return ERR_OK;
  }
  ws_session_receive(&s_session, pcb, p, s_now_us);
  pbuf_free(p);
  return ERR_OK;
}

static err_t cb_connected(void *arg, struct tcp_pcb *pcb, err_t err) {
  (void)arg;
  (void)pcb;
  (void)err;
  return ERR_OK;
}

static void release_pcb(void) {
  if (s_pcb != NULL) {
    (void)lwip_tcp_release(&s_pcb);
  }
}

void setUp(void) {
  fake_lwip_set_fail_hook(fail_hook);
  fake_lwip_reset();
  s_now_us = 0;
  s_pcb = NULL;
  s_msg_count = 0;
  s_opened = 0;
  s_closed = 0;
  s_close_reason[0] = '\0';
  s_accepted_head[0] = '\0';
  s_accept_result = true;
  s_end_in_text = false;
  s_wire_len = 0;
  s_send_error_count = 0;
  s_send_calls = 0;
  s_resend_calls = 0;
  s_resend_error_count = 0;
  s_records = 0;
  s_record_sum = 0;
  s_stream_calls = 0;
  s_saw_buffer_full = false;
  s_log_len = 0;
  s_log[0] = '\0';
  debug_log_set_sink(capture_log);
}

void tearDown(void) {
  release_pcb();
  debug_log_set_sink(NULL);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(NULL);
}

// A fresh connection (a new fake pcb) with the session in the upgrade phase.
static void begin_session(const ws_session_ops_t *ops) {
  release_pcb();
  s_msg_count = 0;
  s_records = 0;
  s_record_sum = 0;
  s_saw_buffer_full = false;
  ws_session_init(&s_session, ops, NULL, s_buf, sizeof s_buf);
  s_pcb = tcp_new();
  TEST_ASSERT_NOT_NULL(s_pcb);
  ip4_addr_t addr;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton("10.0.0.2", &addr));
  tcp_arg(s_pcb, NULL);
  tcp_recv(s_pcb, cb_recv);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_connect(s_pcb, (const ip_addr_t *)&addr, 6810, cb_connected));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(s_pcb));
  ws_session_begin(&s_session, s_now_us);
  TEST_ASSERT_EQUAL_INT(WS_PHASE_UPGRADE, ws_session_phase(&s_session));
}

static void upgrade(void) {
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  TEST_ASSERT_TRUE(len > 0);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(s_pcb, response, len, 0));
  TEST_ASSERT_EQUAL_INT(WS_PHASE_OPEN, ws_session_phase(&s_session));
}

static void open_session(const ws_session_ops_t *ops) {
  begin_session(ops);
  upgrade();
  s_opened = 0;
  s_wire_len = 0;
}

static void deliver(const uint8_t *bytes, size_t len, size_t segment, size_t node) {
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver_chain(s_pcb, bytes, len, segment, node));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(s_pcb));  // every byte acknowledged
}

static void assert_still_open(void) {
  TEST_ASSERT_EQUAL_INT(WS_PHASE_OPEN, ws_session_phase(&s_session));
  TEST_ASSERT_EQUAL_UINT(0, s_closed);
}

static void assert_closed(const char *reason) {
  TEST_ASSERT_EQUAL_INT(WS_PHASE_IDLE, ws_session_phase(&s_session));
  TEST_ASSERT_EQUAL_UINT(1, s_closed);
  TEST_ASSERT_EQUAL_STRING(reason, s_close_reason);
}

// What the session wrote, as client frames.
static peer_client_frame_t s_sent[64];
static int parse_sent(void) {
  const int n = peer_parse_client_frames(s_wire, s_wire_len, s_sent, 64);
  TEST_ASSERT_TRUE_MESSAGE(n >= 0, "the session wrote something that is not whole masked frames");
  return n;
}

static void assert_one_pong(const void *payload, size_t len) {
  TEST_ASSERT_EQUAL_INT(1, parse_sent());
  TEST_ASSERT_EQUAL_UINT8(0xA, s_sent[0].opcode);
  TEST_ASSERT_EQUAL_size_t(len, s_sent[0].len);
  if (len > 0) {
    TEST_ASSERT_EQUAL_MEMORY(payload, s_sent[0].payload, len);
  }
}

static uint8_t s_payload[80000];
static uint8_t s_frame[80100];
static uint8_t s_stream[100000];

// A masked server frame (RFC 6455 permits it; servers never send one, a session must unmask it).
static size_t masked_frame(uint8_t *out, uint8_t opcode, const void *payload, size_t len) {
  static const uint8_t mask[4] = {0x37, 0xfa, 0x21, 0x3d};
  TEST_ASSERT_TRUE(len < 126);
  out[0] = (uint8_t)(0x80 | opcode);
  out[1] = (uint8_t)(0x80 | len);
  memcpy(out + 2, mask, 4);
  for (size_t i = 0; i < len; ++i) {
    out[6 + i] = (uint8_t)(((const uint8_t *)payload)[i] ^ mask[i & 3]);
  }
  return 6 + len;
}

static unsigned sum_of(const void *bytes, size_t len) {
  unsigned sum = 0;
  for (size_t i = 0; i < len; ++i) {
    sum += ((const uint8_t *)bytes)[i];
  }
  return sum;
}

// ---- the upgrade ------------------------------------------------------------------------------

// Every segmentation of the response, with a frame already behind it in the same delivery.
static void test_upgrade_is_accepted_at_every_segmentation_and_the_next_frame_follows(void) {
  uint8_t stream[600];
  size_t len = peer_handshake_ok(stream, sizeof stream);
  const size_t head_len = len;
  len += peer_text_frame(stream + len, sizeof stream - len, "hello");
  for (size_t segment = 1; segment <= len; segment += (segment < 8 ? 1 : 11)) {
    s_msg_count = 0;
    s_opened = 0;
    begin_session(&kPlainOps);
    deliver(stream, len, segment, 0);
    char msg[64];
    snprintf(msg, sizeof msg, "segment size %u", (unsigned)segment);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_opened, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(1, s_msg_count, msg);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(5, s_msgs[0].len, msg);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(head_len, strlen(s_accepted_head), msg);
  }
}

// The client is handed the whole head through its blank line, last header's line end included: the
// NUL goes after the head, not over its final CR (the hub's old cut made an accept value in the last
// header unreadable).
static void test_the_head_handed_to_the_client_ends_with_its_blank_line(void) {
  uint8_t response[512];
  const size_t len =
      peer_http_response(response, sizeof response, "HTTP/1.1 101 Switching Protocols",
                         PEER_ACCEPT_VALUE, PEER_ACCEPT_LAST);
  begin_session(&kPlainOps);
  deliver(response, len, 13, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_opened);
  const size_t n = strlen(s_accepted_head);
  TEST_ASSERT_TRUE(n >= 4);
  TEST_ASSERT_EQUAL_STRING("\r\n\r\n", s_accepted_head + n - 4);
  TEST_ASSERT_NOT_NULL(strstr(s_accepted_head, "Sec-WebSocket-Accept: " PEER_ACCEPT_VALUE "\r\n"));
}

static void test_a_rejected_upgrade_closes_and_later_bytes_are_ignored(void) {
  s_accept_result = false;
  uint8_t response[600];
  size_t len = peer_handshake_ok(response, sizeof response);
  len += peer_text_frame(response + len, sizeof response - len, "late");
  begin_session(&kPlainOps);
  deliver(response, len, 0, 0);
  assert_closed("websocket handshake validation failed");
  TEST_ASSERT_EQUAL_UINT(0, s_opened);
  TEST_ASSERT_EQUAL_UINT(0, s_msg_count);
  deliver(response, len, 7, 0);  // still acknowledged to lwIP, never parsed
  TEST_ASSERT_EQUAL_UINT(1, s_closed);
  TEST_ASSERT_EQUAL_UINT(0, s_msg_count);
}

static void test_a_response_head_that_never_ends_overflows_and_closes(void) {
  begin_session(&kPlainOps);
  static uint8_t junk[BUF_SIZE * 2];
  memset(junk, 'a', sizeof junk);
  deliver(junk, sizeof junk, 100, 0);
  assert_closed("HTTP response overflow");
  TEST_ASSERT_EQUAL_UINT(0, s_opened);
}

// BEHAVIOR: NT4-CONN-002
static void test_a_server_that_never_answers_the_upgrade_is_dropped_after_ten_seconds(void) {
  begin_session(&kPlainOps);
  ws_session_poll(&s_session, MS(WS_SESSION_UPGRADE_TIMEOUT_MS));  // exactly at the limit: not yet
  TEST_ASSERT_EQUAL_UINT(0, s_closed);
  ws_session_poll(&s_session, MS(WS_SESSION_UPGRADE_TIMEOUT_MS) + 1);
  assert_closed("upgrade timeout");
}

// The wait counts from the last byte: a slow response is not a silent server.
static void test_a_slow_upgrade_response_restarts_the_upgrade_timeout(void) {
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  begin_session(&kPlainOps);
  s_now_us = MS(9000);
  deliver(response, 10, 0, 0);
  ws_session_poll(&s_session, MS(18000));  // 9 s after the last byte, 18 s after the connect
  TEST_ASSERT_EQUAL_UINT(0, s_closed);
  s_now_us = MS(18000);
  deliver(response + 10, len - 10, 0, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_opened);
}

// ---- the frame loop ---------------------------------------------------------------------------

static size_t build_mixed_stream(void) {
  size_t pos = 0;
  memset(s_payload, 'a', 300);
  pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0x1, 1, s_payload, 120, 0);
  for (size_t i = 0; i < 1200; ++i) {
    s_payload[i] = (uint8_t)(i * 7);
  }
  pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0x2, 1, s_payload, 1200, 0);
  pos += peer_ping_frame(s_stream + pos, sizeof s_stream - pos, "hi", 2);
  pos += masked_frame(s_stream + pos, 0x1, "masked text", 11);
  pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0x1, 1, s_payload, 90, 16);
  return pos;
}

static void check_mixed_stream(size_t segment, size_t node) {
  const size_t len = build_mixed_stream();
  open_session(&kPlainOps);
  deliver(s_stream, len, segment, node);
  char msg[64];
  snprintf(msg, sizeof msg, "segment %u, node %u", (unsigned)segment, (unsigned)node);
  assert_still_open();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(4, s_msg_count, msg);
  TEST_ASSERT_EQUAL_CHAR_MESSAGE('T', s_msgs[0].kind, msg);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(120, s_msgs[0].len, msg);
  TEST_ASSERT_EQUAL_CHAR_MESSAGE('B', s_msgs[1].kind, msg);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(1200, s_msgs[1].len, msg);
  unsigned expected = 0;
  for (size_t i = 0; i < 1200; ++i) {
    expected += (uint8_t)(i * 7);
  }
  TEST_ASSERT_EQUAL_UINT_MESSAGE(expected, s_msgs[1].sum, msg);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(11, s_msgs[2].len, msg);  // unmasked before the handler saw it
  TEST_ASSERT_EQUAL_UINT_MESSAGE(sum_of("masked text", 11), s_msgs[2].sum, msg);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(90, s_msgs[3].len, msg);
  assert_one_pong("hi", 2);
}

static void test_segmentation_does_not_change_what_is_delivered(void) {
  const size_t segments[] = {1, 7, 64, 1460, 0};
  for (size_t i = 0; i < sizeof segments / sizeof segments[0]; ++i) {
    check_mixed_stream(segments[i], 0);
  }
}

static void test_pbuf_chains_do_not_change_what_is_delivered(void) {
  const size_t nodes[] = {1, 13, 256};
  for (size_t i = 0; i < sizeof nodes / sizeof nodes[0]; ++i) {
    check_mixed_stream(400, nodes[i]);
  }
}

static void test_the_frame_counters_count_text_and_binary(void) {
  const size_t len = build_mixed_stream();
  open_session(&kPlainOps);
  deliver(s_stream, len, 0, 0);
  TEST_ASSERT_EQUAL_UINT32(3, s_session.stats.text_frames);
  TEST_ASSERT_EQUAL_UINT32(1, s_session.stats.binary_frames);
  TEST_ASSERT_EQUAL_UINT32(0, s_session.stats.streamed_frames);
}

// A 64-bit length field on a frame that fits is just a long way of writing a short one.
static void test_a_short_payload_in_the_64_bit_form_is_delivered(void) {
  open_session(&kPlainOps);
  const size_t len = peer_ws_frame(s_frame, sizeof s_frame, 0x1, 1, "abc", 3, 64);
  deliver(s_frame, len, 3, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_msg_count);
  TEST_ASSERT_EQUAL_size_t(3, s_msgs[0].len);
}

// A length past the cap (or with the top bit set) is a protocol error whatever else the frame is.
static void check_length_is_rejected(const uint8_t header[10]) {
  open_session(&kPlainOps);
  deliver(header, 10, 0, 0);
  assert_closed("invalid WS frame length");
}

static void test_a_64_bit_length_over_the_cap_closes(void) {
  const uint64_t over = (uint64_t)WS_MAX_PAYLOAD_LEN + 1u;
  uint8_t header[10] = {0x82, 0x7F};
  for (int i = 0; i < 8; ++i) {
    header[2 + i] = (uint8_t)(over >> (56 - 8 * i));
  }
  check_length_is_rejected(header);
}

static void test_a_64_bit_length_with_the_top_bit_set_closes(void) {
  const uint8_t header[10] = {0x82, 0x7F, 0x80, 0, 0, 0, 0, 0, 0, 0x10};
  check_length_is_rejected(header);
}

// Control and unknown frames the session ignores: a pong, a continuation, a reserved opcode.
static void test_pongs_and_unknown_opcodes_are_ignored(void) {
  open_session(&kPlainOps);
  size_t pos = 0;
  pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0xA, 1, "x", 1, 0);
  pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0x3, 1, "x", 1, 0);
  pos += peer_text_frame(s_stream + pos, sizeof s_stream - pos, "after");
  deliver(s_stream, pos, 0, 0);
  assert_still_open();
  TEST_ASSERT_EQUAL_UINT(1, s_msg_count);
}

// The first fragment is delivered, continuations dropped, and the session says so once per
// connection, on the primary channel.
static void test_a_fragmented_message_is_logged_once_per_connection(void) {
  size_t pos = 0;
  pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0x1, 0, "first", 5, 0);
  pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0x0, 0, "middle", 6, 0);
  pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0x0, 1, "last", 4, 0);
  open_session(&kPlainOps);
  deliver(s_stream, pos, 0, 0);
  assert_still_open();
  TEST_ASSERT_EQUAL_UINT(1, s_msg_count);
  TEST_ASSERT_EQUAL_size_t(5, s_msgs[0].len);
  TEST_ASSERT_EQUAL_INT(1, log_count("[Test] fragmented WebSocket message (opcode 0x01)"));
  open_session(&kPlainOps);  // a new connection reports it again
  deliver(s_stream, pos, 0, 0);
  TEST_ASSERT_EQUAL_INT(2, log_count("fragmented WebSocket message"));
}

// A handler that ends the connection (the client closing itself) stops the loop: nothing later in
// the same delivery reaches a handler, and the bytes are still acknowledged.
static void test_a_handler_that_ends_the_connection_stops_the_loop(void) {
  open_session(&kPlainOps);
  s_end_in_text = true;
  size_t pos = 0;
  pos += peer_text_frame(s_stream + pos, sizeof s_stream - pos, "one");
  pos += peer_text_frame(s_stream + pos, sizeof s_stream - pos, "two");
  deliver(s_stream, pos, 0, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_msg_count);
  TEST_ASSERT_EQUAL_INT(WS_PHASE_IDLE, ws_session_phase(&s_session));
  TEST_ASSERT_EQUAL_UINT(0, s_closed);  // the client ended it: no on_close
}

// ---- ping and pong ----------------------------------------------------------------------------

static void test_a_ping_is_answered_with_a_masked_pong_of_the_same_payload(void) {
  open_session(&kPlainOps);
  const size_t sizes[] = {0, 8, WS_CONTROL_PAYLOAD_MAX};
  for (size_t n = 0; n < sizeof sizes / sizeof sizes[0]; ++n) {
    uint8_t payload[WS_CONTROL_PAYLOAD_MAX];
    for (size_t i = 0; i < sizes[n]; ++i) {
      payload[i] = (uint8_t)(0x30 + n + 7 * i);
    }
    s_wire_len = 0;
    uint8_t ping[2 + WS_CONTROL_PAYLOAD_MAX];
    const size_t len = peer_ping_frame(ping, sizeof ping, payload, sizes[n]);
    deliver(ping, len, 0, 0);
    assert_still_open();
    assert_one_pong(payload, sizes[n]);  // fails unless the frame is masked
  }
}

// RFC 6455 5.5: a ping may carry at most 125 bytes; a longer one is a protocol error.
static void test_a_ping_over_125_bytes_closes(void) {
  open_session(&kPlainOps);
  uint8_t payload[126];
  memset(payload, 'p', sizeof payload);
  uint8_t ping[2 + 4 + 126];
  const size_t len = peer_ws_frame(ping, sizeof ping, 0x9, 1, payload, sizeof payload, 0);
  deliver(ping, len, 0, 0);
  assert_closed("ping payload over 125 bytes (protocol violation)");
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);
}

// A full send buffer keeps the connection: the pong waits and goes out once, at the next poll.
static void test_a_pong_that_hits_err_mem_is_queued_and_sent_once(void) {
  open_session(&kPlainOps);
  uint8_t payload[WS_CONTROL_PAYLOAD_MAX];
  for (size_t i = 0; i < sizeof payload; ++i) {
    payload[i] = (uint8_t)(0x55 + 5 * i);
  }
  uint8_t ping[2 + WS_CONTROL_PAYLOAD_MAX];
  const size_t len = peer_ping_frame(ping, sizeof ping, payload, sizeof payload);
  s_send_error = ERR_MEM;
  s_send_error_count = 1;
  deliver(ping, len, 0, 0);
  assert_still_open();
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);
  ws_session_poll(&s_session, s_now_us);
  assert_one_pong(payload, sizeof payload);
  s_wire_len = 0;
  ws_session_poll(&s_session, s_now_us + MS(1000));  // nothing left to send
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);
}

// A zero-length ping's pong is pending too: the flag, not the length, says so.
static void test_an_empty_pong_that_hits_err_mem_is_queued_and_sent_once(void) {
  open_session(&kPlainOps);
  uint8_t ping[2];
  const size_t len = peer_ping_frame(ping, sizeof ping, "", 0);
  s_send_error = ERR_MEM;
  s_send_error_count = 1;
  deliver(ping, len, 0, 0);
  ws_session_poll(&s_session, s_now_us);
  assert_one_pong("", 0);
  s_wire_len = 0;
  ws_session_poll(&s_session, s_now_us + MS(100));
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);
}

// A failed retry waits the retry delay, not the next poll.
static void test_a_queued_pong_waits_the_retry_delay_after_a_failed_retry(void) {
  open_session(&kPlainOps);
  uint8_t ping[16];
  const size_t len = peer_ping_frame(ping, sizeof ping, "abc", 3);
  s_send_error = ERR_MEM;
  s_send_error_count = 2;  // the first send, and the first retry
  deliver(ping, len, 0, 0);
  ws_session_poll(&s_session, MS(100));  // the failed retry
  TEST_ASSERT_EQUAL_UINT(2, s_send_calls);
  ws_session_poll(&s_session, MS(100 + WS_SESSION_SEND_RETRY_MS - 1));
  TEST_ASSERT_EQUAL_UINT(2, s_send_calls);
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);
  ws_session_poll(&s_session, MS(100 + WS_SESSION_SEND_RETRY_MS));
  assert_one_pong("abc", 3);
}

// ---- owed sends (the client's kinds) ----------------------------------------------------------

#define KIND_A 1
#define KIND_B 4

// A send the buffer refused stays owed: offered again once the retry delay has passed, and settled
// by the resend that goes through.
// BEHAVIOR: SYSDIAG-012
static void test_a_refused_send_is_owed_and_retried_after_the_delay(void) {
  open_session(&kPlainOps);
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_A, ERR_MEM, MS(100), "x"));
  ws_session_poll(&s_session, MS(100 + WS_SESSION_SEND_RETRY_MS - 1));
  TEST_ASSERT_EQUAL_UINT(0, s_resend_calls);
  ws_session_poll(&s_session, MS(100 + WS_SESSION_SEND_RETRY_MS));
  TEST_ASSERT_EQUAL_UINT(1, s_resend_calls);
  TEST_ASSERT_EQUAL_UINT8(KIND_A, s_resent[0]);
  ws_session_poll(&s_session, MS(5000));
  TEST_ASSERT_EQUAL_UINT(1, s_resend_calls);  // settled: not offered again
  assert_still_open();
}

// A send that goes through settles its kind, so a later poll has nothing to resend.
static void test_a_send_that_went_through_is_not_owed(void) {
  open_session(&kPlainOps);
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_A, ERR_MEM, MS(100), "x"));
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_A, ERR_OK, MS(110), "x"));
  ws_session_poll(&s_session, MS(5000));
  TEST_ASSERT_EQUAL_UINT(0, s_resend_calls);
}

// A resend the buffer refuses again waits another delay, and holds the later kinds back so they go out in
// the order they were owed.
static void test_a_resend_refused_again_waits_and_keeps_the_order(void) {
  open_session(&kPlainOps);
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_B, ERR_MEM, MS(100), "x"));
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_A, ERR_MEM, MS(100), "x"));
  s_resend_error = ERR_MEM;
  s_resend_error_count = 1;
  const uint32_t due = MS(100 + WS_SESSION_SEND_RETRY_MS);
  ws_session_poll(&s_session, due);
  TEST_ASSERT_EQUAL_UINT(1, s_resend_calls);  // refused: KIND_B waits behind KIND_A
  TEST_ASSERT_EQUAL_UINT8(KIND_A, s_resent[0]);
  ws_session_poll(&s_session, due + MS(WS_SESSION_SEND_RETRY_MS - 1));
  TEST_ASSERT_EQUAL_UINT(1, s_resend_calls);
  ws_session_poll(&s_session, due + MS(WS_SESSION_SEND_RETRY_MS));
  TEST_ASSERT_EQUAL_UINT(3, s_resend_calls);
  TEST_ASSERT_EQUAL_UINT8(KIND_A, s_resent[1]);
  TEST_ASSERT_EQUAL_UINT8(KIND_B, s_resent[2]);
  assert_still_open();
}

// The upgrade request is owed before the session is open: the retry runs in the upgrade phase too.
static void test_an_owed_send_is_retried_in_the_upgrade_phase(void) {
  begin_session(&kPlainOps);
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_A, ERR_MEM, 0, "x"));
  ws_session_poll(&s_session, MS(WS_SESSION_SEND_RETRY_MS));
  TEST_ASSERT_EQUAL_UINT(1, s_resend_calls);
  TEST_ASSERT_EQUAL_INT(WS_PHASE_UPGRADE, ws_session_phase(&s_session));
}

// The server answering the upgrade settles whatever the upgrade phase still owed: the upgrade request
// is never sent again on the open WebSocket (only a server that answers before it got the request
// could get here).
static void test_what_the_upgrade_phase_owed_is_dropped_once_the_session_opens(void) {
  begin_session(&kPlainOps);
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_A, ERR_MEM, 0, "x"));
  upgrade();
  TEST_ASSERT_EQUAL_INT(WS_PHASE_OPEN, ws_session_phase(&s_session));
  ws_session_poll(&s_session, MS(5000));
  TEST_ASSERT_EQUAL_UINT(0, s_resend_calls);
}

// Only a hard error ends the connection: in the first send's outcome (settle) or in a resend.
static void test_a_hard_error_closes_the_session(void) {
  open_session(&kPlainOps);
  TEST_ASSERT_FALSE(ws_session_settle(&s_session, KIND_A, ERR_CONN, MS(100), "my reason"));
  assert_closed("my reason");

  open_session(&kPlainOps);
  s_closed = 0;
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_A, ERR_MEM, MS(100), "x"));
  s_resend_error = ERR_CONN;
  s_resend_error_count = 1;
  ws_session_poll(&s_session, MS(100 + WS_SESSION_SEND_RETRY_MS));
  assert_closed("owed send failed");
  ws_session_poll(&s_session, MS(1000));
  TEST_ASSERT_EQUAL_UINT(1, s_resend_calls);  // nothing is owed on a closed connection
}

// What was owed belongs to the connection that ended (a client closing itself, or a new one beginning).
static void test_what_was_owed_is_forgotten_when_the_connection_ends(void) {
  open_session(&kPlainOps);
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_A, ERR_MEM, MS(100), "x"));
  ws_session_end(&s_session);
  ws_session_poll(&s_session, MS(5000));
  TEST_ASSERT_EQUAL_UINT(0, s_resend_calls);

  begin_session(&kPlainOps);
  TEST_ASSERT_TRUE(ws_session_settle(&s_session, KIND_B, ERR_MEM, MS(100), "x"));
  ws_session_begin(&s_session, MS(100));  // the next connection
  ws_session_poll(&s_session, MS(5000));
  TEST_ASSERT_EQUAL_UINT(0, s_resend_calls);
}

// Only the latest pong has any value to a keepalive: a newer ping's pong replaces the queued one.
static void test_a_newer_pong_supersedes_a_queued_one(void) {
  open_session(&kPlainOps);
  uint8_t pings[40];
  size_t len = peer_ping_frame(pings, sizeof pings, "one", 3);
  len += peer_ping_frame(pings + len, sizeof pings - len, "two", 3);
  s_send_error = ERR_MEM;
  s_send_error_count = 1;  // the first pong queues; the second goes out at once
  deliver(pings, len, 0, 0);
  assert_one_pong("two", 3);
  s_wire_len = 0;
  ws_session_poll(&s_session, s_now_us + MS(1000));
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);  // the queued one was dropped
}

static void test_a_pong_that_fails_hard_closes(void) {
  open_session(&kPlainOps);
  uint8_t ping[16];
  const size_t len = peer_ping_frame(ping, sizeof ping, "abc", 3);
  s_send_error = ERR_CONN;
  s_send_error_count = 1;
  deliver(ping, len, 0, 0);
  assert_closed("pong frame send failed");
}

static void test_a_queued_pong_that_fails_hard_on_retry_closes(void) {
  open_session(&kPlainOps);
  uint8_t ping[16];
  const size_t len = peer_ping_frame(ping, sizeof ping, "abc", 3);
  s_send_error = ERR_MEM;
  s_send_error_count = 1;
  deliver(ping, len, 0, 0);
  s_send_error = ERR_RST;
  s_send_error_count = 1;
  ws_session_poll(&s_session, s_now_us);
  assert_closed("queued pong send failed");
}

// A queued pong belongs to its connection: ending it drops the pong.
static void test_ending_the_session_drops_a_queued_pong(void) {
  open_session(&kPlainOps);
  uint8_t ping[16];
  const size_t len = peer_ping_frame(ping, sizeof ping, "abc", 3);
  s_send_error = ERR_MEM;
  s_send_error_count = 1;
  deliver(ping, len, 0, 0);
  ws_session_end(&s_session);
  ws_session_begin(&s_session, s_now_us);  // the same pcb, a new session state
  upgrade();
  ws_session_poll(&s_session, s_now_us + MS(1000));
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);
}

// ---- close frame ------------------------------------------------------------------------------

static void test_a_close_frame_with_a_code_is_logged_and_closes(void) {
  open_session(&kPlainOps);
  uint8_t frame[64];
  size_t len = peer_close_frame(frame, sizeof frame, 1001, "going away");
  len += peer_text_frame(frame + len, sizeof frame - len, "late");  // behind the close
  deliver(frame, len, 0, 0);
  assert_closed("received close frame");
  TEST_ASSERT_EQUAL_INT(1, log_count("[Test] close code=1001 reason=going away"));
  TEST_ASSERT_EQUAL_UINT(0, s_msg_count);
}

static void test_a_close_frame_without_a_code_closes_too(void) {
  open_session(&kPlainOps);
  uint8_t frame[8];
  const size_t len = peer_ws_frame(frame, sizeof frame, 0x8, 1, "", 0, 0);
  deliver(frame, len, 0, 0);
  assert_closed("received close frame");
  TEST_ASSERT_EQUAL_INT(1, log_count("[Test] close frame, no code or reason (len=0)"));
}

// ---- the read timeout -------------------------------------------------------------------------

// BEHAVIOR: NT4-CONN-002
static void test_a_silent_open_session_is_dropped_at_the_read_timeout(void) {
  open_session(&kPlainOps);
  ws_session_poll(&s_session, MS(WS_SESSION_READ_TIMEOUT_MS) - 1);
  TEST_ASSERT_EQUAL_UINT(0, s_closed);
  ws_session_poll(&s_session, MS(WS_SESSION_READ_TIMEOUT_MS));
  assert_closed("read timeout -- possible half-open connection");
}

// BEHAVIOR: NT4-CONN-002
static void test_data_from_the_peer_restarts_the_read_timeout(void) {
  open_session(&kPlainOps);
  s_now_us = MS(WS_SESSION_READ_TIMEOUT_MS - 1000);
  uint8_t frame[8];
  deliver(frame, peer_text_frame(frame, sizeof frame, "x"), 0, 0);
  ws_session_poll(&s_session, MS(WS_SESSION_READ_TIMEOUT_MS * 2 - 1000) - 1);
  TEST_ASSERT_EQUAL_UINT(0, s_closed);
  ws_session_poll(&s_session, MS(WS_SESSION_READ_TIMEOUT_MS * 2 - 1000));
  assert_closed("read timeout -- possible half-open connection");
}

// The millisecond clock wraps every 49.7 days: the comparison holds across it.
static void test_the_timeouts_survive_the_clock_wrap(void) {
  s_now_us = 0xFFFFFFFFu - MS(10000);
  begin_session(&kPlainOps);
  ws_session_poll(&s_session, s_now_us + MS(WS_SESSION_UPGRADE_TIMEOUT_MS));
  TEST_ASSERT_EQUAL_UINT(0, s_closed);
  upgrade();
  ws_session_poll(&s_session, s_now_us + MS(WS_SESSION_READ_TIMEOUT_MS) - 1);
  TEST_ASSERT_EQUAL_UINT(0, s_closed);
  ws_session_poll(&s_session, s_now_us + MS(WS_SESSION_READ_TIMEOUT_MS));
  assert_closed("read timeout -- possible half-open connection");
}

static void test_an_idle_session_has_no_timeouts_and_no_pong(void) {
  begin_session(&kPlainOps);
  ws_session_end(&s_session);
  ws_session_poll(&s_session, 0x7FFFFFFFu);
  TEST_ASSERT_EQUAL_UINT(0, s_closed);
  TEST_ASSERT_EQUAL_UINT(0, s_send_calls);
}

// ---- a frame larger than the buffer, whole-skip mode ------------------------------------------

static size_t text_frame_total(size_t total, int len_form) {
  // A frame of exactly `total` bytes in the 16-bit length form (a 4-byte header).
  memset(s_payload, 'x', sizeof s_payload);
  return peer_ws_frame(s_frame, sizeof s_frame, 0x1, 1, s_payload, total - 4, len_form);
}

// 1,535 bytes fit; 1,536 and 1,537 do not and are skipped whole; the frame after them arrives.
static void test_frames_at_the_buffer_limit_are_delivered_and_longer_ones_skipped(void) {
  const size_t segments[] = {1460, 1};
  for (size_t i = 0; i < 2; ++i) {
    open_session(&kPlainOps);
    s_log_len = 0;
    s_log[0] = '\0';
    size_t pos = 0;
    const size_t totals[] = {CAPACITY, CAPACITY + 1, CAPACITY + 2};
    for (size_t k = 0; k < 3; ++k) {
      const size_t n = text_frame_total(totals[k], 16);
      memcpy(s_stream + pos, s_frame, n);
      pos += n;
    }
    pos += peer_ws_frame(s_stream + pos, sizeof s_stream - pos, 0x1, 1, "after", 5, 16);
    deliver(s_stream, pos, segments[i], 0);
    assert_still_open();
    TEST_ASSERT_EQUAL_UINT(2, s_msg_count);
    TEST_ASSERT_EQUAL_size_t(CAPACITY - 4, s_msgs[0].len);
    TEST_ASSERT_EQUAL_size_t(5, s_msgs[1].len);
    // The first skipped frame is logged; later ones only at trace level.
    TEST_ASSERT_EQUAL_INT(1, log_count("skipping a "));
    TEST_ASSERT_EQUAL_INT(
        1, log_count("[Test] skipping a 1536-byte WebSocket frame (opcode 0x01): larger than the "
                     "1536-byte receive buffer"));
  }
}

// The skipped frame's bytes are acknowledged to lwIP as they arrive, and the link carries on.
static void test_a_frame_larger_than_the_buffer_is_skipped_in_either_form(void) {
  const uint8_t opcodes[2] = {0x1, 0x2};
  for (int n = 0; n < 2; ++n) {
    open_session(&kPlainOps);
    memset(s_payload, 'y', sizeof s_payload);
    size_t used =
        peer_ws_frame(s_stream, sizeof s_stream - 20, opcodes[n], 1, s_payload, 70000, 64);
    TEST_ASSERT_EQUAL_size_t(70010, used);
    used += peer_ping_frame(s_stream + used, sizeof s_stream - used, "probe", 5);  // the next frame
    deliver(s_stream, used, 1460, 13);
    assert_still_open();
    TEST_ASSERT_EQUAL_UINT(0, s_msg_count);
    assert_one_pong("probe", 5);
  }
}

// ---- the opt-in streaming mode ----------------------------------------------------------------

static size_t put_records(uint8_t *out, size_t first, size_t count) {
  size_t pos = 0;
  for (size_t k = first; k < first + count; ++k) {
    memset(out + pos, 0, RECORD_LEN);
    out[pos] = 0xAA;
    out[pos + 1] = (uint8_t)(k % 100);
    pos += RECORD_LEN;
  }
  return pos;
}

static unsigned record_sum(size_t first, size_t count) {
  unsigned sum = 0;
  for (size_t k = first; k < first + count; ++k) {
    sum += (unsigned)(k % 100);
  }
  return sum;
}

static size_t record_frame(uint8_t *out, size_t cap, size_t first, size_t count, int len_form) {
  const size_t len = put_records(s_payload, first, count);
  return peer_ws_frame(out, cap, 0x2, 1, s_payload, len, len_form);
}

// BEHAVIOR: NT4-RX-003
static void test_an_oversized_binary_frame_is_streamed_record_by_record(void) {
  const size_t segments[] = {1460, 7, 0};
  const int forms[] = {16, 64};
  for (size_t i = 0; i < 2; ++i) {
    for (size_t f = 0; f < 2; ++f) {
      open_session(&kStreamingOps);
      size_t pos = 0;
      pos += record_frame(s_stream + pos, sizeof s_stream - pos, 0, 600, forms[f]);  // 6,000 bytes
      pos += record_frame(s_stream + pos, sizeof s_stream - pos, 600, 5, 0);         // a small one
      deliver(s_stream, pos, segments[i], 0);
      assert_still_open();
      TEST_ASSERT_EQUAL_UINT(600, s_records);  // the 5-record frame is an ordinary message
      TEST_ASSERT_EQUAL_UINT(record_sum(0, 600), s_record_sum);
      TEST_ASSERT_EQUAL_UINT(1, s_msg_count);  // the small frame took the ordinary path
      TEST_ASSERT_EQUAL_UINT32(1, s_session.stats.streamed_frames);
      TEST_ASSERT_EQUAL_UINT32(2, s_session.stats.binary_frames);
      TEST_ASSERT_EQUAL_INT(0, log_count("skipping a "));
      // Told the buffer is full when a delivery fills it (the whole frame at once), not for small cuts.
      TEST_ASSERT_EQUAL(segments[i] == 0, s_saw_buffer_full);
    }
  }
}

// A 70,000-byte payload cannot be written in the 16-bit form; the streaming reads its 10-byte header.
static void test_a_70000_byte_binary_frame_is_streamed_and_the_connection_stays_open(void) {
  open_session(&kStreamingOps);
  size_t pos = 0;
  pos += record_frame(s_stream + pos, sizeof s_stream - pos, 0, 7000, 0);
  TEST_ASSERT_EQUAL_UINT(70010, pos);
  pos += record_frame(s_stream + pos, sizeof s_stream - pos, 7000, 4, 0);
  deliver(s_stream, pos, 1460, 13);
  assert_still_open();
  TEST_ASSERT_EQUAL_UINT(7000, s_records);
  TEST_ASSERT_EQUAL_UINT(record_sum(0, 7000), s_record_sum);
  TEST_ASSERT_EQUAL_UINT(1, s_msg_count);
}

// A bad record costs the rest of its frame and nothing else: the frames around it arrive, however
// the bytes are cut. Both where the frame ends in the buffer and where it does not.
static void test_a_bad_record_drops_the_rest_of_a_streamed_frame_only(void) {
  const size_t segments[] = {1460, 7, 0};
  for (size_t i = 0; i < 3; ++i) {
    open_session(&kStreamingOps);
    size_t len = put_records(s_payload, 0, 300);
    memset(s_payload + len, 0, RECORD_LEN);
    s_payload[len] = 0xFF;  // the bad record
    len += RECORD_LEN;
    len += put_records(s_payload + len, 300, 300);
    size_t pos = peer_ws_frame(s_stream, sizeof s_stream, 0x2, 1, s_payload, len, 16);
    pos += peer_text_frame(s_stream + pos, sizeof s_stream - pos, "after");
    deliver(s_stream, pos, segments[i], 0);
    assert_still_open();
    char msg[32];
    snprintf(msg, sizeof msg, "segment %u", (unsigned)segments[i]);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(300, s_records, msg);
    TEST_ASSERT_EQUAL_UINT(1, s_msg_count);  // "after"
    TEST_ASSERT_EQUAL_CHAR('T', s_msgs[0].kind);
  }
}

// A frame that ends in a cut-off record is the handler's call too (give_up at the end of the frame).
static void test_a_streamed_frame_that_ends_mid_record_is_dropped_and_the_next_arrives(void) {
  open_session(&kStreamingOps);
  size_t len = put_records(s_payload, 0, 300);
  len += 4;  // four stray bytes after the last whole record
  size_t pos = peer_ws_frame(s_stream, sizeof s_stream, 0x2, 1, s_payload, len, 16);
  pos += peer_text_frame(s_stream + pos, sizeof s_stream - pos, "after");
  deliver(s_stream, pos, 1460, 0);
  assert_still_open();
  TEST_ASSERT_EQUAL_UINT(300, s_records);
  TEST_ASSERT_EQUAL_UINT(1, s_msg_count);
}

// Streaming is for the unmasked, unfragmented binary frame servers send; anything else too big is
// skipped whole, streaming session or not.
static void test_streaming_leaves_other_oversized_frames_to_the_skip(void) {
  open_session(&kStreamingOps);
  size_t pos = 0;
  pos += text_frame_total(CAPACITY + 500, 16);
  memcpy(s_stream, s_frame, pos);
  // a masked binary frame, large: the 16-bit form with the mask bit set
  const size_t big = 3000;
  s_stream[pos++] = 0x82;
  s_stream[pos++] = 0x80 | 126;
  s_stream[pos++] = (uint8_t)(big >> 8);
  s_stream[pos++] = (uint8_t)big;
  s_stream[pos++] = 1;
  s_stream[pos++] = 2;
  s_stream[pos++] = 3;
  s_stream[pos++] = 4;
  memset(s_stream + pos, 0xAA, big);
  pos += big;
  pos += peer_text_frame(s_stream + pos, sizeof s_stream - pos, "after");
  deliver(s_stream, pos, 1460, 0);
  assert_still_open();
  TEST_ASSERT_EQUAL_UINT(0, s_records);
  TEST_ASSERT_EQUAL_UINT32(0, s_session.stats.streamed_frames);
  TEST_ASSERT_EQUAL_UINT(1, s_msg_count);
  TEST_ASSERT_EQUAL_INT(1, log_count("skipping a "));  // logged once, for the first
}

// Without the opt-in the same oversized binary frame is skipped whole, never handed over.
static void test_without_streaming_an_oversized_binary_frame_is_skipped_whole(void) {
  open_session(&kPlainOps);
  size_t pos = record_frame(s_stream, sizeof s_stream, 0, 600, 16);
  pos += peer_text_frame(s_stream + pos, sizeof s_stream - pos, "after");
  deliver(s_stream, pos, 1460, 0);
  assert_still_open();
  TEST_ASSERT_EQUAL_UINT(0, s_records);
  TEST_ASSERT_EQUAL_UINT(1, s_msg_count);
  TEST_ASSERT_EQUAL_INT(1, log_count("skipping a 6004-byte WebSocket frame (opcode 0x02)"));
}

// Every byte delivered is acknowledged, streamed, skipped or buffered, at any cut.
static void test_every_delivered_byte_is_acknowledged_in_every_mode(void) {
  open_session(&kStreamingOps);
  size_t pos = 0;
  pos += text_frame_total(CAPACITY + 500, 16);
  memcpy(s_stream, s_frame, pos);
  pos += record_frame(s_stream + pos, sizeof s_stream - pos, 0, 600, 16);
  pos += peer_text_frame(s_stream + pos, sizeof s_stream - pos, "after");
  const unsigned acked_before = fake_tcp_acked_window(s_pcb);
  size_t at = 0;
  while (at < pos) {
    const size_t n = pos - at < 1000 ? pos - at : 1000;
    deliver(s_stream + at, n, 0, 0);
    at += n;
  }
  TEST_ASSERT_EQUAL_UINT((unsigned)pos, fake_tcp_acked_window(s_pcb) - acked_before);
  TEST_ASSERT_EQUAL_UINT(600, s_records);
  assert_still_open();
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_upgrade_is_accepted_at_every_segmentation_and_the_next_frame_follows);
  RUN_TEST(test_the_head_handed_to_the_client_ends_with_its_blank_line);
  RUN_TEST(test_a_rejected_upgrade_closes_and_later_bytes_are_ignored);
  RUN_TEST(test_a_response_head_that_never_ends_overflows_and_closes);
  RUN_TEST(test_a_server_that_never_answers_the_upgrade_is_dropped_after_ten_seconds);
  RUN_TEST(test_a_slow_upgrade_response_restarts_the_upgrade_timeout);
  RUN_TEST(test_segmentation_does_not_change_what_is_delivered);
  RUN_TEST(test_pbuf_chains_do_not_change_what_is_delivered);
  RUN_TEST(test_the_frame_counters_count_text_and_binary);
  RUN_TEST(test_a_short_payload_in_the_64_bit_form_is_delivered);
  RUN_TEST(test_a_64_bit_length_over_the_cap_closes);
  RUN_TEST(test_a_64_bit_length_with_the_top_bit_set_closes);
  RUN_TEST(test_pongs_and_unknown_opcodes_are_ignored);
  RUN_TEST(test_a_fragmented_message_is_logged_once_per_connection);
  RUN_TEST(test_a_handler_that_ends_the_connection_stops_the_loop);
  RUN_TEST(test_a_ping_is_answered_with_a_masked_pong_of_the_same_payload);
  RUN_TEST(test_a_ping_over_125_bytes_closes);
  RUN_TEST(test_a_pong_that_hits_err_mem_is_queued_and_sent_once);
  RUN_TEST(test_an_empty_pong_that_hits_err_mem_is_queued_and_sent_once);
  RUN_TEST(test_a_queued_pong_waits_the_retry_delay_after_a_failed_retry);
  RUN_TEST(test_a_newer_pong_supersedes_a_queued_one);
  RUN_TEST(test_a_pong_that_fails_hard_closes);
  RUN_TEST(test_a_queued_pong_that_fails_hard_on_retry_closes);
  RUN_TEST(test_ending_the_session_drops_a_queued_pong);
  RUN_TEST(test_a_close_frame_with_a_code_is_logged_and_closes);
  RUN_TEST(test_a_close_frame_without_a_code_closes_too);
  RUN_TEST(test_a_silent_open_session_is_dropped_at_the_read_timeout);
  RUN_TEST(test_data_from_the_peer_restarts_the_read_timeout);
  RUN_TEST(test_the_timeouts_survive_the_clock_wrap);
  RUN_TEST(test_an_idle_session_has_no_timeouts_and_no_pong);
  RUN_TEST(test_frames_at_the_buffer_limit_are_delivered_and_longer_ones_skipped);
  RUN_TEST(test_a_refused_send_is_owed_and_retried_after_the_delay);
  RUN_TEST(test_a_send_that_went_through_is_not_owed);
  RUN_TEST(test_a_resend_refused_again_waits_and_keeps_the_order);
  RUN_TEST(test_an_owed_send_is_retried_in_the_upgrade_phase);
  RUN_TEST(test_what_the_upgrade_phase_owed_is_dropped_once_the_session_opens);
  RUN_TEST(test_a_hard_error_closes_the_session);
  RUN_TEST(test_what_was_owed_is_forgotten_when_the_connection_ends);
  RUN_TEST(test_a_frame_larger_than_the_buffer_is_skipped_in_either_form);
  RUN_TEST(test_an_oversized_binary_frame_is_streamed_record_by_record);
  RUN_TEST(test_a_70000_byte_binary_frame_is_streamed_and_the_connection_stays_open);
  RUN_TEST(test_a_bad_record_drops_the_rest_of_a_streamed_frame_only);
  RUN_TEST(test_a_streamed_frame_that_ends_mid_record_is_dropped_and_the_next_arrives);
  RUN_TEST(test_streaming_leaves_other_oversized_frames_to_the_skip);
  RUN_TEST(test_without_streaming_an_oversized_binary_frame_is_skipped_whole);
  RUN_TEST(test_every_delivered_byte_is_acknowledged_in_every_mode);
  return UNITY_END();
}
