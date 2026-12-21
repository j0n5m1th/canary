#include "camera/mjpeg_stream.h"

#include <string.h>

void mjpeg_stream_init(mjpeg_stream_t *s, uint8_t *buf, size_t cap) {
  memset(s, 0, sizeof(*s));
  s->state = MJPEG_STREAM_HEADERS;
  s->buf = buf;
  s->cap = buf != NULL ? cap : 0;
}

void mjpeg_stream_set_buffer(mjpeg_stream_t *s, uint8_t *buf, size_t cap) {
  s->buf = buf;
  s->cap = buf != NULL ? cap : 0;
  s->len = 0;
}

// Parses "HTTP/1.x NNN" out of the captured status line prefix.
static int parse_status(const char *line, size_t len) {
  if (len < 12 || strncmp(line, "HTTP/1.", 7) != 0 || line[8] != ' ') {
    return -1;
  }
  int code = 0;
  for (int i = 9; i < 12; ++i) {
    if (line[i] < '0' || line[i] > '9') {
      return -1;
    }
    code = code * 10 + (line[i] - '0');
  }
  return code;
}

static size_t push_headers(mjpeg_stream_t *s, const uint8_t *data, size_t len) {
  static const char kEnd[] = "\r\n\r\n";
  for (size_t i = 0; i < len; ++i) {
    const char c = (char)data[i];
    // The status line is everything before the first CR.
    if (!s->status_done) {
      if (c == '\r') {
        s->status_done = true;
      } else if (s->status_len < sizeof(s->status_line) - 1) {
        s->status_line[s->status_len++] = c;
      }
    }
    ++s->header_bytes;
    if (c == kEnd[s->header_match]) {
      ++s->header_match;
    } else {
      s->header_match = c == '\r' ? 1 : 0;
    }
    if (s->header_match == 4) {
      s->http_status = parse_status(s->status_line, s->status_len);
      s->state = s->http_status == 200 ? MJPEG_STREAM_SEEK_SOI : MJPEG_STREAM_ERROR;
      s->have_prev = false;
      return i + 1;
    }
    if (s->header_bytes > MJPEG_STREAM_MAX_HEADER_BYTES) {
      s->state = MJPEG_STREAM_ERROR;
      return i + 1;
    }
  }
  return len;
}

static void begin_frame(mjpeg_stream_t *s) {
  s->state = MJPEG_STREAM_IN_FRAME;
  s->len = 0;
  s->skipping = s->buf == NULL || s->cap < 2;
  if (s->skipping) {
    ++s->dropped_no_buffer;
  } else {
    s->buf[0] = 0xFF;
    s->buf[1] = 0xD8;
    s->len = 2;
  }
}

size_t mjpeg_stream_push(mjpeg_stream_t *s, const uint8_t *data, size_t len, bool *frame_done) {
  *frame_done = false;
  size_t i = 0;
  if (s->state == MJPEG_STREAM_HEADERS) {
    i = push_headers(s, data, len);
  }
  while (i < len) {
    if (s->state == MJPEG_STREAM_ERROR) {
      return len;
    }
    if (s->state == MJPEG_STREAM_SEEK_SOI) {
      // Scan for FF D8. Everything before it (boundary, part headers) is
      // ignored.
      for (; i < len; ++i) {
        const uint8_t b = data[i];
        if (s->have_prev && s->prev == 0xFF && b == 0xD8) {
          ++i;
          s->have_prev = false;
          begin_frame(s);
          break;
        }
        s->prev = b;
        s->have_prev = true;
      }
      continue;
    }
    // MJPEG_STREAM_IN_FRAME: copy the run up to (and including) an EOI.
    const uint8_t *run = data + i;
    const size_t avail = len - i;
    size_t n = 0;
    bool eoi = false;
    uint8_t prev = s->prev;
    bool have_prev = s->have_prev;
    for (; n < avail; ++n) {
      const uint8_t b = run[n];
      if (have_prev && prev == 0xFF && b == 0xD9) {
        ++n;
        eoi = true;
        break;
      }
      prev = b;
      have_prev = true;
    }
    if (!s->skipping) {
      if (s->len + n > s->cap) {
        // Outgrew the buffer: drop this frame, keep scanning for its EOI.
        s->skipping = true;
        ++s->dropped_oversize;
      } else {
        memcpy(s->buf + s->len, run, n);
        s->len += n;
      }
    }
    i += n;
    if (eoi) {
      s->state = MJPEG_STREAM_SEEK_SOI;
      s->have_prev = false;
      if (!s->skipping) {
        ++s->frames;
        *frame_done = true;
        return i;
      }
      s->len = 0;
    } else {
      s->prev = prev;
      s->have_prev = have_prev;
    }
  }
  return i;
}
