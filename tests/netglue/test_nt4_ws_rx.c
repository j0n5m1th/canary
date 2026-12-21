// src/nt4/networktables_ws.c, the real file, driven on the host through the fake lwIP: how the
// client's side of the receive path: what the NT4 handlers do with what the WebSocket session
// hands them (announces, value records, a binary frame larger than the receive buffer decoded record
// by record, bad records costing only themselves). The session's own framing rules (segmentation,
// skipping, lengths, close, acknowledgement) are tested in test_ws_session.c.

#include <stdio.h>
#include <stdlib.h>

#include "nt4_glue_fixture.h"

// networktables_ws.c's receive buffer (NT4_RX_BUF); one byte of it stays spare, so a frame of up to
// RX_BUF - 1 bytes fits and anything longer is skipped or streamed.
#define RX_BUF 8192
#define TOPICS 16
#define RECORD_LEN 7  // one value record: fixarray(4), id, timestamp 0, type int, uint16 value

#define SKIP_NEEDLE "skipping a "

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

// ---- helpers ----------------------------------------------------------------------------------

static char s_log[4096];  // what the client logged to the primary sink since open_session()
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

// One counter from nt4_diagnostics(): the token that starts with `key` (F T B A V U E O N R).
static unsigned long diag(char key) {
  const char *text = nt4_diagnostics();
  unsigned long value = 0;
  int found = 0;
  for (const char *at = text; *at != '\0'; ++at) {
    if (*at == key && (at == text || at[-1] == ' ')) {
      value = strtoul(at + 1, NULL, 10);
      found = 1;
      break;
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(found, "diagnostics counter not found");
  return value;
}

static struct {
  unsigned long frames, text, binary, announces, values, unknown, errors, oversize, streamed;
} s_base;

static void snapshot_counters(void) {
  s_base.frames = diag('F');
  s_base.text = diag('T');
  s_base.binary = diag('B');
  s_base.announces = diag('A');
  s_base.values = diag('V');
  s_base.unknown = diag('U');
  s_base.errors = diag('E');
  s_base.oversize = diag('O');
  s_base.streamed = diag('R');
}

static unsigned long since_values(void) {
  return diag('V') - s_base.values;
}
static unsigned long since_streamed(void) {
  return diag('R') - s_base.streamed;
}
static unsigned long since_announces(void) {
  return diag('A') - s_base.announces;
}

static char s_topic_name[TOPICS][16];

static void announce_value_topics(void) {
  for (int i = 0; i < TOPICS; ++i) {
    snprintf(s_topic_name[i], sizeof s_topic_name[i], "/R/t%d", i);
    nt4_topics_announce((uint32_t)(i + 1), s_topic_name[i], "int");
  }
}

// A fresh fake world with the value topics announced, an open connection, and the client's log
// captured (replacing the NT4 sink, so the wire carries only protocol traffic).
static struct tcp_pcb *open_session(void) {
  restart_clean();
  nt4_topics_reset();
  struct tcp_pcb *pcb = open_connection();
  announce_value_topics();  // the session's ids: a new connection forgets the previous session's
  debug_log_set_sink(capture_log);
  s_log_len = 0;
  s_log[0] = '\0';
  drain_wire();
  wire_reset();
  snapshot_counters();
  return pcb;
}

static void assert_open(struct tcp_pcb *pcb) {
  assert_status("Connected");
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
}

// Records k = first .. first + count - 1: record k sets topic k % TOPICS to k. Returns the bytes.
static size_t put_records(uint8_t *out, size_t first, size_t count) {
  size_t pos = 0;
  for (size_t k = first; k < first + count; ++k) {
    out[pos++] = 0x94;
    out[pos++] = (uint8_t)(k % TOPICS + 1);
    out[pos++] = 0x00;
    out[pos++] = 0x02;
    out[pos++] = 0xCD;
    out[pos++] = (uint8_t)(k >> 8);
    out[pos++] = (uint8_t)k;
  }
  return pos;
}

// After records 0 .. total - 1 (in any framing), every topic holds the last k written to it.
static void assert_values_after(size_t total) {
  for (size_t t = 0; t < TOPICS && t < total; ++t) {
    size_t last = t;
    while (last + TOPICS < total) {
      last += TOPICS;
    }
    int64_t value = -1;
    char msg[64];
    snprintf(msg, sizeof msg, "topic %u has no value", (unsigned)t);
    TEST_ASSERT_TRUE_MESSAGE(nt4_get_int(s_topic_name[t], &value), msg);
    snprintf(msg, sizeof msg, "topic %u holds the wrong value", (unsigned)t);
    TEST_ASSERT_EQUAL_INT64_MESSAGE((int64_t)last, value, msg);
  }
}

// `[{"method":"announce",...}]` padded with spaces so the whole frame payload is exactly
// payload_len bytes (at least the announce's own length).
static size_t put_announce_json(uint8_t *out, size_t payload_len, int id, const char *name) {
  char head[160];
  const int n = snprintf(head, sizeof head,
                         "[{\"method\":\"announce\",\"params\":{\"id\":%d,\"name\":\"%s\","
                         "\"type\":\"int\"}}",
                         id, name);
  TEST_ASSERT_TRUE(n > 0 && (size_t)n + 1 <= payload_len);
  memcpy(out, head, (size_t)n);
  memset(out + n, ' ', payload_len - (size_t)n - 1);
  out[payload_len - 1] = ']';
  return payload_len;
}

static uint8_t s_payload[80000];
static uint8_t s_frame[80100];
static uint8_t s_stream[100000];  // several frames back to back

static size_t text_announce_frame(uint8_t *out, size_t cap, size_t payload_len, int len_form,
                                  int id, const char *name) {
  put_announce_json(s_payload, payload_len, id, name);
  return peer_ws_frame(out, cap, 0x1, 1, s_payload, payload_len, len_form);
}

static size_t record_frame(uint8_t *out, size_t cap, size_t first, size_t count, int len_form) {
  const size_t len = put_records(s_payload, first, count);
  return peer_ws_frame(out, cap, 0x2, 1, s_payload, len, len_form);
}

static void deliver_all(struct tcp_pcb *pcb, const uint8_t *bytes, size_t len, size_t segment,
                        size_t node) {
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver_chain(pcb, bytes, len, segment, node));
  drain_wire();
}

// ---- 1. segmentation independence -------------------------------------------------------------

// A stream of every frame kind: a text announce, a small value frame, a ping, a value frame larger
// than the receive buffer (streamed), another announce and a trailing value frame.
static size_t build_mixed_stream(size_t *records_total) {
  size_t pos = 0;
  size_t k = 0;
  pos += text_announce_frame(s_stream + pos, sizeof s_stream - pos, 120, 0, 100, "/A/first");
  pos += record_frame(s_stream + pos, sizeof s_stream - pos, k, 50, 0);
  k += 50;
  pos += peer_ping_frame(s_stream + pos, sizeof s_stream - pos, "hi", 2);
  pos += record_frame(s_stream + pos, sizeof s_stream - pos, k, 2857, 0);  // 19,999 bytes
  k += 2857;
  pos += text_announce_frame(s_stream + pos, sizeof s_stream - pos, 90, 0, 101, "/A/second");
  pos += record_frame(s_stream + pos, sizeof s_stream - pos, k, 3, 0);
  k += 3;
  *records_total = k;
  return pos;
}

static void check_mixed_stream(size_t segment, size_t node) {
  size_t records = 0;
  const size_t len = build_mixed_stream(&records);
  struct tcp_pcb *pcb = open_session();
  deliver_all(pcb, s_stream, len, segment, node);
  char msg[96];
  snprintf(msg, sizeof msg, "segment %u, node %u", (unsigned)segment, (unsigned)node);
  assert_open(pcb);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(records, since_values(), msg);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(2, since_announces(), msg);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, since_streamed(), msg);
  assert_values_after(records);
  char type[16];
  TEST_ASSERT_TRUE_MESSAGE(nt4_get_announced_type("/A/first", type, sizeof type), msg);
  TEST_ASSERT_TRUE_MESSAGE(nt4_get_announced_type("/A/second", type, sizeof type), msg);
  parse_wire();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, count_frames_with_opcode(0xA), msg);  // the ping's pong
}

static void test_segmentation_does_not_change_what_is_decoded(void) {
  const size_t segments[] = {1, 7, 64, 1460, 0};
  for (size_t i = 0; i < sizeof segments / sizeof segments[0]; ++i) {
    check_mixed_stream(segments[i], 0);
  }
}

static void test_pbuf_chains_do_not_change_what_is_decoded(void) {
  const size_t nodes[] = {1, 13, 256};
  for (size_t i = 0; i < sizeof nodes / sizeof nodes[0]; ++i) {
    check_mixed_stream(400, nodes[i]);
  }
}

// ---- 2. frames around the receive buffer's size -----------------------------------------------

// ---- 3. a binary frame larger than the buffer is streamed -------------------------------------

// BEHAVIOR: NT4-RX-003
static void test_oversize_binary_frame_is_streamed_record_by_record(void) {
  const size_t segments[] = {1460, 7};
  for (size_t i = 0; i < 2; ++i) {
    struct tcp_pcb *pcb = open_session();
    size_t pos = 0;
    pos += record_frame(s_stream + pos, sizeof s_stream - pos, 0, 2857, 16);  // 4-byte header
    pos += record_frame(s_stream + pos, sizeof s_stream - pos, 2857, 5, 0);
    deliver_all(pcb, s_stream, pos, segments[i], 0);
    assert_open(pcb);
    TEST_ASSERT_EQUAL_UINT(2857 + 5, since_values());
    TEST_ASSERT_EQUAL_UINT(1, since_streamed());
    TEST_ASSERT_EQUAL_UINT(0, (unsigned long)log_count(SKIP_NEEDLE));
    assert_values_after(2857 + 5);
  }
}

// ---- 4. 64-bit lengths (B1) -------------------------------------------------------------------

// Streamed with a 10-byte header: the header must be consumed whole, or the records are misread.
// BEHAVIOR: NT4-RX-003
static void test_64bit_length_form_binary_frame_is_streamed(void) {
  struct tcp_pcb *pcb = open_session();
  size_t pos = 0;
  pos += record_frame(s_stream + pos, sizeof s_stream - pos, 0, 2857, 64);
  pos += record_frame(s_stream + pos, sizeof s_stream - pos, 2857, 5, 0);
  deliver_all(pcb, s_stream, pos, 1460, 0);
  assert_open(pcb);
  TEST_ASSERT_EQUAL_UINT(2857 + 5, since_values());
  TEST_ASSERT_EQUAL_UINT(1, since_streamed());
  assert_values_after(2857 + 5);
}

// The case B1 is for: 70,000 payload bytes cannot be written in the 16-bit form.
static void test_70000_byte_binary_frame_is_streamed_and_the_connection_stays_open(void) {
  const size_t segments[] = {1460, 64};
  const size_t nodes[] = {0, 13};
  for (size_t i = 0; i < 2; ++i) {
    struct tcp_pcb *pcb = open_session();
    size_t pos = 0;
    pos += record_frame(s_stream + pos, sizeof s_stream - pos, 0, 10000, 0);
    TEST_ASSERT_EQUAL_UINT(70010, pos);
    pos += record_frame(s_stream + pos, sizeof s_stream - pos, 10000, 4, 0);
    deliver_all(pcb, s_stream, pos, segments[i], nodes[i]);
    assert_open(pcb);
    TEST_ASSERT_EQUAL_UINT(10004, since_values());
    TEST_ASSERT_EQUAL_UINT(1, since_streamed());
    assert_values_after(10004);
    TEST_ASSERT_EQUAL_INT(0, log_count("closing"));
  }
}

// ---- 5. acknowledgement ----------------------------------------------------------------------

// ---- 6. a bad record costs only itself -------------------------------------------------------

// An int topic given a string, and a record for a topic nobody announced.
static size_t put_bad_records(uint8_t *out) {
  const uint8_t bad[] = {0x94, 0x01, 0x00, 0x02, 0xA1, 'x',  // topic 1 is an int; the value is text
                         0x94, 0x7E, 0x00, 0x02, 0x05};      // topic 126 was never announced
  memcpy(out, bad, sizeof bad);
  return sizeof bad;
}

// BEHAVIOR: NT4-RX-002
static void test_a_bad_record_in_a_small_frame_costs_only_itself(void) {
  struct tcp_pcb *pcb = open_session();
  size_t len = put_records(s_payload, 0, 3);
  len += put_bad_records(s_payload + len);
  len += put_records(s_payload + len, 3, 3);
  const size_t frame = peer_binary_frame(s_frame, sizeof s_frame, s_payload, len);
  deliver_all(pcb, s_frame, frame, 0, 0);
  assert_open(pcb);
  TEST_ASSERT_EQUAL_UINT(6, since_values());
  assert_values_after(6);
}

// BEHAVIOR: NT4-RX-002
static void test_a_bad_record_in_a_streamed_frame_costs_only_itself(void) {
  struct tcp_pcb *pcb = open_session();
  size_t len = put_records(s_payload, 0, 1500);
  len += put_bad_records(s_payload + len);
  len += put_records(s_payload + len, 1500, 1500);
  TEST_ASSERT_TRUE(len > RX_BUF);
  const size_t frame = peer_binary_frame(s_frame, sizeof s_frame, s_payload, len);
  deliver_all(pcb, s_frame, frame, 1460, 0);
  assert_open(pcb);
  TEST_ASSERT_EQUAL_UINT(3000, since_values());
  TEST_ASSERT_EQUAL_UINT(1, since_streamed());
  assert_values_after(3000);
}

// ---- 7. close frame --------------------------------------------------------------------------

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_segmentation_does_not_change_what_is_decoded);
  RUN_TEST(test_pbuf_chains_do_not_change_what_is_decoded);
  RUN_TEST(test_oversize_binary_frame_is_streamed_record_by_record);
  RUN_TEST(test_64bit_length_form_binary_frame_is_streamed);
  RUN_TEST(test_70000_byte_binary_frame_is_streamed_and_the_connection_stays_open);
  RUN_TEST(test_a_bad_record_in_a_small_frame_costs_only_itself);
  RUN_TEST(test_a_bad_record_in_a_streamed_frame_costs_only_itself);
  return UNITY_END();
}
