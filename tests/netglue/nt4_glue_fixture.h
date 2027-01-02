#pragma once

// Shared fixture for the tests that drive src/nt4/networktables_ws.c through the fake lwIP: the
// peer wire buffer, connect/upgrade helpers and the board-topic stub the glue links against. Each
// test executable includes it once and supplies its own setUp()/tearDown().

#include <stdint.h>
#include <string.h>

#include "canary_nt4/nt4_canary_publishers.h"
#include "canary_nt4/nt4_status_topics.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "debug_log.h"
#include "fake_tusb.h"
#include "lwip/tcp.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_handshake.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"
#include "nt4/nt4_transport_lifecycle.h"
#include "nt4_peer_script.h"
#include "unity.h"
#include "ws_session/ws_session.h"

#define SERVER_IP "10.0.0.2"
#define SERVER_PORT 5810
#define CLIENT_NAME "canarytest"

// networktables_ws.c asks pages/nt4_status_topics.cpp for the status topics' values; any small
// string will do.
size_t nt4_status_topic_value(nt4_status_topic_t topic, uint8_t *out, size_t cap,
                              uint8_t *nt4_type) {
  (void)topic;
  if (cap < 3) {
    return 0;
  }
  out[0] = 0xa2;  // msgpack fixstr of 2
  out[1] = 'o';
  out[2] = 'k';
  *nt4_type = 4;
  return 3;
}

// ---- fixture ----------------------------------------------------------------------------------

static uint8_t s_wire[65536];  // everything the client wrote since wire_reset()
static size_t s_wire_len;
static peer_client_frame_t s_frames[512];
static int s_frame_count;

static inline void fail_hook(const char *msg) {
  TEST_FAIL_MESSAGE(msg);
}

static inline void wire_reset(void) {
  s_wire_len = 0;
  s_frame_count = 0;
}

// Moves what the client has written on its newest pcb into s_wire (and frees that send buffer).
static inline void drain_wire(void) {
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  if (pcb == NULL) {
    return;
  }
  s_wire_len += fake_tcp_take_written(pcb, s_wire + s_wire_len, sizeof s_wire - s_wire_len);
  TEST_ASSERT_TRUE_MESSAGE(fake_tcp_written_len(pcb) == 0, "test wire buffer too small");
}

// Parses s_wire as client WebSocket frames (valid only once the upgrade request is out of it).
static inline void parse_wire(void) {
  drain_wire();
  s_frame_count = peer_parse_client_frames(s_wire, s_wire_len, s_frames, 512);
  TEST_ASSERT_TRUE_MESSAGE(s_frame_count >= 0,
                           "the client wrote something that is not whole frames");
}

static inline int count_text_frames_with(const char *needle) {
  int n = 0;
  for (int i = 0; i < s_frame_count; ++i) {
    if (s_frames[i].opcode == 0x1 && peer_contains(s_frames[i].payload, s_frames[i].len, needle)) {
      ++n;
    }
  }
  return n;
}

static inline int count_frames_with_opcode(uint8_t opcode) {
  int n = 0;
  for (int i = 0; i < s_frame_count; ++i) {
    n += s_frames[i].opcode == opcode;
  }
  return n;
}

static inline int first_text_frame_with(const char *needle) {
  for (int i = 0; i < s_frame_count; ++i) {
    if (s_frames[i].opcode == 0x1 && peer_contains(s_frames[i].payload, s_frames[i].len, needle)) {
      return i;
    }
  }
  return -1;
}

static inline void arm_client(void) {
#ifndef NT4_GLUE_WITHOUT_CANARY
  nt4_canary_publishers_init();
#endif
  nt4_start(SERVER_IP, SERVER_PORT, CLIENT_NAME);
}

// Moves the fake clock and polls the client, draining what it writes, in steps no longer than
// step_ms (a timer that compares against an interval must see time pass between polls).
static inline void advance_polling(uint32_t total_ms, uint32_t step_ms) {
  while (total_ms > 0) {
    const uint32_t step = total_ms < step_ms ? total_ms : step_ms;
    fake_clock_advance_ms(step);
    nt4_poll();
    drain_wire();
    total_ms -= step;
  }
}

static inline void assert_status(const char *expected) {
  TEST_ASSERT_EQUAL_STRING(expected, nt4_status());
}

// Arms the client, polls once so it creates its pcb and connects, and returns that pcb.
static inline struct tcp_pcb *begin_connect(void) {
  arm_client();
  nt4_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  assert_status("Connecting");
  return pcb;
}

// ... then accepts the connection: the client now waits for the upgrade response.
static inline struct tcp_pcb *connect_and_accept(void) {
  struct tcp_pcb *pcb = begin_connect();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  assert_status("Waiting HTTP");
  return pcb;
}

static inline void deliver_response(struct tcp_pcb *pcb, const uint8_t *bytes, size_t len,
                                    size_t segment) {
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, bytes, len, segment));
}

// A fully open connection with one permanent and one page subscription registered. Leaves the
// request out of s_wire and the post-upgrade traffic (subscribes, publishes, ping) in it.
static inline struct tcp_pcb *open_connection(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  drain_wire();
  wire_reset();
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  TEST_ASSERT_TRUE(len > 0);
  deliver_response(pcb, response, len, 0);
  assert_status("Connected");
  return pcb;
}

// The NT4 debug-log sink publishes log lines on the open connection. Cases about something else
// switch it off so a log line cannot add traffic or trip over a pcb that is going away.
static inline void silence_debug_sink(void) {
  debug_log_set_sink(NULL);
}

// Restarts the whole fake world and the client with a fresh clock, for loops that would otherwise
// use up the fake's 256 pcb slots. The client is closed first, so the fake sees no live pcb.
static inline void restart_clean(void) {
  arm_client();
  fake_lwip_reset();
  fake_tusb_reset();
  wire_reset();
  arm_client();
}

// The client's retry rule: nothing for NT4_TRANSPORT_RETRY_MS - 1 ms, then one new attempt.
static inline void assert_retries_after_delay(void) {
  assert_status("Retrying");
  const int attempts = fake_tcp_connect_attempts();
  advance_polling(NT4_TRANSPORT_RETRY_MS - 1, NT4_TRANSPORT_RETRY_MS);
  TEST_ASSERT_EQUAL_INT(attempts, fake_tcp_connect_attempts());
  assert_status("Retrying");
  advance_polling(1, 1);
  TEST_ASSERT_EQUAL_INT(attempts + 1, fake_tcp_connect_attempts());
  assert_status("Connecting");
}
