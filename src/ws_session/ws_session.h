#pragma once

// The WebSocket session (CONTEXT.md, ADR 0017): everything a WebSocket client does on a TCP
// connection after it is open, shared by the Robot program's NT4 connection (src/nt4/
// networktables_ws.c) and the Hub's (src/systemcore_diag/systemcore_diag_client.cpp). One instance
// per connection. The TCP open sequence (ADR 0002) stays with each client.
//
// The session owns the receive path in both phases: it copies the pbuf chain into the client's
// buffer and acknowledges it (tcp_recved), waits for the end of the HTTP upgrade response and hands
// it to the client to accept, then drains frames: it answers a ping with a pong that is queued and
// retried when the send buffer is full, honours and logs a close frame, skips a frame that can
// never fit the buffer (or, in the opt-in streaming mode, decodes an oversized binary frame record
// by record), and drops a connection that has gone silent. The client supplies the buffer, a send
// function (the one place bytes leave: the real one wraps tcp_queue_request(), a test's is a fake),
// the upgrade check and the text and binary handlers.
//
// The owed-send rule: a send the TCP send buffer refuses (ERR_MEM, nothing was queued) is not a
// failure, it is owed, and a connection under TX pressure is kept, not hung up and reconnected into the
// same pressure. Only a hard error ends it. The client reports each send's outcome through
// ws_session_settle() under a kind of its own (a bit, e.g. "the subscribe", "the upgrade request"); the
// session does not copy the payload, it calls ops->resend() for the kind once WS_SESSION_SEND_RETRY_MS
// have passed (from ws_session_poll()), and the client rebuilds what it still wants sent. A kind is
// either owed or not, so what is retried is the client's current wish, never a stale frame. The pong
// is the session's own owed send (its payload is at most 125 bytes, kept here). What is owed is
// forgotten when the connection ends.
//
// Ownership of a closing connection: when the session decides to end the connection (a protocol
// violation, a close frame, a timeout) it moves to idle and calls ops->on_close(); the client
// releases its pcb there and schedules its retry. A client that closes for its own reasons (remote
// FIN, tcp_err, a failed send) calls ws_session_end(). Either way no handler is called afterwards.
//
// Pure C, no globals: host-tested in tests/netglue/test_ws_session.c against a scripted peer.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lwip/err.h"

#ifdef __cplusplus
extern "C" {
#endif

struct pbuf;
struct tcp_pcb;

// No bytes at all for this long on an open session: a half-open connection (peer gone, no FIN or RST
// ever delivered, lwIP stuck ESTABLISHED). Both servers ping about every 30 s, so three missed pings.
#define WS_SESSION_READ_TIMEOUT_MS 90000
// A server that accepts the TCP connection and never answers the upgrade request, measured from the
// last byte received (or from ws_session_begin()).
#define WS_SESSION_UPGRADE_TIMEOUT_MS 10000
// An owed send (a pong, or a client's kind) is offered again this long after the refused attempt.
#define WS_SESSION_SEND_RETRY_MS 50
// The most a control frame may carry (RFC 6455 5.5).
#define WS_CONTROL_PAYLOAD_MAX 125

typedef struct {
  // Sends bytes to the peer: ERR_OK queued, ERR_MEM the send buffer is full (nothing was queued:
  // the session retries a pong), anything else is a failed send and the session closes.
  err_t (*send)(void *ctx, const void *data, size_t len);

  // Required: sends again what `kind` (the single bit
  // the client gave ws_session_settle()) stands for, rebuilt from the client's current state, and returns
  // the send's err_t. ERR_OK settles the kind, ERR_MEM keeps it owed, anything else closes. The
  // callback must not close the connection itself: return the error.
  err_t (*resend)(void *ctx, uint8_t kind);

  // The complete HTTP response head (through the blank line, NUL-terminated): true to accept the
  // upgrade. False closes the connection.
  bool (*accept_upgrade)(void *ctx, const char *response_head);

  // The upgrade was accepted and the head consumed; the connection is now a WebSocket. The client
  // typically subscribes here. Optional.
  void (*on_open)(void *ctx);

  // One whole text or binary message. The payload is unmasked and valid only during the call (it is
  // in the receive buffer).
  void (*on_text)(void *ctx, const char *payload, size_t len);
  void (*on_binary)(void *ctx, const uint8_t *payload, size_t len);

  // Optional: opts in to streaming. A binary frame too big for the buffer is then handed over as it
  // arrives instead of being skipped: data[0, avail) is the next part of its payload (the buffer
  // starts at a record boundary), frame_left the payload bytes not yet consumed (so avail ==
  // frame_left means the frame ends in the buffer), buffer_full that avail fills the buffer. Return
  // how many bytes of data were used (whole records); the rest stays at the front for the next call.
  // Set *give_up to drop what is left of the frame (a bad record, or one bigger than the buffer).
  size_t (*on_binary_stream)(void *ctx, const uint8_t *data, size_t avail, size_t frame_left,
                             bool buffer_full, bool *give_up);

  // The session ended the connection (it is already idle): release the pcb and schedule the retry.
  // `reason` is a short message for the client's own log line; the session itself logs only what it
  // learned from the peer (a close frame's code, a skipped or fragmented frame).
  void (*on_close)(void *ctx, const char *reason);

  // The bracketed prefix of the session's own log lines, e.g. "NT4" for "[NT4] ...".
  const char *log_tag;
} ws_session_ops_t;

// Counted since ws_session_init(): not reset by a new connection.
typedef struct {
  uint32_t text_frames;
  uint32_t binary_frames;    // including the streamed ones
  uint32_t streamed_frames;  // oversized binary frames decoded record by record
} ws_session_stats_t;

typedef enum {
  WS_PHASE_IDLE,     // no connection
  WS_PHASE_UPGRADE,  // connected, waiting for the HTTP upgrade response
  WS_PHASE_OPEN,     // upgraded: frames
} ws_phase_t;

typedef struct {
  const ws_session_ops_t *ops;
  void *ctx;
  char *buf;  // the client's receive buffer; one byte stays spare so the head can be NUL-terminated
  size_t buf_size;

  ws_phase_t phase;
  size_t len;          // bytes in buf
  size_t skip;         // bytes still to discard of a frame that will never fit
  size_t stream_left;  // payload bytes not yet used of the binary frame being streamed; while
                       // non-zero buf starts with that payload, not with a frame header
  uint32_t last_rx_us;
  uint32_t skipped_frames;  // this connection's, for the log-once rule
  bool reported_fragmented;

  // A pong that hit a full send buffer. A zero-length ping's pong is pending too, hence the flag.
  bool pong_queued;
  uint8_t pong_len;
  uint8_t pong[WS_CONTROL_PAYLOAD_MAX];
  uint32_t pong_retry_at_us;

  // The client's kinds still owed (ws_session_settle()), the earliest the next try is due.
  uint8_t owed;
  uint32_t owed_retry_at_us;

  ws_session_stats_t stats;
} ws_session_t;

// Binds the session to its client: the ops (which must outlive it), an opaque ctx passed to every
// op, and the receive buffer. Idle, counters zero.
void ws_session_init(ws_session_t *s, const ws_session_ops_t *ops, void *ctx, char *buf,
                     size_t buf_size);

// The TCP connection is open: starts the upgrade phase. Call before sending the upgrade request.
// now_us is the clock the timeouts count from: time_us_32(), any monotonic microsecond clock that
// wraps at 2^32 (the signed difference is right for intervals under 35 minutes, and every
// timeout here is minutes at most). Not the 64-bit time: this runs once per main-loop pass.
void ws_session_begin(ws_session_t *s, uint32_t now_us);

// The connection is gone (the client closed it, or lwIP reported it): back to idle, buffers and
// everything owed (a queued pong included) dropped.
void ws_session_end(ws_session_t *s);

// Bytes arrived (the client's tcp_recv callback, p != NULL and no error): acknowledges them all
// with tcp_recved(), then buffers, upgrades and drains. Does not free p. A handler or the session
// may end the connection meanwhile (check ws_session_phase() or the client's own state after).
void ws_session_receive(ws_session_t *s, struct tcp_pcb *pcb, struct pbuf *p, uint32_t now_us);

// A client's send of `kind` (a single bit) ended with `err`: ERR_OK settles the kind, ERR_MEM leaves it
// owed (due WS_SESSION_SEND_RETRY_MS from now_us) and anything else is a hard error: the session ends the
// connection, as for any failed send (ops->on_close(reason)). Returns false when it did, so the caller
// stops using the connection; true otherwise (sent, or owed).
bool ws_session_settle(ws_session_t *s, uint8_t kind, err_t err, uint32_t now_us,
                       const char *reason);

// Once per main-loop pass: the upgrade and read timeouts, and the retry of what is owed (the queued pong
// and the client's kinds, which are retried in the upgrade phase too).
void ws_session_poll(ws_session_t *s, uint32_t now_us);

// The cold half of the owed-send rule, in ws_session_owed.c (flash): ws_session_settle()'s non-ERR_OK
// branch and ws_session_poll()'s retry of what is owed. Not for clients.
bool ws_session_settle_refused(ws_session_t *s, uint8_t kind, err_t err, uint32_t now_us,
                               const char *reason);
void ws_session_flush_owed(ws_session_t *s, uint32_t now_us);

static inline ws_phase_t ws_session_phase(const ws_session_t *s) {
  return s->phase;
}

#ifdef __cplusplus
}
#endif
