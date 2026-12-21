#include "nt4_msgpack.h"

#include <string.h>

bool nt4_msgpack_read_uint(const uint8_t *data, size_t len, size_t *pos, uint64_t *value) {
  if (*pos >= len) {
    return false;
  }

  const uint8_t marker = data[(*pos)++];
  size_t width = 0;
  bool signed_marker = false;
  switch (marker) {
    case 0xCC:
      width = 1;
      break;
    case 0xCD:
      width = 2;
      break;
    case 0xCE:
      width = 4;
      break;
    case 0xCF:
      width = 8;
      break;
    case 0xD0:
      width = 1;
      signed_marker = true;
      break;
    case 0xD1:
      width = 2;
      signed_marker = true;
      break;
    case 0xD2:
      width = 4;
      signed_marker = true;
      break;
    case 0xD3:
      width = 8;
      signed_marker = true;
      break;
    default:
      if (marker <= 0x7F) {
        *value = marker;
        return true;
      }
      return false;
  }

  if (*pos + width > len) {
    return false;
  }
  // Signed markers (int8..int64) are accepted only while non-negative,
  // matching the header contract: ntcore encodes timestamps with the
  // 0xD3 marker, so those markers must decode -- but a value with the
  // sign bit of its width set has no unsigned reading, and accumulating
  // its bytes would hand the caller a wrapped huge positive. Reject it
  // so callers get a parse error instead.
  if (signed_marker && (data[*pos] & 0x80) != 0) {
    return false;
  }
  uint64_t result = 0;
  for (size_t i = 0; i < width; ++i) {
    result = (result << 8) | data[(*pos)++];
  }
  *value = result;
  return true;
}

bool nt4_msgpack_read_int(const uint8_t *data, size_t len, size_t *pos, int64_t *value) {
  if (*pos >= len)
    return false;

  const uint8_t marker = data[(*pos)++];
  if (marker <= 0x7F) {
    *value = marker;
    return true;
  }
  if (marker >= 0xE0) {
    *value = (int8_t)marker;
    return true;
  }

  size_t width = 0;
  switch (marker) {
    case 0xCC:
      width = 1;
      break;
    case 0xCD:
      width = 2;
      break;
    case 0xCE:
      width = 4;
      break;
    case 0xCF:
      width = 8;
      break;
    case 0xD0:
      width = 1;
      break;
    case 0xD1:
      width = 2;
      break;
    case 0xD2:
      width = 4;
      break;
    case 0xD3:
      width = 8;
      break;
    default:
      return false;
  }
  if (*pos + width > len)
    return false;

  uint64_t bits = 0;
  for (size_t i = 0; i < width; ++i)
    bits = (bits << 8) | data[(*pos)++];
  if (marker >= 0xD0 && width < 8) {
    // Signed marker narrower than 64 bits: sign-extend by shifting the
    // value into the top of a 64-bit word and back with an arithmetic
    // shift, rather than decoding per-width signed types individually.
    const unsigned shift = (unsigned)((8 - width) * 8);
    bits = (uint64_t)((int64_t)(bits << shift) >> shift);
  }
  *value = (int64_t)bits;
  return true;
}

bool nt4_msgpack_read_double(const uint8_t *data, size_t len, size_t *pos, double *value) {
  if (*pos >= len || data[(*pos)++] != 0xCB || *pos + 8 > len)
    return false;
  uint64_t bits = 0;
  for (size_t i = 0; i < 8; ++i)
    bits = (bits << 8) | data[(*pos)++];
  memcpy(value, &bits, sizeof(bits));
  return true;
}

// Reads a str header (fixstr/str8/str16/str32) and returns its byte length,
// leaving *pos at the first byte of the text. Does not check that the text
// itself is in the buffer.
static bool read_str_header(const uint8_t *data, size_t len, size_t *pos, uint64_t *str_len) {
  if (*pos >= len) {
    return false;
  }
  const uint8_t marker = data[(*pos)++];
  size_t width;
  if ((marker & 0xE0) == 0xA0) {
    *str_len = marker & 0x1F;
    return true;
  } else if (marker == 0xD9) {
    width = 1;
  } else if (marker == 0xDA) {
    width = 2;
  } else if (marker == 0xDB) {
    width = 4;
  } else {
    return false;
  }
  if (*pos + width > len) {
    return false;
  }
  uint64_t result = 0;
  for (size_t i = 0; i < width; ++i) {
    result = (result << 8) | data[(*pos)++];
  }
  *str_len = result;
  return true;
}

bool nt4_msgpack_read_string_view(const uint8_t *data, size_t len, size_t *pos, const char **out,
                                  size_t *out_len) {
  uint64_t string_len = 0;
  if (!read_str_header(data, len, pos, &string_len) || string_len > len - *pos) {
    return false;
  }
  *out = (const char *)(data + *pos);
  *out_len = (size_t)string_len;
  *pos += (size_t)string_len;
  return true;
}

bool nt4_msgpack_read_string(const uint8_t *data, size_t len, size_t *pos, char *out,
                             size_t out_size) {
  const char *text = NULL;
  size_t string_len = 0;
  if (!nt4_msgpack_read_string_view(data, len, pos, &text, &string_len) || string_len >= out_size) {
    return false;
  }
  memcpy(out, text, string_len);
  out[string_len] = '\0';
  return true;
}

bool nt4_msgpack_read_raw_view(const uint8_t *data, size_t len, size_t *pos, const uint8_t **out,
                               size_t *out_len) {
  if (*pos >= len) {
    return false;
  }

  const uint8_t marker = data[(*pos)++];
  size_t width = 0;
  switch (marker) {
    case 0xC4:
      width = 1;
      break;  // bin8
    case 0xC5:
      width = 2;
      break;  // bin16
    case 0xC6:
      width = 4;
      break;  // bin32
    default:
      return false;
  }

  if (*pos + width > len) {
    return false;
  }
  uint64_t raw_len = 0;
  for (size_t i = 0; i < width; ++i) {
    raw_len = (raw_len << 8) | data[(*pos)++];
  }
  if (raw_len > len - *pos) {
    return false;
  }
  *out = data + *pos;
  *out_len = (size_t)raw_len;
  *pos += (size_t)raw_len;
  return true;
}

bool nt4_msgpack_read_raw(const uint8_t *data, size_t len, size_t *pos, uint8_t *out,
                          size_t out_size, size_t *out_len) {
  const uint8_t *bytes = NULL;
  size_t raw_len = 0;
  // No "+1 for NUL" here, unlike read_string -- this is arbitrary binary
  // data, not a C string, so out_size is the exact capacity rather than
  // needing room for a terminator.
  if (!nt4_msgpack_read_raw_view(data, len, pos, &bytes, &raw_len) || raw_len > out_size) {
    return false;
  }
  memcpy(out, bytes, raw_len);
  *out_len = raw_len;
  return true;
}

// Reads a msgpack array header (fixarray, array16 or array32) at *pos into
// *count and advances *pos past it. Like the other readers it leaves *pos moved
// when the header is malformed; the caller abandons the record then.
static bool read_array_header(const uint8_t *data, size_t len, size_t *pos, uint64_t *count) {
  if (*pos >= len) {
    return false;
  }
  const uint8_t marker = data[(*pos)++];
  if ((marker & 0xF0) == 0x90) {
    *count = marker & 0x0F;
  } else if (marker == 0xDC) {
    if (*pos + 2 > len) {
      return false;
    }
    *count = ((uint64_t)data[*pos] << 8) | data[*pos + 1];
    *pos += 2;
  } else if (marker == 0xDD) {
    if (*pos + 4 > len) {
      return false;
    }
    *count = ((uint64_t)data[*pos] << 24) | ((uint64_t)data[*pos + 1] << 16) |
             ((uint64_t)data[*pos + 2] << 8) | data[*pos + 3];
    *pos += 4;
  } else {
    return false;
  }
  return true;
}

bool nt4_msgpack_read_string_array_strict(const uint8_t *data, size_t len, size_t *pos,
                                          uint8_t *out, size_t out_size, size_t max_elements,
                                          size_t *out_element_count, size_t *out_total_len) {
  uint64_t count = 0;
  if (!read_array_header(data, len, pos, &count)) {
    return false;
  }

  if (count > max_elements) {
    return false;
  }

  size_t offset = 0;
  for (uint64_t i = 0; i < count; ++i) {
    if (offset >= out_size) {
      return false;
    }
    // read_string NUL-terminates into this sub-slice; capacity shrinks as
    // more elements are packed in.
    if (!nt4_msgpack_read_string(data, len, pos, (char *)(out + offset), out_size - offset)) {
      return false;
    }
    offset += strlen((const char *)(out + offset)) + 1;  // element + its NUL
  }

  *out_element_count = (size_t)count;
  *out_total_len = offset;
  return true;
}

// The one loop behind both exported filtered-array readers, so the hostile-input bounds logic
// (short buffer, hostile count, embedded NUL, packing tail) has exactly one place to fix.
// keep_prefix != NULL keeps only elements whose text starts with it; unwanted elements are
// passed over silently, not counted as dropped (keep_prefix's contract). keep_prefix == NULL
// keeps every element (keep_fitting's contract). max_element_len == SIZE_MAX disables the
// per-element length cap, which only keep_fitting sets.
static bool read_string_array_filtered(const uint8_t *data, size_t len, size_t *pos, uint8_t *out,
                                       size_t out_size, size_t max_elements,
                                       const char *keep_prefix, size_t prefix_len,
                                       size_t max_element_len, size_t *out_element_count,
                                       size_t *out_total_len, size_t *out_dropped) {
  uint64_t count = 0;
  if (!read_array_header(data, len, pos, &count)) {
    return false;
  }

  size_t offset = 0;
  size_t kept = 0;
  size_t dropped = 0;
  // Every element needs at least one byte, so a hostile count cannot make
  // this loop outlast the buffer: a short buffer fails the element read.
  for (uint64_t i = 0; i < count; ++i) {
    if (*pos >= len)
      return false;
    uint64_t str_len;
    if (!read_str_header(data, len, pos, &str_len)) {
      return false;  // not a str: genuinely malformed for string[]
    }
    if (str_len > len - *pos)
      return false;

    const uint8_t *text = data + *pos;
    *pos += (size_t)str_len;  // always consume, kept or not

    if (keep_prefix != NULL &&
        !(str_len >= prefix_len && memcmp(text, keep_prefix, prefix_len) == 0)) {
      continue;  // filtered out on purpose, not counted as dropped
    }
    // An element with an embedded NUL would be stored as several C strings
    // but counted once, shifting every later index: drop it instead.
    if (kept >= max_elements || str_len > max_element_len || offset + str_len + 1 > out_size ||
        (str_len != 0 && memchr(text, '\0', (size_t)str_len) != NULL)) {
      ++dropped;  // wanted but no room (or too long, or NUL-poisoned)
      continue;
    }
    memcpy(out + offset, text, (size_t)str_len);
    out[offset + str_len] = '\0';
    offset += (size_t)str_len + 1;
    ++kept;
  }

  *out_element_count = kept;
  *out_total_len = offset;
  if (out_dropped != NULL)
    *out_dropped = dropped;
  return true;
}

bool nt4_msgpack_read_string_array_keep_prefix(const uint8_t *data, size_t len, size_t *pos,
                                               uint8_t *out, size_t out_size, size_t max_elements,
                                               const char *keep_prefix, size_t *out_element_count,
                                               size_t *out_total_len, size_t *out_dropped) {
  return read_string_array_filtered(data, len, pos, out, out_size, max_elements, keep_prefix,
                                    keep_prefix != NULL ? strlen(keep_prefix) : 0, SIZE_MAX,
                                    out_element_count, out_total_len, out_dropped);
}

bool nt4_msgpack_read_string_array_keep_fitting(const uint8_t *data, size_t len, size_t *pos,
                                                uint8_t *out, size_t out_size, size_t max_elements,
                                                size_t max_element_len, size_t *out_element_count,
                                                size_t *out_total_len, size_t *out_dropped) {
  return read_string_array_filtered(data, len, pos, out, out_size, max_elements, NULL, 0,
                                    max_element_len, out_element_count, out_total_len, out_dropped);
}

// Reads an n-byte big-endian length that follows a marker.
static bool read_be_length(const uint8_t *data, size_t len, size_t *pos, size_t width,
                           uint64_t *out) {
  if (width > len - *pos) {
    return false;
  }
  uint64_t result = 0;
  for (size_t i = 0; i < width; ++i) {
    result = (result << 8) | data[(*pos)++];
  }
  *out = result;
  return true;
}

// Deep enough for anything NT4 sends (a record is an array of scalars); a
// deeper value is treated as malformed rather than recursed into.
#define NT4_MSGPACK_SKIP_MAX_DEPTH 8

static nt4_msgpack_skip_result_t skip_value(const uint8_t *data, size_t len, size_t *pos,
                                            unsigned depth) {
  if (*pos >= len) {
    return NT4_MSGPACK_SKIP_TRUNCATED;
  }
  if (depth > NT4_MSGPACK_SKIP_MAX_DEPTH) {
    return NT4_MSGPACK_SKIP_MALFORMED;
  }
  const uint8_t m = data[(*pos)++];
  uint64_t payload = 0;   // bytes of payload to step over
  uint64_t children = 0;  // nested values to skip (map entries count twice)
  if (m <= 0x7F || m >= 0xE0 || m == 0xC0 || m == 0xC2 || m == 0xC3) {
    return NT4_MSGPACK_SKIP_OK;  // fixint, nil, bool
  } else if ((m & 0xE0) == 0xA0) {
    payload = m & 0x1F;  // fixstr
  } else if ((m & 0xF0) == 0x90) {
    children = m & 0x0F;  // fixarray
  } else if ((m & 0xF0) == 0x80) {
    children = (uint64_t)(m & 0x0F) * 2;  // fixmap
  } else {
    size_t width = 0;
    switch (m) {
      case 0xCC:
      case 0xD0:
        payload = 1;
        break;
      case 0xCD:
      case 0xD1:
        payload = 2;
        break;
      case 0xCA:
      case 0xCE:
      case 0xD2:
        payload = 4;
        break;
      case 0xCB:
      case 0xCF:
      case 0xD3:
        payload = 8;
        break;
      case 0xD4:
        payload = 2;
        break;  // fixext1: type + 1
      case 0xD5:
        payload = 3;
        break;  // fixext2
      case 0xD6:
        payload = 5;
        break;  // fixext4
      case 0xD7:
        payload = 9;
        break;  // fixext8
      case 0xD8:
        payload = 17;
        break;  // fixext16
      case 0xC4:
      case 0xD9:
        width = 1;
        break;  // bin8, str8
      case 0xC5:
      case 0xDA:
        width = 2;
        break;  // bin16, str16
      case 0xC6:
      case 0xDB:
        width = 4;
        break;  // bin32, str32
      case 0xC7:
      case 0xC8:
      case 0xC9:  // ext8/16/32
      case 0xDC:
      case 0xDD:  // array16/32
      case 0xDE:
      case 0xDF:  // map16/32
        break;
      default:
        return NT4_MSGPACK_SKIP_MALFORMED;  // 0xC1 (never used)
    }
    if (width != 0) {
      if (!read_be_length(data, len, pos, width, &payload)) {
        return NT4_MSGPACK_SKIP_TRUNCATED;
      }
    } else if (m >= 0xC7 && m <= 0xC9) {
      if (!read_be_length(data, len, pos, (size_t)1 << (m - 0xC7), &payload)) {
        return NT4_MSGPACK_SKIP_TRUNCATED;
      }
      payload += 1;  // the ext type byte
    } else if (m == 0xDC || m == 0xDD || m == 0xDE || m == 0xDF) {
      const size_t w = (m == 0xDC || m == 0xDE) ? 2 : 4;
      if (!read_be_length(data, len, pos, w, &children)) {
        return NT4_MSGPACK_SKIP_TRUNCATED;
      }
      if (m >= 0xDE) {
        children *= 2;
      }
    }
  }
  if (payload > len - *pos) {
    return NT4_MSGPACK_SKIP_TRUNCATED;
  }
  *pos += (size_t)payload;
  // Every child needs at least one byte, so a hostile count runs out of
  // buffer (TRUNCATED) long before it could loop for long.
  for (uint64_t i = 0; i < children; ++i) {
    const nt4_msgpack_skip_result_t r = skip_value(data, len, pos, depth + 1);
    if (r != NT4_MSGPACK_SKIP_OK) {
      return r;
    }
  }
  return NT4_MSGPACK_SKIP_OK;
}

nt4_msgpack_skip_result_t nt4_msgpack_skip(const uint8_t *data, size_t len, size_t *pos) {
  return skip_value(data, len, pos, 0);
}

size_t nt4_msgpack_write_string(const char *value, size_t value_len, uint8_t *out,
                                size_t out_capacity) {
  size_t header_len;
  if (value_len < 32) {
    header_len = 1;
  } else if (value_len <= 0xFF) {
    header_len = 2;
  } else if (value_len <= 0xFFFF) {
    header_len = 3;
  } else {
    return 0;
  }

  if (header_len + value_len > out_capacity) {
    return 0;
  }

  size_t pos = 0;
  if (value_len < 32) {
    out[pos++] = (uint8_t)(0xA0 | value_len);
  } else if (value_len <= 0xFF) {
    out[pos++] = 0xD9;
    out[pos++] = (uint8_t)value_len;
  } else {
    out[pos++] = 0xDA;
    out[pos++] = (uint8_t)((value_len >> 8) & 0xFF);
    out[pos++] = (uint8_t)(value_len & 0xFF);
  }
  memcpy(out + pos, value, value_len);
  pos += value_len;
  return pos;
}

size_t nt4_msgpack_write_uint(uint64_t value, uint8_t *out, size_t out_capacity) {
  if (out_capacity < 9) {
    return 0;
  }
  out[0] = 0xCF;
  for (int i = 0; i < 8; ++i) {
    out[1 + i] = (uint8_t)(value >> (8 * (7 - i)));
  }
  return 9;
}
