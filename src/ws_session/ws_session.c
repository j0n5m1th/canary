// The WebSocket session; see ws_session.h for the contract.
#include "ws_session/ws_session.h"

#include <string.h>

#include "debug_log.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "ws_session/ws_frame.h"

static void drain_frames(ws_session_t *s);

static bool is_idle(const ws_session_t *s) {
  return s->phase == WS_PHASE_IDLE;
}

static int32_t since_us(uint32_t now_us, uint32_t then_us) {
  return (int32_t)(now_us - then_us);
}

static void consume(ws_session_t *s, size_t n) {
  if (n == 0) {
    return;
  }
  if (n >= s->len) {
    s->len = 0;
    return;
  }
  memmove(s->buf, s->buf + n, s->len - n);
  s->len -= n;
}

// Ends the connection on the session's initiative: idle first, so nothing is called afterwards,
// then the client releases its pcb.
static void fail(ws_session_t *s, const char *reason) {
  ws_session_end(s);
  s->ops->on_close(s->ctx, reason);
}

void ws_session_init(ws_session_t *s, const ws_session_ops_t *ops, void *ctx, char *buf,
                     size_t buf_size) {
  memset(s, 0, sizeof *s);
  s->ops = ops;
  s->ctx = ctx;
  s->buf = buf;
  s->buf_size = buf_size;
}

void ws_session_end(ws_session_t *s) {
  s->phase = WS_PHASE_IDLE;
  s->len = 0;
  s->skip = 0;
  s->stream_left = 0;
  s->pong_queued = false;
  s->owed = 0;
}

void ws_session_begin(ws_session_t *s, uint32_t now_us) {
  ws_session_end(s);
  s->phase = WS_PHASE_UPGRADE;
  s->last_rx_us = now_us;
  s->skipped_frames = 0;
  s->reported_fragmented = false;
}

// --- the HTTP upgrade -------------------------------------------------------------------------

static void advance_upgrade(ws_session_t *s) {
  const size_t term = ws_find_header_terminator(s->buf, s->len);
  if (term == (size_t)-1) {
    if (s->len + 1 >= s->buf_size) {
      fail(s, "HTTP response overflow");
    }
    return;
  }

  // NUL after the blank line, not over it, so the last header keeps its CRLF (a cut at the first CR
  // made an accept value in the last header unreadable). term + 4 <= len <= buf_size - 1.
  const size_t head_len = term + 4;
  const char saved = s->buf[head_len];
  s->buf[head_len] = '\0';
  const bool accepted = s->ops->accept_upgrade(s->ctx, s->buf);
  s->buf[head_len] = saved;
  if (!accepted) {
    fail(s, "websocket handshake validation failed");
    return;
  }

  consume(s, head_len);
  s->phase = WS_PHASE_OPEN;
  // The only send of the upgrade phase is the upgrade request itself: once the server has answered,
  // nothing owed from that phase may go out on the open WebSocket.
  s->owed = 0;
  if (s->ops->on_open != NULL) {
    s->ops->on_open(s->ctx);
  }
}

// --- pong -------------------------------------------------------------------------------------

static err_t send_pong(ws_session_t *s, const uint8_t *payload, size_t len) {
  uint8_t frame[WS_CLIENT_FRAME_OVERHEAD_MAX + WS_CONTROL_PAYLOAD_MAX];
  const size_t frame_len = ws_build_pong_frame(payload, len, frame, sizeof frame);
  return frame_len == 0 ? ERR_VAL : s->ops->send(s->ctx, frame, frame_len);
}

// Answered inline, not deferred to the poll: a deferred one would wait behind the whole batch the
// server sent. See docs/internals/gotchas.md#one-bad-nt4-value-costs-only-itself.
static void answer_ping(ws_session_t *s, const uint8_t *payload, size_t len) {
  if (len > WS_CONTROL_PAYLOAD_MAX) {
    // RFC 6455 5.5: a ping may not carry more, so the server broke protocol.
    fail(s, "ping payload over 125 bytes (protocol violation)");
    return;
  }
  const err_t err = send_pong(s, payload, len);
  if (err == ERR_OK) {
    s->pong_queued = false;  // supersedes an older queued pong: only the latest has any value
  } else if (err == ERR_MEM) {
    memcpy(s->pong, payload, len);
    s->pong_len = (uint8_t)len;
    s->pong_queued = true;
    s->pong_retry_at_us = s->last_rx_us;  // due at the next poll
  } else {
    fail(s, "pong frame send failed");
  }
}

static void flush_queued_pong(ws_session_t *s, uint32_t now_us) {
  if (!s->pong_queued || since_us(now_us, s->pong_retry_at_us) < 0) {
    return;
  }
  const err_t err = send_pong(s, s->pong, s->pong_len);
  if (err == ERR_OK) {
    s->pong_queued = false;
  } else if (err == ERR_MEM) {
    s->pong_retry_at_us = now_us + WS_SESSION_SEND_RETRY_MS * 1000u;
  } else {
    fail(s, "queued pong send failed");
  }
}

// --- owed sends -------------------------------------------------------------------------------

// Only the ERR_OK fast path is resident; a refusal or failure, and the retry loop, are in the flash
// file ws_session_owed.c.
bool ws_session_settle(ws_session_t *s, uint8_t kind, err_t err, uint32_t now_us,
                       const char *reason) {
  if (err == ERR_OK) {
    s->owed &= (uint8_t)~kind;
    return true;
  }
  return ws_session_settle_refused(s, kind, err, now_us, reason);
}

// --- close frame ------------------------------------------------------------------------------

// Cold: once per connection, when the peer says why it is leaving. On the primary channel because a
// close's cause must reach a UDP capture, not only a serial one.
static void log_close_frame(const ws_session_t *s, const uint8_t *payload, size_t len) {
  if (len >= 2) {
    debug_log_linef("[%s] close code=%u reason=%.*s\n", s->ops->log_tag,
                    (unsigned)(((uint16_t)payload[0] << 8) | payload[1]), (int)(len - 2),
                    (const char *)payload + 2);
  } else {
    debug_log_linef("[%s] close frame, no code or reason (len=%u)\n", s->ops->log_tag,
                    (unsigned)len);
  }
}

// --- streaming an oversized binary frame ------------------------------------------------------

// Throws away what is left of the binary frame being streamed: the part already in buf now, the
// rest as it arrives (skip).
static void drop_streamed_frame(ws_session_t *s) {
  if (s->stream_left <= s->len) {
    consume(s, s->stream_left);
  } else {
    s->skip = s->stream_left - s->len;
    s->len = 0;
  }
  s->stream_left = 0;
}

// Hands the whole records of the streamed frame now at the front of buf to the client and consumes
// them, keeping a cut-off last record for when more bytes arrive. Returns true once the frame is
// finished (the next frame starts at buf[0]), false to wait for more bytes.
static bool stream_binary_payload(ws_session_t *s) {
  const size_t avail = s->len < s->stream_left ? s->len : s->stream_left;
  bool give_up = false;
  const size_t used = s->ops->on_binary_stream(s->ctx, (const uint8_t *)s->buf, avail,
                                               s->stream_left, avail >= s->buf_size - 1, &give_up);
  consume(s, used);
  s->stream_left -= used;
  if (s->stream_left == 0) {
    return true;
  }
  if (give_up) {
    debug_log_trace_linef("[%s] dropping the rest of a streamed binary frame (%u bytes)",
                          s->ops->log_tag, (unsigned)s->stream_left);
    drop_streamed_frame(s);
    return s->skip == 0;
  }
  return false;
}

// Recovery for the frame at the front of a full buffer that drain_frames() could not empty, given
// the sizes ws_peek_frame_len() just read. With streaming on, an unmasked, unfragmented binary frame
// (the shape servers send) is never skipped: its header is consumed and the payload handed over as
// it arrives, so only one record has to fit in the buffer, not the whole frame (ntcore batches every
// current value into one frame after a (re)subscribe, so this is a real case). Anything else is
// skipped past: the buffer is emptied and `skip` counts the rest of the frame off as it arrives,
// losing that one frame but keeping the connection up (closing would only reconnect into the same
// frame).
static void handle_oversized_front_frame(ws_session_t *s, size_t frame_len, size_t header_len) {
  const uint8_t b0 = (uint8_t)s->buf[0];
  const uint8_t b1 = (uint8_t)s->buf[1];
  if (s->ops->on_binary_stream != NULL && b0 == (0x80 | WS_OP_BINARY) && (b1 & 0x80) == 0) {
    ++s->stats.binary_frames;
    ++s->stats.streamed_frames;
    s->stream_left = frame_len - header_len;
    consume(s, header_len);
    drain_frames(s);
    return;
  }
  // Visible once per connection, then trace-only: a server doing this does it constantly, and the
  // primary channel blocks ~5 ms per line (measured: logging every skip dragged the main loop down
  // to ~1.1k iters/s).
  ++s->skipped_frames;
  if (s->skipped_frames == 1) {
    debug_log_linef(
        "[%s] skipping a %u-byte WebSocket frame (opcode 0x%02x): larger than the %u-byte "
        "receive buffer\n",
        s->ops->log_tag, (unsigned)frame_len, (unsigned)(b0 & 0x0F), (unsigned)s->buf_size);
  } else {
    debug_log_trace_linef("[%s] skipped oversized frame #%lu (%u bytes)", s->ops->log_tag,
                          (unsigned long)s->skipped_frames, (unsigned)frame_len);
  }
  s->skip = frame_len - s->len;
  s->len = 0;
}

// --- the frame loop ---------------------------------------------------------------------------

static void drain_frames(ws_session_t *s) {
  for (;;) {
    if (s->stream_left > 0 && !stream_binary_payload(s)) {
      return;
    }
    ws_frame_header_t header;
    const ws_parse_result_t result = ws_parse_header((const uint8_t *)s->buf, s->len, &header);
    if (result == WS_PARSE_INCOMPLETE) {
      return;
    }
    if (result == WS_PARSE_INVALID) {
      fail(s, "invalid WS frame length");
      return;
    }

    // Fragmented messages (RFC 6455 5.4) aren't reassembled: NT4 servers send each message as one
    // frame (ntcore's are all well under the buffer -- measured at ~1.5 KB max with 400 topics
    // updating). If one ever is fragmented, the first fragment is still handed over (whole announce
    // objects in it apply; a cut-off last one is ignored) and continuations are dropped -- say so
    // once, rather than only at trace level.
    if ((!header.fin || header.opcode == WS_OP_CONTINUATION) && !s->reported_fragmented) {
      s->reported_fragmented = true;
      debug_log_linef(
          "[%s] fragmented WebSocket message (opcode 0x%02x): not reassembled, "
          "continuations dropped\n",
          s->ops->log_tag, (unsigned)header.opcode);
    }

    uint8_t *payload = (uint8_t *)s->buf + header.payload_offset;
    if (header.masked) {
      ws_unmask(payload, header.payload_len, (const uint8_t *)s->buf + header.payload_offset - 4);
    }

    switch (header.opcode) {
      case WS_OP_CLOSE:
        log_close_frame(s, payload, header.payload_len);
        fail(s, "received close frame");
        return;

      case WS_OP_PING:
        answer_ping(s, payload, header.payload_len);
        break;

      case WS_OP_BINARY:
        ++s->stats.binary_frames;
        s->ops->on_binary(s->ctx, payload, header.payload_len);
        break;

      case WS_OP_TEXT:
        ++s->stats.text_frames;
        s->ops->on_text(s->ctx, (const char *)payload, header.payload_len);
        break;

      case WS_OP_CONTINUATION:
      case WS_OP_PONG:
        break;

      default:
        DEBUG_LOG_TRACE("[%s] ignoring WS opcode 0x%02x", s->ops->log_tag, (unsigned)header.opcode);
        break;
    }
    if (is_idle(s)) {
      return;  // a handler, or the ping answer, ended the connection
    }
    consume(s, header.frame_len);
  }
}

// --- receive and poll -------------------------------------------------------------------------

void ws_session_receive(ws_session_t *s, struct tcp_pcb *pcb, struct pbuf *p, uint32_t now_us) {
  // Any data at all -- even before it's parsed below -- proves the peer is still there: the one
  // signal a truly half-open connection can never produce.
  s->last_rx_us = now_us;

  // Everything in p is either buffered or deliberately discarded below.
  tcp_recved(pcb, p->tot_len);

  // Fed through the buffer a piece at a time, complete frames processed in between, so how TCP
  // happens to split a burst never decides whether it fits. (Copying one buffer's worth, then
  // acknowledging the whole pbuf, would silently corrupt the stream mid-burst.)
  const size_t total = p->tot_len;
  const size_t capacity = s->buf_size - 1;
  size_t offset = 0;
  while (offset < total && !is_idle(s)) {
    if (s->skip > 0) {
      const size_t n = s->skip < total - offset ? s->skip : total - offset;
      s->skip -= n;
      offset += n;
      continue;
    }

    const size_t space = capacity - s->len;
    const size_t n = space < total - offset ? space : total - offset;
    pbuf_copy_partial(p, s->buf + s->len, (u16_t)n, (u16_t)offset);
    s->len += n;
    offset += n;

    if (s->phase == WS_PHASE_UPGRADE) {
      // Closes the connection itself if the response outgrows the buffer; otherwise keep copying
      // (there may be more of this segment still to come).
      advance_upgrade(s);
      if (s->phase != WS_PHASE_OPEN) {
        continue;
      }
    }
    drain_frames(s);
    if (is_idle(s) || s->len < capacity) {
      continue;  // closed, or there's room for more
    }

    // Still full after every complete frame was processed: the frame at the front is larger than
    // the buffer can ever hold. If even its header is unparseable -- or claims a length drain_frames()
    // should already have consumed -- there is no trustworthy length to skip past: close.
    size_t frame_len = 0;
    size_t header_len = 0;
    if (!ws_peek_frame_len((const uint8_t *)s->buf, s->len, &frame_len, &header_len) ||
        frame_len <= s->len) {
      fail(s, "RX buffer full with an unparseable frame");
      break;
    }
    handle_oversized_front_frame(s, frame_len, header_len);
  }
}

void ws_session_poll(ws_session_t *s, uint32_t now_us) {
  if (s->phase == WS_PHASE_UPGRADE) {
    // More than the limit since the last byte: not at it, so the boundary is exclusive.
    if (since_us(now_us, s->last_rx_us) > (int32_t)(WS_SESSION_UPGRADE_TIMEOUT_MS * 1000u)) {
      fail(s, "upgrade timeout");
    }
  } else if (s->phase == WS_PHASE_OPEN) {
    if (since_us(now_us, s->last_rx_us) >= (int32_t)(WS_SESSION_READ_TIMEOUT_MS * 1000u)) {
      fail(s, "read timeout -- possible half-open connection");
      return;
    }
    flush_queued_pong(s, now_us);
  }
  if (s->owed != 0 && !is_idle(s)) {
    ws_session_flush_owed(s, now_us);
  }
}
