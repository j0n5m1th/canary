// The Systemcore hub protocol's binary value-frame decode: the msgpack record readers, the
// store_* family that decodes each topic's value on arrival into the shared storage, and the
// alert records' path -- split out of systemcore_diag_protocol.c. The shared storage is declared
// in systemcore_diag_protocol_internal.h; the state's definitions, the getters and the formatting
// stay in systemcore_diag_protocol.c.

#include "systemcore_diag_protocol.h"
#include "systemcore_diag_protocol_internal.h"

#include <string.h>

#include "alerts/alerts_hub.h"
#include "canivore_estimate.h"

// --- Binary value-frame decode -------------------------------------------
// [id, timestamp, type, value] msgpack records, back-to-back -- same shape
// nt4_binary_frame_apply() decodes for the OTHER connection's shared
// table (see nt4/nt4_binary_frame.c), reimplemented here against this
// module's own small table instead (see this file's header comment).

static bool read_uint(const uint8_t *data, size_t len, size_t *pos, uint64_t *out) {
  if (*pos >= len)
    return false;
  const uint8_t b = data[*pos];
  if (b < 0x80) {
    *out = b;
    *pos += 1;
    return true;
  }
  if (b == 0xCC) {
    if (*pos + 2 > len)
      return false;
    *out = data[*pos + 1];
    *pos += 2;
    return true;
  }
  if (b == 0xCD) {
    if (*pos + 3 > len)
      return false;
    *out = ((uint16_t)data[*pos + 1] << 8) | data[*pos + 2];
    *pos += 3;
    return true;
  }
  if (b == 0xCE) {
    if (*pos + 5 > len)
      return false;
    *out = ((uint32_t)data[*pos + 1] << 24) | ((uint32_t)data[*pos + 2] << 16) |
           ((uint32_t)data[*pos + 3] << 8) | data[*pos + 4];
    *pos += 5;
    return true;
  }
  if (b == 0xCF) {
    if (*pos + 9 > len)
      return false;
    uint64_t v = 0;
    for (int k = 0; k < 8; ++k)
      v = (v << 8) | data[*pos + 1 + k];
    *out = v;
    *pos += 9;
    return true;
  }
  return false;
}

static bool read_int(const uint8_t *data, size_t len, size_t *pos, int64_t *out) {
  if (*pos >= len)
    return false;
  const uint8_t b = data[*pos];
  if (b >= 0xE0) {
    *out = (int8_t)b;
    *pos += 1;
    return true;
  }
  if (b == 0xD0) {
    if (*pos + 2 > len)
      return false;
    *out = (int8_t)data[*pos + 1];
    *pos += 2;
    return true;
  }
  if (b == 0xD1) {
    if (*pos + 3 > len)
      return false;
    *out = (int16_t)(((uint16_t)data[*pos + 1] << 8) | data[*pos + 2]);
    *pos += 3;
    return true;
  }
  if (b == 0xD2) {
    if (*pos + 5 > len)
      return false;
    int32_t v = (int32_t)(((uint32_t)data[*pos + 1] << 24) | ((uint32_t)data[*pos + 2] << 16) |
                          ((uint32_t)data[*pos + 3] << 8) | data[*pos + 4]);
    *out = v;
    *pos += 5;
    return true;
  }
  if (b == 0xD3) {
    if (*pos + 9 > len)
      return false;
    uint64_t v = 0;
    for (int k = 0; k < 8; ++k)
      v = (v << 8) | data[*pos + 1 + k];
    *out = (int64_t)v;
    *pos += 9;
    return true;
  }
  uint64_t u;
  if (read_uint(data, len, pos, &u)) {
    *out = (int64_t)u;
    return true;
  }
  return false;
}

static bool skip_value(const uint8_t *data, size_t len, size_t *pos);

static bool read_double(const uint8_t *data, size_t len, size_t *pos, double *out) {
  if (*pos >= len || data[*pos] != 0xCB || *pos + 9 > len)
    return false;
  uint64_t bits = 0;
  for (int k = 0; k < 8; ++k)
    bits = (bits << 8) | data[*pos + 1 + k];
  memcpy(out, &bits, sizeof(bits));
  *pos += 9;
  return true;
}

static bool read_bool(const uint8_t *data, size_t len, size_t *pos, bool *out) {
  if (*pos >= len)
    return false;
  if (data[*pos] == 0xC2) {
    *out = false;
    *pos += 1;
    return true;
  }
  if (data[*pos] == 0xC3) {
    *out = true;
    *pos += 1;
    return true;
  }
  return false;
}

static bool read_str_len(const uint8_t *data, size_t len, size_t *pos, size_t *out_str_len) {
  if (*pos >= len)
    return false;
  const uint8_t b = data[*pos];
  if (b >= 0xA0 && b <= 0xBF) {
    *out_str_len = b & 0x1F;
    *pos += 1;
    return true;
  }
  if (b == 0xD9) {
    if (*pos + 2 > len)
      return false;
    *out_str_len = data[*pos + 1];
    *pos += 2;
    return true;
  }
  if (b == 0xDA) {
    if (*pos + 3 > len)
      return false;
    *out_str_len = ((size_t)data[*pos + 1] << 8) | data[*pos + 2];
    *pos += 3;
    return true;
  }
  return false;
}

static bool read_bin_len(const uint8_t *data, size_t len, size_t *pos, size_t *out_bin_len) {
  if (*pos >= len)
    return false;
  const uint8_t b = data[*pos];
  if (b == 0xC4) {
    if (*pos + 2 > len)
      return false;
    *out_bin_len = data[*pos + 1];
    *pos += 2;
    return true;
  }
  if (b == 0xC5) {
    if (*pos + 3 > len)
      return false;
    *out_bin_len = ((size_t)data[*pos + 1] << 8) | data[*pos + 2];
    *pos += 3;
    return true;
  }
  return false;
}

static bool read_array_header(const uint8_t *data, size_t len, size_t *pos, size_t *out_count) {
  if (*pos >= len)
    return false;
  const uint8_t b = data[*pos];
  if (b >= 0x90 && b <= 0x9F) {
    *out_count = b & 0x0F;
    *pos += 1;
    return true;
  }
  if (b == 0xDC) {
    if (*pos + 3 > len)
      return false;
    *out_count = ((size_t)data[*pos + 1] << 8) | data[*pos + 2];
    *pos += 3;
    return true;
  }
  return false;
}

// Advances *pos past one msgpack value of whatever type it is, without
// storing it -- skips a value this module doesn't recognize/need
// (e.g. an unsupported type tag) while staying in sync for the next record.
static bool skip_value(const uint8_t *data, size_t len, size_t *pos) {
  if (*pos >= len)
    return false;
  const uint8_t b = data[*pos];
  uint64_t dummy_u;
  int64_t dummy_i;
  double dummy_d;
  bool dummy_b;
  size_t n;
  if (b == 0xC0) {
    *pos += 1;
    return true;
  }  // nil
  if (read_bool(data, len, pos, &dummy_b))
    return true;
  if (read_double(data, len, pos, &dummy_d))
    return true;
  if (read_str_len(data, len, pos, &n)) {
    if (*pos + n > len)
      return false;
    *pos += n;
    return true;
  }
  if (read_bin_len(data, len, pos, &n)) {
    if (*pos + n > len)
      return false;
    *pos += n;
    return true;
  }
  if (b < 0x80 || b >= 0xE0 || b == 0xCC || b == 0xCD || b == 0xCE || b == 0xCF)
    return read_uint(data, len, pos, &dummy_u);
  if (b == 0xD0 || b == 0xD1 || b == 0xD2 || b == 0xD3)
    return read_int(data, len, pos, &dummy_i);
  return false;  // genuinely unsupported tag -- caller must stop
}

// A plain scalar value into slot_t's own union -- everything except the
// bigger shapes (string/raw/array/CANBUSINFO) handled by the dedicated
// stores below.
static void store_value(int slot, uint8_t wire_type, const uint8_t *data, size_t len, size_t *pos) {
  slot_t *s = &sysdiag_slots[slot];
  switch (wire_type) {
    case WIRE_BOOLEAN: {
      bool v;
      if (read_bool(data, len, pos, &v)) {
        s->value.b = v;
        s->wire_type = WIRE_BOOLEAN;
        s->valid = true;
      }
      return;
    }
    case WIRE_DOUBLE: {
      double v;
      if (read_double(data, len, pos, &v)) {
        s->value.d = v;
        s->wire_type = WIRE_DOUBLE;
        s->valid = true;
      }
      return;
    }
    case WIRE_INT: {
      int64_t v;
      if (read_int(data, len, pos, &v)) {
        s->value.i = v;
        s->wire_type = WIRE_INT;
        s->valid = true;
      }
      return;
    }
    default:
      return;
  }
}

// Where a string topic's text lives.
bool sysdiag_string_storage(systemcore_diag_topic_t topic, char **dest, size_t *size) {
  switch (topic) {
    case SYSDIAG_EMMC_STATUS:
      *dest = sysdiag_emmc_status;
      *size = sizeof(sysdiag_emmc_status);
      return true;
    case SYSDIAG_OSVER:
      *dest = sysdiag_osver;
      *size = sizeof(sysdiag_osver);
      return true;
    case SYSDIAG_LANGUAGE:
      *dest = sysdiag_language;
      *size = sizeof(sysdiag_language);
      return true;
    case SYSDIAG_FRAMEWORK:
      *dest = sysdiag_framework;
      *size = sizeof(sysdiag_framework);
      return true;
    case SYSDIAG_WPILIB_VERSION:
      *dest = sysdiag_wpilib;
      *size = sizeof(sysdiag_wpilib);
      return true;
    case SYSDIAG_CONSOLE_LINE:
      *dest = sysdiag_console_line;
      *size = sizeof(sysdiag_console_line);
      return true;
    default:
      return false;
  }
}

static void store_string_value(int slot, const uint8_t *data, size_t len, size_t *pos) {
  size_t str_len;
  if (!read_str_len(data, len, pos, &str_len) || *pos + str_len > len)
    return;
  char *dest;
  size_t dest_size;
  if (!sysdiag_string_storage((systemcore_diag_topic_t)slot, &dest, &dest_size)) {
    *pos += str_len;
    return;
  }  // not one of ours -- just stay in sync
  const size_t copy_len = str_len < dest_size - 1 ? str_len : dest_size - 1;
  memcpy(dest, data + *pos, copy_len);
  dest[copy_len] = '\0';
  sysdiag_slots[slot].wire_type = WIRE_STRING;
  sysdiag_slots[slot].valid = true;
  *pos += str_len;  // read_str_len only consumed the length header
}

// SYSDIAG_FAULTS_DATA's raw struct:IOFaults value -- everything else raw
// (CANBUSINFO) has its own decode-on-arrival path below instead.
static void store_faults_raw_value(const uint8_t *data, size_t len, size_t *pos) {
  size_t bin_len;
  if (!read_bin_len(data, len, pos, &bin_len) || *pos + bin_len > len)
    return;
  const size_t copy_len =
      bin_len < sizeof(sysdiag_faults_data) ? bin_len : sizeof(sysdiag_faults_data);
  memcpy(sysdiag_faults_data, data + *pos, copy_len);
  sysdiag_faults_data_len = copy_len;
  sysdiag_slots[SYSDIAG_FAULTS_DATA].wire_type = WIRE_RAW;
  sysdiag_slots[SYSDIAG_FAULTS_DATA].valid = true;
  *pos += bin_len;
}

// A SmartIO channel's raw struct:IOGet: val and rate are its first two little-endian int32s.
static void store_io_raw_value(int slot, const uint8_t *data, size_t len, size_t *pos) {
  size_t bin_len;
  if (!read_bin_len(data, len, pos, &bin_len) || *pos + bin_len > len)
    return;
  if (bin_len >= 8) {
    const uint8_t *p = data + *pos;
    const size_t ch = (size_t)(slot - SYSDIAG_IO0);
    sysdiag_io_val[ch] = (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
                                   ((uint32_t)p[3] << 24));
    sysdiag_io_rate[ch] = (int32_t)((uint32_t)p[4] | ((uint32_t)p[5] << 8) |
                                    ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24));
    sysdiag_slots[slot].wire_type = WIRE_RAW;
    sysdiag_slots[slot].valid = true;
  }
  *pos += bin_len;
}

// Decodes CANBUSINFO's raw value straight out of the WS frame into 5 "fd"
// bools (systemcore_diag_canbusinfo_is_fd(), the same pure/tested helper the
// widget uses) without ever copying the other ~170 bytes/bus of fields
// nothing here reads into persistent storage.
static void store_canbusinfo_fd_flags(const uint8_t *data, size_t len, size_t *pos) {
  size_t bin_len;
  if (!read_bin_len(data, len, pos, &bin_len) || *pos + bin_len > len)
    return;
  memset(sysdiag_canbus_is_fd_known, 0, sizeof(sysdiag_canbus_is_fd_known));
  for (size_t i = 0; i < SYSTEMCORE_DIAG_CAN_BUS_COUNT; ++i) {
    bool is_fd;
    if (systemcore_diag_canbusinfo_is_fd(data + *pos, bin_len, i, &is_fd)) {
      sysdiag_canbus_is_fd[i] = is_fd;
      sysdiag_canbus_is_fd_known[i] = true;
    }
  }
  sysdiag_slots[SYSDIAG_CANBUSINFO].valid = true;
  *pos += bin_len;
}

// Array-valued diagnostic topics aren't a plain scalar type -- the server
// announces them as "double[]" but this module only tracks scalar wire_type
// tags 0/1/2/4/5 (see WIRE_* above).
static bool store_array_value(double *dest, size_t capacity, size_t *stored_count,
                              const uint8_t *data, size_t len, size_t *pos) {
  size_t count;
  if (!read_array_header(data, len, pos, &count))
    return false;
  memset(dest, 0, capacity * sizeof(*dest));
  *stored_count = 0;
  for (size_t k = 0; k < count; ++k) {
    double v;
    if (!read_double(data, len, pos, &v))
      return false;
    if (k < capacity) {
      dest[k] = v;
      *stored_count = k + 1;
    }
  }
  return true;
}

// A little-endian double at p (the struct topics' own byte order, whatever this host's is).
static double le_double(const uint8_t *p) {
  uint64_t bits = 0;
  for (int k = 7; k >= 0; --k)
    bits = (bits << 8) | p[k];
  double d;
  memcpy(&d, &bits, sizeof(d));
  return d;
}

// /imu/data's raw struct:IMUData: the fields the IMU readouts show (see systemcore_diag_imu_t).
static void store_imu_raw_value(const uint8_t *data, size_t len, size_t *pos) {
  enum { kPitchFlat = 10, kRollFlat = 13, kYawFlatWrappedTrimmed = 19, kDoubles = 28 };
  size_t bin_len;
  if (!read_bin_len(data, len, pos, &bin_len) || *pos + bin_len > len)
    return;
  if (bin_len >= kDoubles * 8) {
    const uint8_t *p = data + *pos;
    for (int k = 0; k < 3; ++k) {
      sysdiag_imu.accel[k] = (float)le_double(p + 8 * k);
      sysdiag_imu.gyro[k] = (float)le_double(p + 8 * (3 + k));
    }
    sysdiag_imu.pitch = (float)le_double(p + 8 * kPitchFlat);
    sysdiag_imu.roll = (float)le_double(p + 8 * kRollFlat);
    sysdiag_imu.yaw = (float)le_double(p + 8 * kYawFlatWrappedTrimmed);
    sysdiag_slots[SYSDIAG_IMU_DATA].wire_type = WIRE_RAW;
    sysdiag_slots[SYSDIAG_IMU_DATA].valid = true;
  }
  *pos += bin_len;
}

// /diagnostics/<iface>: [rx bytes, tx bytes, rx packets, tx packets, 4 counters, rx kbps, tx kbps].
static void store_net_value(int slot, const uint8_t *data, size_t len, size_t *pos) {
  size_t count;
  if (!read_array_header(data, len, pos, &count))
    return;
  double v[10] = {0};
  for (size_t k = 0; k < count; ++k) {
    double d;
    if (!read_double(data, len, pos, &d))
      return;
    if (k < 10)
      v[k] = d;
  }
  if (count < 10)
    return;
  systemcore_diag_net_t *n =
      &sysdiag_net[slot == SYSDIAG_NET_WLAN0 ? SYSDIAG_IFACE_WLAN0 : SYSDIAG_IFACE_ETH0];
  n->rx_bytes = v[0];
  n->tx_bytes = v[1];
  n->rx_kbps = (float)v[8];
  n->tx_kbps = (float)v[9];
  sysdiag_slots[slot].valid = true;
}

static void store_can_fps_value(const uint8_t *data, size_t len, size_t *pos) {
  size_t count;
  if (!read_array_header(data, len, pos, &count))
    return;
  size_t kept = 0;
  for (size_t k = 0; k < count; ++k) {
    double d;
    if (!read_double(data, len, pos, &d))
      return;
    if (k < SYSTEMCORE_DIAG_CAN_BUS_COUNT) {
      sysdiag_can_fps[k] = (float)d;
      kept = k + 1;
    }
  }
  sysdiag_can_fps_count = kept;
  sysdiag_slots[SYSDIAG_CANBUSFPS].valid = kept > 0;
}

// A counter as a 32-bit value; only differences between two of them are ever used.
static uint32_t counter32(double d) {
  return d >= 0.0 && d < 1.8e19 ? (uint32_t)(uint64_t)d : 0u;
}

// /diagnostics/can<n>, the same layout as store_net_value()'s: [rx bytes, tx bytes, rx packets, tx packets,
// 4 error and drop counters, rx kbps, tx kbps]. The deltas against the previous update, over the interval
// they span (recovered from the byte deltas and the hub's own rates, so no clock is needed), become the
// frame rate and the utilization estimate (canivore_estimate.h).
static void store_canivore_value(int slot, const uint8_t *data, size_t len, size_t *pos) {
  size_t count;
  if (!read_array_header(data, len, pos, &count))
    return;
  double v[10] = {0};
  for (size_t k = 0; k < count; ++k) {
    double d;
    if (!read_double(data, len, pos, &d))
      return;
    if (k < 10)
      v[k] = d;
  }
  if (count < 10)
    return;
  const size_t n = (size_t)(slot - SYSDIAG_CANIVORE_FIRST);
  systemcore_diag_canivore_t *c = &sysdiag_canivore[n];
  canivore_prev_t *prev = &sysdiag_canivore_prev[n];

  const uint32_t rx_bytes = counter32(v[0]), tx_bytes = counter32(v[1]);
  const uint32_t rx_packets = counter32(v[2]), tx_packets = counter32(v[3]);
  const uint32_t errors = counter32(v[4]) + counter32(v[5]) + counter32(v[6]) + counter32(v[7]);
  if (prev->have) {
    const uint32_t d_bytes = (rx_bytes - prev->rx_bytes) + (tx_bytes - prev->tx_bytes);
    const uint32_t d_frames = (rx_packets - prev->rx_packets) + (tx_packets - prev->tx_packets);
    const double kbps = v[8] + v[9];
    if (d_bytes == 0 && d_frames == 0) {
      c->util_known = true;  // nothing moved: an idle bus, however long the interval
      c->util_hundredths_percent = 0;
      c->fps = 0;
    } else if (kbps > 0.001 && d_bytes > 0) {
      const double seconds = (double)d_bytes * 8.0 / (kbps * 1000.0);
      const double fps = (double)d_frames / seconds + 0.5;
      c->util_known = true;
      c->util_hundredths_percent = canivore_utilization_hundredths(d_frames, d_bytes, seconds);
      c->fps = fps >= 65535.0 ? 65535u : (uint16_t)fps;
    }  // else: frames without bytes or a rate: keep what was there rather than guess
    if (errors != prev->errors)
      c->error_seq++;
  }
  prev->rx_bytes = rx_bytes;
  prev->tx_bytes = tx_bytes;
  prev->rx_packets = rx_packets;
  prev->tx_packets = tx_packets;
  prev->errors = errors;
  prev->have = true;
  sysdiag_slots[slot].valid = true;
}

// A protobuf varint at data[*pos].
static bool proto_varint(const uint8_t *data, size_t len, size_t *pos, uint64_t *out) {
  uint64_t v = 0;
  for (int shift = 0; shift < 64 && *pos < len; shift += 7) {
    const uint8_t b = data[(*pos)++];
    v |= (uint64_t)(b & 0x7F) << shift;
    if (!(b & 0x80)) {
      *out = v;
      return true;
    }
  }
  return false;
}

bool systemcore_diag_decode_console_proto(const uint8_t *data, size_t len, bool has_error_fields,
                                          systemcore_diag_console_info_t *out) {
  if (out == NULL || (data == NULL && len > 0))
    return false;
  memset(out, 0, sizeof(*out));
  size_t pos = 0;
  while (pos < len) {
    uint64_t tag;
    if (!proto_varint(data, len, &pos, &tag))
      return false;
    const uint32_t field = (uint32_t)(tag >> 3);
    const uint32_t wire = (uint32_t)(tag & 7);
    if (wire == 0) {
      uint64_t v;
      if (!proto_varint(data, len, &pos, &v))
        return false;
      if (has_error_fields && field == 1) {
        out->is_error = v != 0;
      } else if (has_error_fields && field == 2) {
        out->code = (int32_t)((uint32_t)(v >> 1) ^ (uint32_t)(-(int32_t)(v & 1)));  // sint32
      }
    } else if (wire == 2) {
      uint64_t n;
      if (!proto_varint(data, len, &pos, &n) || n > len - pos)
        return false;
      if (field == 3) {  // Details
        const size_t copy = n < SYSTEMCORE_DIAG_CONSOLE_TEXT_MAX - 1
                                ? (size_t)n
                                : SYSTEMCORE_DIAG_CONSOLE_TEXT_MAX - 1;
        memcpy(out->text, data + pos, copy);
        out->text[copy] = '\0';
      }
      pos += (size_t)n;
    } else if (wire == 1) {
      if (len - pos < 8)
        return false;
      pos += 8;
    } else if (wire == 5) {
      if (len - pos < 4)
        return false;
      pos += 4;
    } else {
      return false;
    }
  }
  return true;
}

static void store_console_proto_value(int slot, const uint8_t *data, size_t len, size_t *pos) {
  size_t bin_len;
  if (!read_bin_len(data, len, pos, &bin_len) || *pos + bin_len > len)
    return;
  systemcore_diag_console_info_t *dest =
      slot == SYSDIAG_ERROR_INFO ? &sysdiag_error_info : &sysdiag_crash_info;
  if (systemcore_diag_decode_console_proto(data + *pos, bin_len, slot == SYSDIAG_ERROR_INFO,
                                           dest)) {
    sysdiag_slots[slot].wire_type = WIRE_RAW;
    sysdiag_slots[slot].valid = true;
  }
  *pos += bin_len;
}

static int slot_for_id(uint32_t id) {
  for (size_t i = 0; i < SYSDIAG_TOPIC_COUNT; ++i) {
    if (sysdiag_slots[i].id >= 0 && (uint32_t)sysdiag_slots[i].id == id) {
      return (int)i;
    }
  }
  return -1;
}

// One value record of an alert topic (alerts_hub.h): the `active` int or the `text` string. Either way
// the value is consumed, so the next record stays in sync; false only if the record is truncated.
static bool store_alert_value(uint32_t id, uint8_t type, const uint8_t *data, size_t len,
                              size_t *pos) {
  if (type == WIRE_INT) {
    int64_t value;
    if (!read_int(data, len, pos, &value))
      return false;
    alerts_hub_set_active(id, value);
    return true;
  }
  if (type == WIRE_STRING) {
    size_t text_len;
    if (!read_str_len(data, len, pos, &text_len) || *pos + text_len > len)
      return false;
    alerts_hub_set_text(id, (const char *)data + *pos, text_len);
    *pos += text_len;
    return true;
  }
  return skip_value(data, len, pos);  // retyped by the hub: dropped, not decoded as the wrong shape
}

void systemcore_diag_protocol_ingest_binary_frame(const uint8_t *data, size_t len) {
  size_t pos = 0;
  while (pos < len) {
    size_t array_count;
    if (!read_array_header(data, len, &pos, &array_count) || array_count != 4) {
      return;  // not a [id, ts, type, value] record -- stop rather than misparse
    }
    uint64_t id_u, ts_u, type_u;
    if (!read_uint(data, len, &pos, &id_u))
      return;
    if (!read_uint(data, len, &pos, &ts_u))
      return;
    (void)ts_u;
    if (!read_uint(data, len, &pos, &type_u))
      return;

    const int slot = slot_for_id((uint32_t)id_u);
    if (slot < 0) {
      if (alerts_hub_has_id((uint32_t)id_u)) {
        if (!store_alert_value((uint32_t)id_u, (uint8_t)type_u, data, len, &pos))
          return;
        continue;
      }
      // Not one of ours -- still have to consume the value to stay in sync
      // with whatever record follows.
      if (!skip_value(data, len, &pos))
        return;
      continue;
    }
    if ((uint8_t)type_u != kSystemcoreDiagExpectedWireType[slot]) {
      if (slot >= SYSDIAG_CORE_TOPIC_COUNT) {
        // A retyped on-demand topic is dropped rather than decoded as the wrong shape.
        if (!skip_value(data, len, &pos))
          return;
        continue;
      }
      sysdiag_type_mismatch_mask |= (uint32_t)(1u << slot);
    }
    switch (slot) {
      case SYSDIAG_CANBUSUTIL:
        sysdiag_slots[slot].valid = store_array_value(
            sysdiag_canbusutil,
            SYSTEMCORE_DIAG_CAN_BUS_COUNT * SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS,
            &sysdiag_canbusutil_count, data, len, &pos);
        break;
      case SYSDIAG_CANBUSHEALTH:
        sysdiag_slots[slot].valid =
            store_array_value(sysdiag_canbushealth, SYSTEMCORE_DIAG_CAN_BUS_COUNT,
                              &sysdiag_canbushealth_count, data, len, &pos);
        break;
      case SYSDIAG_CANBUSINFO:
        store_canbusinfo_fd_flags(data, len, &pos);
        break;
      case SYSDIAG_EMMC_STATUS:
      case SYSDIAG_OSVER:
        store_string_value(slot, data, len, &pos);
        break;
      case SYSDIAG_FAULTS_DATA:
        store_faults_raw_value(data, len, &pos);
        break;
      case SYSDIAG_IO0:
      case SYSDIAG_IO1:
      case SYSDIAG_IO2:
      case SYSDIAG_IO3:
      case SYSDIAG_IO4:
      case SYSDIAG_IO5:
        store_io_raw_value(slot, data, len, &pos);
        break;
      case SYSDIAG_IMU_DATA:
        store_imu_raw_value(data, len, &pos);
        break;
      case SYSDIAG_NET_WLAN0:
      case SYSDIAG_NET_ETH0:
        store_net_value(slot, data, len, &pos);
        break;
      case SYSDIAG_CANBUSFPS:
        store_can_fps_value(data, len, &pos);
        break;
      case SYSDIAG_CANIVORE_FIRST + 0:
      case SYSDIAG_CANIVORE_FIRST + 1:
      case SYSDIAG_CANIVORE_FIRST + 2:
      case SYSDIAG_CANIVORE_FIRST + 3:
      case SYSDIAG_CANIVORE_FIRST + 4:
      case SYSDIAG_CANIVORE_FIRST + 5:
      case SYSDIAG_CANIVORE_FIRST + 6:
      case SYSDIAG_CANIVORE_FIRST + 7:
        store_canivore_value(slot, data, len, &pos);
        break;
      case SYSDIAG_LANGUAGE:
      case SYSDIAG_FRAMEWORK:
      case SYSDIAG_WPILIB_VERSION:
      case SYSDIAG_CONSOLE_LINE:
        store_string_value(slot, data, len, &pos);
        break;
      case SYSDIAG_ERROR_INFO:
      case SYSDIAG_CRASH_INFO:
        store_console_proto_value(slot, data, len, &pos);
        break;
      default:
        store_value(slot, (uint8_t)type_u, data, len, &pos);
        break;
    }
  }
}
