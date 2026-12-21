#pragma once

// Pure (no lwIP) parser for an HTTP MJPEG stream, i.e. the response to a GET
// against a camera server's stream URL: an HTTP/1.x status line and headers,
// then a multipart/x-mixed-replace body of back-to-back JPEG parts. Host-
// tested in tests/camera/test_mjpeg_stream.c at every chunk boundary.
//
// Frames are found by their JPEG markers (SOI FF D8 ... EOI FF D9), not by
// the multipart boundary string or a part's Content-Length: every server
// seen so far (WPILib's cscore, Limelight, the Systemcore's camera
// service, mjpg-streamer) differs in which of those it sends and how, but
// all of them send whole baseline JPEGs, and inside one the entropy-coded
// data byte-stuffs every 0xFF, so FF D9 only ever appears as its EOI.
// (An EXIF thumbnail would break that; camera streams don't carry one.)
//
// Bytes are copied into a caller-owned frame buffer. mjpeg_stream_push()
// stops right after a frame's EOI so the caller can hand that buffer off
// (to the decoder on core1) and give the parser another one before the
// next frame starts. With no buffer available (both busy), the parser
// discards input until it's given one and the next SOI arrives -- dropping
// frames on this side rather than backing the TCP stream up, which would
// only add latency (a camera server always sends its newest frame).

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  MJPEG_STREAM_HEADERS = 0,  // reading the HTTP status line and headers
  MJPEG_STREAM_SEEK_SOI,     // between frames (multipart headers/boundaries)
  MJPEG_STREAM_IN_FRAME,     // copying a frame into the buffer
  MJPEG_STREAM_ERROR,        // non-200 response or malformed headers
} mjpeg_stream_state_t;

typedef struct {
  mjpeg_stream_state_t state;
  uint8_t *buf;  // current frame buffer (NULL = none available: skip frames)
  size_t cap;
  size_t len;     // bytes of the current frame copied so far
  bool skipping;  // the frame in progress is being discarded
  uint8_t prev;   // previous byte, for two-byte marker detection
  bool have_prev;
  // HTTP header state.
  char status_line[16];  // first bytes of the status line ("HTTP/1.1 200")
  size_t status_len;
  bool status_done;
  uint32_t header_match;  // how much of "\r\n\r\n" has been seen
  size_t header_bytes;
  int http_status;
  // Counters.
  uint32_t frames;             // complete frames delivered
  uint32_t dropped_no_buffer;  // frames skipped because no buffer was free
  uint32_t dropped_oversize;   // frames skipped because they outgrew the buffer
} mjpeg_stream_t;

// Longest header block accepted before giving up on the response.
#define MJPEG_STREAM_MAX_HEADER_BYTES 4096

void mjpeg_stream_init(mjpeg_stream_t *s, uint8_t *buf, size_t cap);

// Replaces the frame buffer (NULL for none). Only between frames: call it
// after a push reported a complete frame, or while none is in progress.
void mjpeg_stream_set_buffer(mjpeg_stream_t *s, uint8_t *buf, size_t cap);

// Consumes up to `len` bytes; returns how many. Sets *frame_done and stops
// (possibly short of `len`) once a complete frame is in the buffer; its size
// is then s->len, valid until the next push or set_buffer.
size_t mjpeg_stream_push(mjpeg_stream_t *s, const uint8_t *data, size_t len, bool *frame_done);

#ifdef __cplusplus
}
#endif
