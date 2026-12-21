#include "alerts/alerts_protocol.h"

#include <limits.h>
#include <string.h>

// See the header for where these bytes came from and why they are
// mandatory. Kept as a literal byte sequence, deliberately: every attempt
// to "understand" 0xfe/0x12 so far is guesswork, and a replayed capture
// is honest about that in a way a constructed message would not be.
const uint8_t alerts_client_hello[ALERTS_CLIENT_HELLO_LEN] = {
    0x00, 0x01, 0xFE,        // type 0xfe, empty
    0x00, 0x02, 0x12, 0x00,  // type 0x12, payload 0x00
    0x00, 0x02, 0x1B, 0x02,  // type 0x1b, payload 0x02
};

bool alerts_protocol_parse_frame(const uint8_t *buf, size_t buf_len, alerts_frame_t *out) {
  if (buf == NULL || out == NULL || buf_len < 2) {
    return false;
  }

  const uint16_t len = ((uint16_t)buf[0] << 8) | (uint16_t)buf[1];

  if (len == 0) {
    // The channel's bare keepalive/ping: 2 bytes total, no type, no
    // remainder -- see ALERTS_MSG_EMPTY's own comment.
    out->type = ALERTS_MSG_EMPTY;
    out->remainder = NULL;
    out->remainder_len = 0;
    out->total_len = 2;
    return true;
  }

  const size_t needed = 2 + (size_t)len;
  if (buf_len < needed) {
    return false;  // Type byte (and/or remainder) not fully arrived yet.
  }

  out->type = buf[2];
  out->remainder = buf + 3;
  out->remainder_len = (size_t)len - 1;
  out->total_len = needed;
  return true;
}

bool alerts_protocol_get_indexed(const alerts_frame_t *frame, uint64_t *index_out,
                                 const uint8_t **payload_out, size_t *payload_len_out) {
  if (frame == NULL || index_out == NULL || payload_out == NULL || payload_len_out == NULL) {
    return false;
  }
  if (frame->type != ALERTS_MSG_PATH && frame->type != ALERTS_MSG_TEXT &&
      frame->type != ALERTS_MSG_ACTIVE) {
    return false;
  }
  if (frame->remainder_len < 8) {
    return false;
  }

  uint64_t index = 0;
  for (int i = 0; i < 8; ++i) {
    index = (index << 8) | (uint64_t)frame->remainder[i];
  }

  *index_out = index;
  *payload_out = frame->remainder + 8;
  *payload_len_out = frame->remainder_len - 8;
  return true;
}

bool alerts_protocol_parse_path(const char *payload, size_t payload_len, char *group_out,
                                size_t group_out_size, int *level_out, char *id_out,
                                size_t id_out_size) {
  if (payload == NULL || group_out == NULL || level_out == NULL || id_out == NULL) {
    return false;
  }

  const char *end = payload + payload_len;
  const char *slash1 = (const char *)memchr(payload, '/', payload_len);
  if (slash1 == NULL) {
    return false;
  }

  const char *rest = slash1 + 1;
  const size_t rest_len = (size_t)(end - rest);
  const char *slash2 = (const char *)memchr(rest, '/', rest_len);
  if (slash2 == NULL) {
    return false;
  }

  const size_t group_len = (size_t)(slash1 - payload);
  const size_t level_len = (size_t)(slash2 - rest);
  const char *id_start = slash2 + 1;
  const size_t id_len = (size_t)(end - id_start);

  // Level is always a short decimal integer in every observed sample
  // ("0", "1", "2") -- a fixed small stack buffer is plenty and avoids
  // needing a bounds-checked integer parser here.
  char level_buf[16];
  const size_t level_copy = level_len < sizeof(level_buf) - 1 ? level_len : sizeof(level_buf) - 1;
  memcpy(level_buf, rest, level_copy);
  level_buf[level_copy] = '\0';
  *level_out = 0;
  bool negative = false;
  size_t i = 0;
  if (level_copy > 0 && level_buf[0] == '-') {
    negative = true;
    i = 1;
  }
  for (; i < level_copy; ++i) {
    if (level_buf[i] < '0' || level_buf[i] > '9') {
      break;  // Non-numeric level string -- stop parsing, keep what's valid so far.
    }
    // Saturate rather than overflow (signed overflow is UB): a level with
    // 15 digits would otherwise wrap.
    if (*level_out > (INT_MAX - (level_buf[i] - '0')) / 10) {
      *level_out = INT_MAX;
      break;
    }
    *level_out = (*level_out * 10) + (level_buf[i] - '0');
  }
  if (negative) {
    *level_out = -*level_out;
  }

  if (group_out_size > 0) {
    const size_t n = group_len < group_out_size - 1 ? group_len : group_out_size - 1;
    memcpy(group_out, payload, n);
    group_out[n] = '\0';
  }
  if (id_out_size > 0) {
    const size_t n = id_len < id_out_size - 1 ? id_len : id_out_size - 1;
    memcpy(id_out, id_start, n);
    id_out[n] = '\0';
  }
  return true;
}
