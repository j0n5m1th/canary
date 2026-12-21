#pragma once

// Test-side NT4 server: builds the bytes a server sends (HTTP upgrade response, WebSocket frames)
// and parses the bytes the client wrote (masked client-to-server frames). Plain C11, header-only,
// no firmware code: the point is an independent check of what the glue puts on the wire.
//
// The server's Sec-WebSocket-Accept is a literal: the client's key is the fixed constant NT4_WS_KEY
// (src/nt4/nt4_handshake.h), so the answer is the RFC 6455 section 1.3 sample value, and
// test_nt4_ws_lifecycle asserts the request really carries that key.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define PEER_ACCEPT_VALUE "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="
#define PEER_PROTOCOL "v4.1.networktables.first.wpi.edu"

typedef enum { PEER_ACCEPT_FIRST, PEER_ACCEPT_MIDDLE, PEER_ACCEPT_LAST } peer_accept_position_t;

// Builds an HTTP response header block ending in the blank line. accept_value NULL omits the
// Sec-WebSocket-Accept header. Returns the length (0 if cap is too small).
static inline size_t peer_http_response(uint8_t *out, size_t cap, const char *status_line,
                                        const char *accept_value, peer_accept_position_t pos) {
  char accept_line[96] = "";
  if (accept_value != NULL) {
    (void)snprintf(accept_line, sizeof accept_line, "Sec-WebSocket-Accept: %s\r\n", accept_value);
  }
  const char *first = pos == PEER_ACCEPT_FIRST ? accept_line : "";
  const char *middle = pos == PEER_ACCEPT_MIDDLE ? accept_line : "";
  const char *last = pos == PEER_ACCEPT_LAST ? accept_line : "";
  const int n = snprintf((char *)out, cap,
                         "%s\r\n%sUpgrade: websocket\r\n%sConnection: Upgrade\r\n"
                         "Sec-WebSocket-Protocol: " PEER_PROTOCOL "\r\n%s\r\n",
                         status_line, first, middle, last);
  return (n > 0 && (size_t)n < cap) ? (size_t)n : 0;
}

static inline size_t peer_handshake_ok(uint8_t *out, size_t cap) {
  return peer_http_response(out, cap, "HTTP/1.1 101 Switching Protocols", PEER_ACCEPT_VALUE,
                            PEER_ACCEPT_MIDDLE);
}

// An unmasked server-to-client frame. len_form: 0 chooses the shortest, 16 or 64 forces that form
// (a legal but non-minimal encoding for a short payload).
static inline size_t peer_ws_frame(uint8_t *out, size_t cap, uint8_t opcode, int fin,
                                   const void *payload, size_t len, int len_form) {
  size_t pos = 0;
  int form = len_form;
  if (form == 0) {
    form = len < 126 ? 7 : (len <= 0xFFFF ? 16 : 64);
  }
  const size_t header = form == 7 ? 2 : (form == 16 ? 4 : 10);
  if (cap < header + len) {
    return 0;
  }
  out[pos++] = (uint8_t)((fin ? 0x80 : 0) | (opcode & 0x0F));
  if (form == 7) {
    out[pos++] = (uint8_t)len;
  } else if (form == 16) {
    out[pos++] = 126;
    out[pos++] = (uint8_t)(len >> 8);
    out[pos++] = (uint8_t)len;
  } else {
    out[pos++] = 127;
    for (int shift = 56; shift >= 0; shift -= 8) {
      out[pos++] = (uint8_t)(((uint64_t)len >> shift) & 0xFF);
    }
  }
  if (len != 0) {
    memcpy(out + pos, payload, len);
  }
  return pos + len;
}

static inline size_t peer_text_frame(uint8_t *out, size_t cap, const char *text) {
  return peer_ws_frame(out, cap, 0x1, 1, text, strlen(text), 0);
}

static inline size_t peer_binary_frame(uint8_t *out, size_t cap, const void *payload, size_t len) {
  return peer_ws_frame(out, cap, 0x2, 1, payload, len, 0);
}

static inline size_t peer_ping_frame(uint8_t *out, size_t cap, const void *payload, size_t len) {
  return peer_ws_frame(out, cap, 0x9, 1, payload, len, 0);
}

static inline size_t peer_close_frame(uint8_t *out, size_t cap, uint16_t code, const char *reason) {
  uint8_t body[125];
  const size_t rlen = strlen(reason) < sizeof body - 2 ? strlen(reason) : sizeof body - 2;
  body[0] = (uint8_t)(code >> 8);
  body[1] = (uint8_t)code;
  memcpy(body + 2, reason, rlen);
  return peer_ws_frame(out, cap, 0x8, 1, body, 2 + rlen, 0);
}

// ---- what the client wrote --------------------------------------------------------------------

typedef struct {
  uint8_t opcode;
  int fin;
  size_t len;
  const uint8_t *payload;  // unmasked, points into the buffer given to peer_parse_client_frames()
} peer_client_frame_t;

// Parses back-to-back client frames (which must all be masked, as RFC 6455 requires of a client),
// unmasking in place. Returns the number of frames, or -1 if the bytes are not whole, valid frames.
static inline int peer_parse_client_frames(uint8_t *wire, size_t wire_len,
                                           peer_client_frame_t *frames, size_t max_frames) {
  size_t pos = 0;
  int n = 0;
  while (pos < wire_len) {
    if ((size_t)n >= max_frames || wire_len - pos < 2) {
      return -1;
    }
    const uint8_t b0 = wire[pos];
    const uint8_t b1 = wire[pos + 1];
    size_t len = b1 & 0x7F;
    size_t at = pos + 2;
    if (len == 126) {
      if (wire_len - pos < 4) {
        return -1;
      }
      len = ((size_t)wire[pos + 2] << 8) | wire[pos + 3];
      at = pos + 4;
    } else if (len == 127) {
      return -1;  // this client never sends one
    }
    if ((b1 & 0x80) == 0 || wire_len < at + 4 + len) {
      return -1;  // unmasked client frame, or cut off
    }
    uint8_t *mask = wire + at;
    uint8_t *payload = wire + at + 4;
    for (size_t i = 0; i < len; ++i) {
      payload[i] = (uint8_t)(payload[i] ^ mask[i & 3]);
    }
    frames[n].opcode = (uint8_t)(b0 & 0x0F);
    frames[n].fin = (b0 & 0x80) != 0;
    frames[n].len = len;
    frames[n].payload = payload;
    ++n;
    pos = at + 4 + len;
  }
  return n;
}

// Naive substring search in a byte range (memmem is not portable).
static inline int peer_contains(const uint8_t *data, size_t len, const char *needle) {
  const size_t nlen = strlen(needle);
  if (nlen == 0) {
    return 1;
  }
  for (size_t i = 0; i + nlen <= len; ++i) {
    if (memcmp(data + i, needle, nlen) == 0) {
      return 1;
    }
  }
  return 0;
}
