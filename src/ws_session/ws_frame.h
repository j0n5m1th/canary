#pragma once

// RFC 6455 WebSocket wire format for a client: the end of the HTTP upgrade response, frame headers
// parsed out of a byte buffer, and the frames a client sends (text, binary, pong, ping). Pure buffer
// in/out -- no sockets, no globals. Used through the WebSocket session (ws_session.h) by both NT4
// clients, and by the Robot program's publishers to build outgoing frames.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// Locates the end of an HTTP header block ("\r\n\r\n") within data[0, len). Returns the offset of
// its first byte, or (size_t)-1 if not yet present.
size_t ws_find_header_terminator(const char *data, size_t len);

typedef enum {
  WS_OP_CONTINUATION = 0x0,
  WS_OP_TEXT = 0x1,
  WS_OP_BINARY = 0x2,
  WS_OP_CLOSE = 0x8,
  WS_OP_PING = 0x9,
  WS_OP_PONG = 0xA,
} ws_opcode_t;

typedef enum {
  // Not enough bytes buffered yet to parse a full header; call again once
  // more data has arrived.
  WS_PARSE_INCOMPLETE,
  // A full header was parsed; see the frame_header_t fields.
  WS_PARSE_OK,
  // The buffered bytes can never form a valid frame: a 64-bit length with
  // the top bit set or over WS_MAX_PAYLOAD_LEN. The caller should close
  // the connection.
  WS_PARSE_INVALID,
} ws_parse_result_t;

// Longest payload accepted from a server; a larger length is a protocol error, not a frame to skip.
#define WS_MAX_PAYLOAD_LEN (1u * 1024u * 1024u)

// The most bytes ws_build_text_frame()/_binary_frame() add around a
// payload: 1 opcode byte, 3 for a 16-bit length, 4 for the mask key. A
// transmit buffer for a payload of up to N bytes must be N + this.
#define WS_CLIENT_FRAME_OVERHEAD_MAX 8

typedef struct {
  ws_opcode_t opcode;
  // False for every fragment of a fragmented message except the last
  // (RFC 6455 5.4). The WebSocket session doesn't reassemble fragments; see
  // drain_frames() in ws_session.c.
  bool fin;
  bool masked;
  // Offset from the start of the input buffer to the payload's first byte.
  size_t payload_offset;
  size_t payload_len;
  // Total bytes this frame occupies in the input buffer (header + payload),
  // i.e. how much to consume once the payload has been handled.
  size_t frame_len;
} ws_frame_header_t;

// Parses one WebSocket frame header from data[0, len). On
// WS_PARSE_OK, data[out->payload_offset, out->payload_offset +
// out->payload_len) holds the (still masked, if out->masked) payload and
// data[out->payload_offset - 4, out->payload_offset) holds the mask key.
ws_parse_result_t ws_parse_header(const uint8_t *data, size_t len, ws_frame_header_t *out);

// The total length (header + payload) of the frame starting at data[0],
// from its header alone -- unlike ws_parse_header(), the payload need
// not have arrived yet. Returns false when the header itself is still
// incomplete or invalid (see WS_PARSE_INVALID). *out_header_len, if not
// NULL, gets the header length including any mask key (the payload's
// offset). Used to skip or stream a frame too large to ever buffer.
bool ws_peek_frame_len(const uint8_t *data, size_t len, size_t *out_frame_len,
                       size_t *out_header_len);

// XORs len bytes of payload in place against the 4-byte mask, cycling the
// mask index -- the standard WebSocket masking transform (its own inverse).
void ws_unmask(uint8_t *payload, size_t len, const uint8_t mask[4]);

// Builds a masked client text frame (FIN set, no fragmentation) into
// out_frame. Returns the frame length, or 0 if payload_len exceeds what a
// 16-bit WS length can express or out_frame is too small.
size_t ws_build_text_frame(const char *payload, size_t payload_len, uint8_t *out_frame,
                           size_t out_capacity);

// Builds a masked client binary frame (FIN set, no fragmentation) --
// same shape as ws_build_text_frame, opcode 0x2 instead of 0x1. Used
// to publish NT4 binary value-update records (as opposed to the JSON
// control messages sent as text frames).
size_t ws_build_binary_frame(const uint8_t *payload, size_t payload_len, uint8_t *out_frame,
                             size_t out_capacity);

// In-place form of ws_build_binary_frame(), so a large value needs one
// buffer instead of two: the caller writes the payload at
// buf + WS_CLIENT_FRAME_OVERHEAD_MAX, and this writes the header just in
// front of it and masks the payload in place. Returns the frame length and
// sets *frame_offset to where in buf it starts, or returns 0 if payload_len
// exceeds a 16-bit WS length.
size_t ws_finish_binary_frame_in_place(uint8_t *buf, size_t payload_len, size_t *frame_offset);

// Builds a masked client pong frame carrying back the ping's payload
// (control frames are capped at 125 bytes by RFC 6455). Returns the frame
// length, or 0 on failure.
size_t ws_build_pong_frame(const uint8_t *payload, size_t payload_len, uint8_t *out_frame,
                           size_t out_capacity);

// Builds a masked client ping frame with no payload. Returns the frame length, or 0 if
// out_capacity is too small (6 bytes are needed).
size_t ws_build_ping_frame(uint8_t *out_frame, size_t out_capacity);

#ifdef __cplusplus
}
#endif
