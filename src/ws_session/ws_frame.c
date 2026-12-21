#include "ws_frame.h"

// This client always masks with a fixed key rather than a random one per
// RFC 6455 4.1 -- masking exists to stop cache-poisoning attacks against
// intermediaries that don't understand WebSocket, which doesn't apply on a
// direct point-to-point USB-Ethernet link to a known NT4 server, and a
// fixed key avoids pulling in a PRNG for this. Servers are required to
// accept any mask value.
static const uint8_t kClientMask[4] = {0x12, 0x34, 0x56, 0x78};

size_t ws_find_header_terminator(const char *data, size_t len) {
  if (len < 4) {
    return (size_t)-1;
  }
  for (size_t i = 0; i + 3 < len; ++i) {
    if (data[i] == '\r' && data[i + 1] == '\n' && data[i + 2] == '\r' && data[i + 3] == '\n') {
      return i;
    }
  }
  return (size_t)-1;
}

// Decodes the length field of all three forms. On OK, *offset is the header length including the
// mask key (the payload's offset) and *payload_len its length; INCOMPLETE until the length bytes are
// all here.
static ws_parse_result_t decode_length(const uint8_t *data, size_t len, size_t *offset,
                                       size_t *payload_len) {
  if (len < 2) {
    return WS_PARSE_INCOMPLETE;
  }
  size_t header = 2;
  size_t payload = (size_t)(data[1] & 0x7F);
  if (payload == 126) {
    if (len < 4) {
      return WS_PARSE_INCOMPLETE;
    }
    payload = ((size_t)data[2] << 8) | data[3];
    header = 4;
  } else if (payload == 127) {
    if (len < 10) {
      return WS_PARSE_INCOMPLETE;
    }
    uint64_t wide = 0;
    for (size_t i = 2; i < 10; ++i) {
      wide = (wide << 8) | data[i];
    }
    if (wide > WS_MAX_PAYLOAD_LEN) {  // also covers a set top bit
      return WS_PARSE_INVALID;
    }
    payload = (size_t)wide;
    header = 10;
  }
  if ((data[1] & 0x80) != 0) {
    header += 4;
  }
  *offset = header;
  *payload_len = payload;
  return WS_PARSE_OK;
}

ws_parse_result_t ws_parse_header(const uint8_t *data, size_t len, ws_frame_header_t *out) {
  size_t offset = 0;
  size_t payload_len = 0;
  const ws_parse_result_t result = decode_length(data, len, &offset, &payload_len);
  if (result != WS_PARSE_OK) {
    return result;
  }
  if (len < offset + payload_len) {
    return WS_PARSE_INCOMPLETE;
  }

  out->opcode = (ws_opcode_t)(data[0] & 0x0F);
  out->fin = (data[0] & 0x80) != 0;
  out->masked = (data[1] & 0x80) != 0;
  out->payload_offset = offset;
  out->payload_len = payload_len;
  out->frame_len = offset + payload_len;
  return WS_PARSE_OK;
}

bool ws_peek_frame_len(const uint8_t *data, size_t len, size_t *out_frame_len,
                       size_t *out_header_len) {
  size_t offset = 0;
  size_t payload_len = 0;
  if (decode_length(data, len, &offset, &payload_len) != WS_PARSE_OK) {
    return false;
  }
  *out_frame_len = offset + payload_len;
  if (out_header_len != NULL) {
    *out_header_len = offset;
  }
  return true;
}

void ws_unmask(uint8_t *payload, size_t len, const uint8_t mask[4]) {
  for (size_t i = 0; i < len; ++i) {
    payload[i] ^= mask[i & 3];
  }
}

static size_t build_masked_frame(uint8_t first_byte, const uint8_t *payload, size_t payload_len,
                                 uint8_t *out_frame, size_t out_capacity) {
  size_t frame_len = 0;

  out_frame[frame_len++] = first_byte;
  if (payload_len < 126) {
    if (frame_len + 1 > out_capacity)
      return 0;
    out_frame[frame_len++] = 0x80 | (uint8_t)payload_len;
  } else {
    if (frame_len + 3 > out_capacity)
      return 0;
    out_frame[frame_len++] = 0x80 | 126;
    out_frame[frame_len++] = (uint8_t)((payload_len >> 8) & 0xFF);
    out_frame[frame_len++] = (uint8_t)(payload_len & 0xFF);
  }

  if (frame_len + 4 + payload_len > out_capacity) {
    return 0;
  }
  for (size_t i = 0; i < 4; ++i) {
    out_frame[frame_len++] = kClientMask[i];
  }
  for (size_t i = 0; i < payload_len; ++i) {
    out_frame[frame_len++] = (uint8_t)(payload[i] ^ kClientMask[i & 3]);
  }
  return frame_len;
}

size_t ws_build_text_frame(const char *payload, size_t payload_len, uint8_t *out_frame,
                           size_t out_capacity) {
  if (payload_len > 0xFFFFu) {
    return 0;
  }
  return build_masked_frame(0x81 /* FIN + text */, (const uint8_t *)payload, payload_len, out_frame,
                            out_capacity);
}

size_t ws_build_binary_frame(const uint8_t *payload, size_t payload_len, uint8_t *out_frame,
                             size_t out_capacity) {
  if (payload_len > 0xFFFFu) {
    return 0;
  }
  return build_masked_frame(0x82 /* FIN + binary */, payload, payload_len, out_frame, out_capacity);
}

size_t ws_build_pong_frame(const uint8_t *payload, size_t payload_len, uint8_t *out_frame,
                           size_t out_capacity) {
  if (payload_len > 125) {
    return 0;
  }
  return build_masked_frame(0x8A /* FIN + pong */, payload, payload_len, out_frame, out_capacity);
}

size_t ws_build_ping_frame(uint8_t *out_frame, size_t out_capacity) {
  return build_masked_frame(0x89 /* FIN + ping */, NULL, 0, out_frame, out_capacity);
}

size_t ws_finish_binary_frame_in_place(uint8_t *buf, size_t payload_len, size_t *frame_offset) {
  if (payload_len > 0xFFFFu) {
    return 0;
  }
  // The header ends right where the payload starts (offset 8), so a short
  // header starts later in buf: 2 + 4 bytes for a payload under 126,
  // 4 + 4 for a longer one.
  const size_t header_len = payload_len < 126 ? 6 : 8;
  uint8_t *frame = buf + (WS_CLIENT_FRAME_OVERHEAD_MAX - header_len);
  size_t pos = 0;
  frame[pos++] = 0x82;  // FIN + binary
  if (payload_len < 126) {
    frame[pos++] = (uint8_t)(0x80 | payload_len);
  } else {
    frame[pos++] = 0x80 | 126;
    frame[pos++] = (uint8_t)((payload_len >> 8) & 0xFF);
    frame[pos++] = (uint8_t)(payload_len & 0xFF);
  }
  for (size_t i = 0; i < 4; ++i) {
    frame[pos++] = kClientMask[i];
  }
  uint8_t *payload = buf + WS_CLIENT_FRAME_OVERHEAD_MAX;
  for (size_t i = 0; i < payload_len; ++i) {
    payload[i] ^= kClientMask[i & 3];
  }
  *frame_offset = WS_CLIENT_FRAME_OVERHEAD_MAX - header_len;
  return header_len + payload_len;
}
