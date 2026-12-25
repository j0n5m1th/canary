// NT4 (NetworkTables 4) client transport: the lwIP raw-TCP glue, the connection/retry state
// machine, and this client's side of the WebSocket session (src/ws_session/: the receive path, the
// frame loop, ping/pong, close and the read timeout are the session's; this file supplies the
// receive buffer, the upgrade check and the text and binary handlers). Protocol logic that
// doesn't need a socket -- MessagePack decoding, the HTTP upgrade handshake, JSON control-message
// parsing, and the topic table -- lives in the platform-independent modules under src/nt4/ and
// is unit-tested on the host; see tests/.
#include "canary_nt4/nt4_status_topics.h"
#include "lwip_tcp_close.h"
#include "nt4/networktables_ws.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "pico/stdlib.h"
#include "tusb.h"

#include "lwip/err.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"

#include "compiler_attrs.h"
#include "debug_log.h"
#include "network/tcp_queue.h"
#include "nt4/nt4_announce.h"
#include "nt4/nt4_binary_frame.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_handshake.h"
#include "nt4/nt4_msgpack.h"
#include "nt4/nt4_publish.h"
#include "nt4/nt4_publishers.h"
#include "nt4/nt4_router.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"
#include "nt4/nt4_transport_lifecycle.h"
#include "ws_session/ws_frame.h"
#include "ws_session/ws_session.h"

// One record must fit (larger binary frames are decoded record by record, stream_binary_payload()):
// the largest is a page definition, PAGE_DEF_MAX_BYTES (8,000) plus record and WebSocket headers.
#define NT4_RX_BUF 8192
// The largest frame this client builds: a maximum subscribe payload plus the WebSocket header and mask.
#define NT4_TX_BUF (NT4_SUBSCRIBE_PAYLOAD_MAX + WS_CLIENT_FRAME_OVERHEAD_MAX)

// How often nt4_poll() mirrors nt4_diagnostics() onto the debug log while connected; slow enough
// for debug_log_linef()'s blocking write (docs/internals/gotchas.md).
#define NT4_DIAGNOSTICS_LOG_INTERVAL_MS 5000

// Clock-sync ping interval (nt4/nt4_clock_sync.h); the NT4.1 spec says "every few seconds". Our
// writes are event-driven, so this converges well before the first one.
#define NT4_CLOCK_SYNC_PING_INTERVAL_MS 3000

static nt4_state_t s_state = NT4_IDLE;
// TCP connection attempts begun since the last time a session was open (or since
// boot): what the "Connecting" splash shows as its attempt counter.
static uint32_t s_connect_attempts;
// The number of sessions opened since boot (nt4_session_id()).
static uint32_t s_session_count;
static struct tcp_pcb *s_pcb;
static ip4_addr_t s_server_addr;
static uint16_t s_server_port;
static char s_server_ip[16];
static char s_client_name[32];
static absolute_time_t s_retry_at;

static char s_rx[NT4_RX_BUF];
// The WebSocket session on s_rx: everything after the TCP connection opens (ws_session.h).
// Initialised by nt4_start(); idle (and so inert) until nt4_connected().
static ws_session_t s_ws;
static bool s_reported_send_mem;

// This client's sends the session keeps owed under ERR_MEM (ws_session_settle()): it calls
// ws_resend() for the kind, and what is owed ends with the connection.
enum { NT4_OWED_UPGRADE = 1, NT4_OWED_SUBSCRIBE = 2 };

static uint32_t s_announcements;
static nt4_binary_frame_stats_t s_binary_stats;
static char s_diagnostics[160];

// See NT4_DIAGNOSTICS_LOG_INTERVAL_MS.
static absolute_time_t s_diagnostics_log_at;

// See NT4_CLOCK_SYNC_PING_INTERVAL_MS.
static absolute_time_t s_clock_sync_ping_at;

static void schedule_retry(void);
static void close_pcb(void);
static void close_connection(const char *reason);
static err_t send_bytes(const void *data, size_t len);
static err_t send_ws_text(const char *payload);
static err_t flush_subscription_classes(void);
static err_t send_upgrade_request(void);
static bool send_clock_sync_ping(void);
static void nt4_debug_log(const char *message);
static void apply_clock_sync_pong(void);

bool nt4_is_connected(void) {
  return s_state == NT4_OPEN;
}

const char *nt4_server_ip(void) {
  return s_server_ip;
}

uint32_t nt4_connect_attempts(void) {
  return s_connect_attempts;
}

uint32_t nt4_session_id(void) {
  return s_state == NT4_OPEN ? s_session_count : 0;
}

nt4_state_t nt4_state(void) {
  return s_state;
}

const char *nt4_status(void) {
  switch (s_state) {
    case NT4_CONNECTING:
      return "Connecting";
    case NT4_WAIT_HTTP:
      return "Waiting HTTP";
    case NT4_OPEN:
      return "Connected";
    case NT4_RETRY:
      return "Retrying";
    case NT4_IDLE:
      return "Idle";
  }
  // No default: on the labels above -- -Werror=switch fails the build if
  // nt4_state_t gains an enumerator, so this line stays unreachable.
  return "Idle";
}

// Page-agnostic on purpose: K(nown topics) and S(ubscriptions) against their capacity mean the same
// whichever page is active.
const char *nt4_diagnostics(void) {
  snprintf(
      s_diagnostics, sizeof(s_diagnostics),
      "F%lu T%lu B%lu A%lu V%lu U%lu E%lu O%lu N%lu R%lu K%zu/%d X%lu S%zu/%d",
      (unsigned long)(s_ws.stats.text_frames + s_ws.stats.binary_frames),
      (unsigned long)s_ws.stats.text_frames, (unsigned long)s_ws.stats.binary_frames,
      (unsigned long)s_announcements, (unsigned long)s_binary_stats.values_applied,
      (unsigned long)s_binary_stats.unknown_topic_ids, (unsigned long)s_binary_stats.parser_errors,
      (unsigned long)s_binary_stats.oversize_values,
      (unsigned long)s_binary_stats.unsupported_values, (unsigned long)s_ws.stats.streamed_frames,
      nt4_topics_count(), NT4_MAX_TOPICS, (unsigned long)nt4_topics_dropped_announces(),
      nt4_subscriptions_count(), NT4_MAX_SUBSCRIPTIONS);
  return s_diagnostics;
}

static void reset_session(void) {
  s_pcb = NULL;
  ws_session_end(&s_ws);
  s_reported_send_mem = false;
  // Harmless either way (nt4_poll() only acts on this while s_state ==
  // NT4_OPEN, and ws_on_open() re-arms it fresh on the next successful
  // connect regardless), but cleared here too so a disconnect mid-window
  // doesn't leave a pending decision hanging across the gap.
  nt4_publishers_session_reset();
  // A clock-sync measurement (see nt4/nt4_clock_sync.h) is meaningless
  // once disconnected -- the server-relative offset it tracked was
  // specific to that connection's round trip, and a stale offset from
  // before this reset would silently keep being applied to every value
  // this client publishes on the next connection otherwise.
  nt4_clock_sync_reset();
  // The topic table and subscriptions are intentionally NOT cleared here:
  // getters keep returning the last-known value across a reconnect, and
  // the NT4 server re-announces + re-pushes current values on the fresh
  // subscribe anyway. Only the ids go: the new session may reuse them.
  nt4_topics_forget_ids();
}

static void schedule_retry(void) {
  reset_session();
  s_state = NT4_RETRY;
  s_retry_at = make_timeout_time_ms(NT4_TRANSPORT_RETRY_MS);
  debug_log_uart_printf("[NT4] retry in %d ms\n", NT4_TRANSPORT_RETRY_MS);
}

// Set when close_pcb() had to tcp_abort() the pcb. An lwIP callback that did so
// (directly or via close_connection()) must return ERR_ABRT, or tcp_input keeps
// using the freed pcb. Callbacks clear it on entry and return nt4_cb_result().
static bool s_pcb_aborted;

static err_t nt4_cb_result(void) {
  return lwip_tcp_callback_result(s_pcb_aborted);
}

static void close_pcb(void) {
  if (s_pcb == NULL) {
    return;
  }
  s_pcb_aborted = lwip_tcp_release(&s_pcb);
}

static void close_connection(const char *reason) {
  if (reason != NULL) {
    debug_log_uart_printf("[NT4] closing: %s\n", reason);
    // Also over the UDP debug log (see debug_log.h), so a disconnect's
    // cause is visible without a serial adapter.
    debug_log_linef("[NT4] closing: %s\n", reason);
  }
  close_pcb();
  schedule_retry();
}

static err_t send_bytes(const void *data, size_t len) {
  if (s_pcb == NULL || data == NULL || len == 0) {
    return ERR_VAL;
  }
  if (len > 0xffffu) {
    return ERR_VAL;
  }

  // The write, the flush and the classification of a failing tcp_output() live in
  // network/tcp_queue.h; only a tcp_write() error can come back from the queueing stage (a
  // transient output error is ERR_OK there), so the ERR_MEM below is always send-buffer
  // back-pressure: nothing was queued, and the session's owed-send retry (ws_session.h) is what the caller owes it.
  err_t err = tcp_queue_request(s_pcb, data, len);
  if (err == ERR_MEM && !s_reported_send_mem) {
    debug_log_uart_printf("[NT4] tcp_write ERR_MEM: len=%u sndbuf=%u sndqueue=%u state=%u\n",
                          (unsigned)len, (unsigned)tcp_sndbuf(s_pcb),
                          (unsigned)tcp_sndqueuelen(s_pcb), (unsigned)s_pcb->state);
    s_reported_send_mem = true;
  } else if (err != ERR_OK && err != ERR_MEM) {
    debug_log_uart_printf("[NT4] tcp send failed: %d\n", (int)err);
  }
  return err;
}

CANARY_NOINLINE static err_t send_ws_text(const char *payload) {
  const size_t len = strlen(payload);
  DEBUG_LOG_TRACE("[NT4] sending WS text frame: len=%zu payload=%s\n", len, payload);

  uint8_t frame[NT4_TX_BUF];
  const size_t frame_len = ws_build_text_frame(payload, len, frame, sizeof(frame));
  if (frame_len == 0) {
    debug_log_uart_printf("[NT4] WS text frame too large for TX buffer: len=%zu\n", len);
    // Deterministic (the payload doesn't fit in the buffer no matter how
    // many times this is retried) -- not the retryable TX-backpressure
    // case, so must never be mistaken for ERR_MEM by a caller.
    return ERR_VAL;
  }

  return send_bytes(frame, frame_len);
}

// --- this client's side of the WebSocket session (ws_session.h) ----------------------------------

static err_t ws_send(void *ctx, const void *data, size_t len) {
  (void)ctx;
  return send_bytes(data, len);
}

// What the session owes (NT4_OWED_*), rebuilt from the current state: the upgrade request, or the
// subscription set as it is now (so changes that arrived meanwhile coalesce into the one resend).
static err_t ws_resend(void *ctx, uint8_t kind) {
  (void)ctx;
  return kind == NT4_OWED_UPGRADE ? send_upgrade_request() : flush_subscription_classes();
}

static bool ws_accept_upgrade(void *ctx, const char *head) {
  (void)ctx;
  DEBUG_LOG_TRACE("[NT4] HTTP response:\n%s\n", head);
  const bool ok = nt4_validate_upgrade_response(head);
  debug_log_uart_printf("[NT4] WebSocket handshake validation: %s\n", ok ? "pass" : "fail");
  return ok;
}

// The upgrade was accepted: the connection is a WebSocket.
static void ws_on_open(void *ctx) {
  (void)ctx;
  s_state = NT4_OPEN;
  s_connect_attempts = 0;
  ++s_session_count;

  // A fresh connection holds none of the previous one's subscriptions: send both classes (the
  // permanent names and the page's, nt4/nt4_subscriptions.h). A flooded server can back up the TX path
  // before even this first subscribe: ERR_MEM leaves it owed, as for every later one.
  nt4_subscriptions_mark_all_dirty();
  if (!ws_session_settle(&s_ws, NT4_OWED_SUBSCRIBE, flush_subscription_classes(), time_us_32(),
                         "subscribe frame send failed")) {
    return;  // a fatal send failure closed the connection
  }
  // The board's own publishers (the debug log, its own active page, its status topics) and every
  // still-live dynamic one are declared by declare_publishers(): a declaration doesn't survive a
  // reconnect any more than a subscription does, but the pool itself (and each widget's own pubuid
  // handle) is untouched by one.
  nt4_publishers_session_opened();

  // Fire the first periodic diagnostics line promptly rather than waiting
  // a full NT4_DIAGNOSTICS_LOG_INTERVAL_MS after connecting.
  s_diagnostics_log_at = get_absolute_time();

  // Send the first clock-sync ping (see nt4/nt4_clock_sync.h) immediately
  // too, rather than waiting a full NT4_CLOCK_SYNC_PING_INTERVAL_MS --
  // the NT4.1 spec recommends synchronization happen promptly after
  // connecting, before it's actually needed by the first published value.
  send_clock_sync_ping();
  s_clock_sync_ping_at = make_timeout_time_ms(NT4_CLOCK_SYNC_PING_INTERVAL_MS);

  DEBUG_LOG_TRACE("[NT4] subscribed; waiting for frames\n");
}

// Parsed in place, straight out of s_rx -- no copy into a separate NUL-terminated stack buffer, and
// so no size cap smaller than s_rx itself. A large announce burst is exactly the case that needs
// this path to be cheap.
static void ws_on_text(void *ctx, const char *payload, size_t len) {
  (void)ctx;
  DEBUG_LOG_TRACE("[NT4] WS text frame len=%u\n", (unsigned)len);
  s_announcements += (uint32_t)nt4_announce_apply_text_len(payload, len);
}

static void ws_on_binary(void *ctx, const uint8_t *payload, size_t len) {
  (void)ctx;
  DEBUG_LOG_TRACE("[NT4] binary frame len=%u\n", (unsigned)len);
  (void)nt4_binary_frame_apply(payload, len, &s_binary_stats);
  apply_clock_sync_pong();
}

// A binary frame too big for s_rx, decoded record by record as it arrives (the session's opt-in
// streaming mode): ntcore batches every current value into one frame after a (re)subscribe, so one
// bad record must cost only itself. Applies the whole records at the front of data and returns how
// many bytes they took. Gives up on the rest of the frame if it is not msgpack, its last record is
// cut off by the frame's end, or one record is bigger than s_rx can hold (only an oversize value,
// O). See docs/internals/gotchas.md#one-bad-nt4-value-costs-only-itself.
static size_t ws_on_binary_stream(void *ctx, const uint8_t *data, size_t avail, size_t frame_left,
                                  bool buffer_full, bool *give_up) {
  (void)ctx;
  nt4_binary_frame_result_t result;
  const size_t used = nt4_binary_frame_apply_prefix(data, avail, &s_binary_stats, &result);
  apply_clock_sync_pong();
  if (used == frame_left) {
    return used;  // the frame is finished
  }
  const bool frame_complete = avail == frame_left;
  const bool too_big = used == 0 && buffer_full;
  if (result == NT4_BINARY_FRAME_MALFORMED ||
      (frame_complete && result != NT4_BINARY_FRAME_COMPLETE) || too_big) {
    *give_up = true;
    if (too_big) {
      ++s_binary_stats.oversize_values;
      // Tell whoever claimed the topic (a page definition over the limit), so it
      // can say why its value never arrived.
      size_t pos = 1;
      int64_t id = 0;
      const nt4_router_t *router = nt4_router_get();
      if (router != NULL && data[0] == 0x94 && nt4_msgpack_read_int(data, avail, &pos, &id) &&
          id >= 0 && id <= (int64_t)UINT32_MAX && router->owns((uint32_t)id)) {
        router->value_too_large((uint32_t)id);
      }
    } else if (result != NT4_BINARY_FRAME_MALFORMED) {
      ++s_binary_stats.parser_errors;
    }
  }
  return used;
}

static void ws_on_close(void *ctx, const char *reason) {
  (void)ctx;
  close_connection(reason);
}

static const ws_session_ops_t kWsOps = {
    .send = ws_send,
    .resend = ws_resend,
    .accept_upgrade = ws_accept_upgrade,
    .on_open = ws_on_open,
    .on_text = ws_on_text,
    .on_binary = ws_on_binary,
    .on_binary_stream = ws_on_binary_stream,
    .on_close = ws_on_close,
    .log_tag = "NT4",
};

// Sends each changed subscription class under its own subuid (an unsubscribe for an emptied one);
// only changed classes, as a re-send makes the server re-deliver every match. A failed send stays
// dirty for the retry. See docs/internals/gotchas.md#nt4-subscriptions-are-refcounted.
static err_t flush_subscription_classes(void) {
  for (int c = NT4_SUBSCRIPTION_PERMANENT; c <= NT4_SUBSCRIPTION_PAGE; ++c) {
    const nt4_subscription_class_t cls = (nt4_subscription_class_t)c;
    if (!nt4_subscriptions_dirty(cls)) {
      continue;
    }
    char payload[NT4_SUBSCRIBE_PAYLOAD_MAX];
    size_t len = nt4_subscriptions_build_payload(cls, payload, sizeof(payload));
    if (len == 0 && nt4_subscriptions_count_class(cls) == 0) {
      // The spec's single "subuid" integer; "subuids":[n] is not parsed by ntcore.
      len = nt4_unsubscribe_payload_build(nt4_subscriptions_subuid(cls), payload, sizeof(payload));
    }
    if (len == 0) {
      debug_log_uart_printf("[NT4] subscription frame exceeds buffer\n");
      return ERR_VAL;  // deterministic -- retrying won't shrink the payload
    }
    const err_t err = send_ws_text(payload);
    if (err != ERR_OK) {
      return err;
    }
    nt4_subscriptions_mark_clean(cls);
  }
  return ERR_OK;
}

// This client's own local clock, microseconds since boot -- the raw
// input to both current_timestamp_us() (below) and every clock-sync ping
// this client sends (see send_clock_sync_ping()). A tiny wrapper mainly
// so both call sites read as "get local time" rather than repeating the
// same two-call pico/time.h incantation.
static uint64_t local_time_us(void) {
  return to_us_since_boot(get_absolute_time());
}

// The server-time stamp for every value this client publishes: never 0, never a raw local clock.
// See docs/internals/gotchas.md#every-published-nt4-value-needs-a-clock-synced-timestamp.
static uint64_t current_timestamp_us(void) {
  return nt4_clock_sync_to_server_time(local_time_us());
}

// Sends the clock-sync ping [-1, 0, int, local time] (nt4/nt4_clock_sync.h), built by hand because
// it has no pubuid (id -1 is NT4's reserved sentinel). A no-op while not connected.
static bool send_clock_sync_ping(void) {
  if (s_state != NT4_OPEN) {
    return false;
  }

  const uint64_t ping_local_us = local_time_us();
  uint8_t msgpack_value[16];
  size_t pos = 0;
  msgpack_value[pos++] = 0x94;
  msgpack_value[pos++] = 0xFF;  // id = -1, encoded as a negative fixint.
  msgpack_value[pos++] = 0x00;  // timestamp = 0 -- always 0 for a ping (server fills its own in).
  msgpack_value[pos++] = 0x02;  // type = int
  pos += nt4_msgpack_write_uint(ping_local_us, msgpack_value + pos, sizeof(msgpack_value) - pos);

  uint8_t frame[sizeof(msgpack_value) + 16];
  const size_t frame_len = ws_build_binary_frame(msgpack_value, pos, frame, sizeof(frame));
  if (frame_len == 0) {
    return false;
  }
  if (send_bytes(frame, frame_len) != ERR_OK) {
    return false;
  }
  nt4_clock_sync_note_ping_sent(ping_local_us);
  return true;
}

// The debug_log_line() primary sink (see debug_log.h), registered in
// nt4_start(). A no-op while not connected -- the message was already
// printf'd/UDP-broadcast by debug_log_line() regardless, so nothing is
// lost, just not remotely visible on an NT4 topic until a connection
// exists to publish it over.
static void nt4_debug_log(const char *message) {
  nt4_publishers_debug_log(message);
}

static void apply_clock_sync_pong(void) {
  if (s_binary_stats.clock_sync_pong_seen) {
    nt4_clock_sync_on_pong(s_binary_stats.clock_sync_server_time_us,
                           s_binary_stats.clock_sync_echoed_local_time_us, local_time_us());
  }
}

static err_t nt4_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  (void)arg;
  s_pcb_aborted = false;

  if (p == NULL) {
    close_connection("remote closed");
    return nt4_cb_result();
  }

  if (err != ERR_OK) {
    pbuf_free(p);
    close_connection("recv error");
    return nt4_cb_result();
  }

  // The session buffers, acknowledges and drains what arrived; it may close the connection through
  // ws_on_close() on the way (and then s_pcb_aborted says whether lwIP must be told ERR_ABRT).
  ws_session_receive(&s_ws, pcb, p, time_us_32());
  pbuf_free(p);
  return nt4_cb_result();
}

static void nt4_err(void *arg, err_t err) {
  (void)arg;
  // lwIP has already freed the pcb. Forget it and leave NT4_OPEN first, or the debug sink the
  // log lines below feed would write to the freed pcb. Not close_connection(): no pcb to close.
  schedule_retry();
  debug_log_uart_printf("[NT4] tcp_err: %d\n", (int)err);
  debug_log_linef("[NT4] tcp_err: %d\n", (int)err);
}

// Builds and sends the WebSocket upgrade request: from nt4_connected(), and again by ws_resend() when
// the first write hit ERR_MEM (even a connection's first write can, under a flood).
static err_t send_upgrade_request(void) {
  char req[512];
  const size_t req_len =
      nt4_build_upgrade_request(s_client_name, s_server_ip, s_server_port, req, sizeof(req));
  if (req_len == 0) {
    return ERR_VAL;  // too large for the buffer: deterministic, not retryable
  }
  DEBUG_LOG_TRACE("[NT4] websocket upgrade request:\n%s\n", req);
  return send_bytes(req, req_len);
}

static err_t nt4_connected(void *arg, struct tcp_pcb *pcb, err_t err) {
  (void)arg;
  s_pcb_aborted = false;
  if (err != ERR_OK) {
    debug_log_uart_printf("[NT4] connect callback error: %d\n", (int)err);
    close_connection("connect failed");
    return nt4_cb_result();
  }

  s_pcb = pcb;
  s_state = NT4_WAIT_HTTP;
  ws_session_begin(&s_ws, time_us_32());  // the upgrade deadline counts from here
  debug_log_uart_printf("[NT4] TCP connected to %s:%u\n", s_server_ip, s_server_port);

  (void)ws_session_settle(&s_ws, NT4_OWED_UPGRADE, send_upgrade_request(), time_us_32(),
                          "failed to send upgrade request");
  return nt4_cb_result();
}

static bool begin_connect(void) {
  if (!tud_ready()) {
    return false;
  }

  struct tcp_pcb *pcb = tcp_new();
  if (pcb == NULL) {
    debug_log_uart_printf("[NT4] tcp_new failed\n");
    return false;
  }

  // If the pcb pool is ever full, lwIP drops a lower-priority connection before this one.
  tcp_setprio(pcb, TCP_PRIO_MAX);
  tcp_arg(pcb, NULL);
  tcp_err(pcb, nt4_err);
  tcp_recv(pcb, nt4_recv);

  s_pcb = pcb;
  s_state = NT4_CONNECTING;
  ++s_connect_attempts;

  debug_log_uart_printf("[NT4] attempting connection to %s:%u client=%s\n", s_server_ip,
                        s_server_port, s_client_name);
  err_t err = tcp_connect(pcb, (const ip_addr_t *)&s_server_addr, s_server_port, nt4_connected);
  if (err != ERR_OK) {
    debug_log_uart_printf("[NT4] tcp_connect failed: %d\n", (int)err);
    tcp_abort(pcb);
    s_pcb = NULL;
    s_state = nt4_transport_connect_attempt_failed();
    return false;
  }
  return true;
}

void nt4_start(const char *server_ip, uint16_t port, const char *client_name) {
  if (server_ip == NULL || ip4addr_aton(server_ip, &s_server_addr) != 1) {
    debug_log_uart_printf("[NT4] invalid server_ip\n");
    s_state = NT4_IDLE;
    return;
  }

  close_pcb();

  strncpy(s_server_ip, server_ip, sizeof(s_server_ip) - 1);
  s_server_ip[sizeof(s_server_ip) - 1] = '\0';
  s_server_port = port;
  strncpy(s_client_name, client_name ? client_name : "canary", sizeof(s_client_name) - 1);
  s_client_name[sizeof(s_client_name) - 1] = '\0';

  // The frame counters (diagnostics F/T/B/R) outlive a re-arm, as they always have.
  const ws_session_stats_t kept_stats = s_ws.stats;
  ws_session_init(&s_ws, &kWsOps, NULL, s_rx, sizeof s_rx);
  s_ws.stats = kept_stats;
  reset_session();
  s_state = NT4_RETRY;
  s_retry_at = get_absolute_time();
  if (!CANARY_RELEASE) {
    debug_log_set_sink(nt4_debug_log);
  }
  debug_log_uart_printf("[NT4] client armed for %s:%u name=%s\n", s_server_ip, s_server_port,
                        s_client_name);
}

// See nt4_subscribe_defer_begin()/nt4_subscribe_defer_end() in the header.
static int s_subscribe_defer_depth;
static bool s_subscribe_dirty;

// The one place that puts the subscription set on the wire; called per change unless deferred
// (nt4_subscribe_defer_end() then calls it once). ERR_MEM (TX buffer full under a flooded server) leaves
// it owed to the session: the set is already tracked in nt4/nt4_subscriptions.c, a retry re-sends the
// current set (calls that arrived meanwhile coalesce), and a reconnect would only recreate the
// pressure. Any other error closes the connection.
static void flush_subscriptions(void) {
  (void)ws_session_settle(&s_ws, NT4_OWED_SUBSCRIBE, flush_subscription_classes(), time_us_32(),
                          "subscribe flush failed");
}

// After a change to the set: sends it now, at the end of a deferred batch, or
// (while not connected) on the next connection, which sends everything anyway.
static void subscriptions_changed(void) {
  if (s_state != NT4_OPEN || (!nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PERMANENT) &&
                              !nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PAGE))) {
    return;
  }
  if (s_subscribe_defer_depth > 0) {
    s_subscribe_dirty = true;
    return;
  }
  flush_subscriptions();
}

static bool subscribe(const char *topic, bool permanent) {
  if (!(permanent ? nt4_subscriptions_add_permanent(topic) : nt4_subscriptions_add(topic))) {
    debug_log_uart_printf("[NT4] subscription rejected (invalid, too long, or list full): %s\n",
                          topic != NULL ? topic : "(null)");
    return false;
  }
  // Another holder's name gains only a reference: nothing dirty, nothing sent
  // (see nt4_subscriptions_add()'s refcounting).
  subscriptions_changed();
  return true;
}

bool nt4_subscribe(const char *topic) {
  return subscribe(topic, false);
}

bool nt4_subscribe_permanent(const char *topic) {
  return subscribe(topic, true);
}

void nt4_unsubscribe(const char *topic) {
  if (nt4_subscriptions_remove(topic)) {
    subscriptions_changed();
  }
}

void nt4_subscribe_defer_begin(void) {
  ++s_subscribe_defer_depth;
}

void nt4_subscribe_defer_end(void) {
  if (s_subscribe_defer_depth == 0) {
    return;  // Mismatched begin/end -- ignore rather than underflow.
  }
  if (--s_subscribe_defer_depth == 0 && s_subscribe_dirty) {
    s_subscribe_dirty = false;
    flush_subscriptions();
  }
}

bool nt4_get_bool(const char *name, bool *value) {
  return nt4_topics_get_bool(name, value);
}

bool nt4_get_double(const char *name, double *value) {
  return nt4_topics_get_double(name, value);
}

bool nt4_get_int(const char *name, int64_t *value) {
  return nt4_topics_get_int(name, value);
}

bool nt4_get_string(const char *name, char *out, size_t out_size) {
  return nt4_topics_get_string(name, out, out_size);
}

bool nt4_get_bool_ref(nt4_topic_ref_t *ref, const char *name, bool *value) {
  return nt4_topics_get_bool_ref(ref, name, value);
}

bool nt4_get_double_ref(nt4_topic_ref_t *ref, const char *name, double *value) {
  return nt4_topics_get_double_ref(ref, name, value);
}

bool nt4_get_int_ref(nt4_topic_ref_t *ref, const char *name, int64_t *value) {
  return nt4_topics_get_int_ref(ref, name, value);
}

bool nt4_get_string_ref(nt4_topic_ref_t *ref, const char *name, char *out, size_t out_size) {
  return nt4_topics_get_string_ref(ref, name, out, out_size);
}

bool nt4_get_raw_ref(nt4_topic_ref_t *ref, const char *name, uint8_t *out, size_t out_size,
                     size_t *out_len) {
  return nt4_topics_get_raw_ref(ref, name, out, out_size, out_len);
}

uint32_t nt4_value_generation_ref(nt4_topic_ref_t *ref, const char *name) {
  return nt4_topics_generation_ref(ref, name);
}

bool nt4_get_string_array_count_ref(nt4_topic_ref_t *ref, const char *name, size_t *out_count) {
  return nt4_topics_get_string_array_count_ref(ref, name, out_count);
}

bool nt4_get_string_array_element_ref(nt4_topic_ref_t *ref, const char *name, size_t index,
                                      char *out, size_t out_size) {
  return nt4_topics_get_string_array_element_ref(ref, name, index, out, out_size);
}

bool nt4_get_raw(const char *name, uint8_t *out, size_t out_size, size_t *out_len) {
  return nt4_topics_get_raw(name, out, out_size, out_len);
}

bool nt4_has_value(const char *name) {
  return nt4_topics_has_value(name);
}

bool nt4_get_updated_ms(const char *name, uint32_t *out_updated_ms) {
  return nt4_topics_get_updated_ms(name, out_updated_ms);
}

void nt4_forget_unannounced(const char *name) {
  nt4_topics_drop_unannounced(name);
}

bool nt4_get_source_timestamp_us(const char *name, uint64_t *out_us) {
  return nt4_topics_get_source_timestamp_us(name, out_us);
}

size_t nt4_topic_count(void) {
  return nt4_topics_count();
}

uint32_t nt4_revision(void) {
  return nt4_topics_revision();
}

const char *nt4_name_at(size_t index) {
  return nt4_topics_name_at(index);
}

bool nt4_get_announced_type(const char *name, char *out, size_t out_size) {
  return nt4_topics_get_announced_type(name, out, out_size);
}

bool nt4_get_string_array_count(const char *name, size_t *out_count) {
  return nt4_topics_get_string_array_count(name, out_count);
}

bool nt4_get_string_array_element(const char *name, size_t index, char *out, size_t out_size) {
  return nt4_topics_get_string_array_element(name, index, out, out_size);
}

void nt4_poll(void) {
  // One clock read for this whole call's steady-state checks (active-page init, diagnostics and
  // clock-sync timers) rather than one each: nt4_poll() runs every main-loop iteration, and each separate
  // get_absolute_time() + 64-bit diff was measurable there (see
  // CANARY_LOOP_PROFILE in diagnostics/loop_profile.h). Microsecond-level staleness
  // within one call is irrelevant to all of them.
  const absolute_time_t now = get_absolute_time();
  // The session's upgrade and read timeouts and what it owes (the pong, the upgrade request, the
  // subscribe); a timeout closes the connection through ws_on_close(), like every other disconnect
  // trigger in this file.
  ws_session_poll(&s_ws, time_us_32());
  if (s_state == NT4_OPEN) {
    if (g_nt4_publishers_busy) {
      nt4_publishers_poll();
    }

    if (absolute_time_diff_us(now, s_diagnostics_log_at) <= 0) {
      debug_log_linef("[NT4] %s", nt4_diagnostics());
      s_diagnostics_log_at = make_timeout_time_ms(NT4_DIAGNOSTICS_LOG_INTERVAL_MS);
    }

    if (absolute_time_diff_us(now, s_clock_sync_ping_at) <= 0) {
      send_clock_sync_ping();
      s_clock_sync_ping_at = make_timeout_time_ms(NT4_CLOCK_SYNC_PING_INTERVAL_MS);
    }
  }
  if (s_state != NT4_RETRY) {
    return;
  }
  if (!nt4_transport_retry_due(absolute_time_diff_us(now, s_retry_at))) {
    return;
  }
  if (!begin_connect()) {
    s_retry_at = make_timeout_time_ms(NT4_TRANSPORT_RETRY_MS);
  }
}

// --- what the publishers (nt4_publishers.c) use of the transport -----------------------------------

bool nt4_transport_open(void) {
  return s_state == NT4_OPEN;
}

err_t nt4_transport_send_bytes(const void *data, size_t len) {
  return send_bytes(data, len);
}

err_t nt4_transport_send_ws_text(const char *payload) {
  return send_ws_text(payload);
}

uint64_t nt4_transport_timestamp_us(void) {
  return current_timestamp_us();
}
