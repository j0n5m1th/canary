#include "nt4_binary_frame.h"

#include <stdint.h>
#include <string.h>

#include "debug_log.h"
#include "identity/device_identity.h"
#include "nt4_msgpack.h"
#include "nt4_router.h"
#include "nt4_topic_names.h"
#include "nt4_topics.h"

// True if topic id's string[] is kept whole (within the NT4_OPTION_LIST_* limits) instead of
// filtered to "mjpg:" elements: a Selectable's option list (its name ends in
// NT4_OPTION_LIST_NAME_SUFFIX, "/options") or NT4_EXCLUDED_PAGES_TOPIC. Done here, in
// flash-resident code, rather than as a topic-table function (nt4_topics.c runs from SRAM,
// which is nearly full).
static bool keeps_every_element(uint32_t id) {
  const char *name = nt4_topics_name_of_id(id);
  if (name == NULL) {
    return false;
  }
  // The common list and each Board's own (identity/device_identity.h).
  if (strcmp(name, NT4_EXCLUDED_PAGES_TOPIC) == 0 ||
      strcmp(name, device_topic(DEVICE_TOPIC_EXCLUDED_PAGES)) == 0) {
    return true;
  }
  static const char kSuffix[] = NT4_OPTION_LIST_NAME_SUFFIX;
  const size_t suffix_len = sizeof(kSuffix) - 1;
  const size_t name_len = strlen(name);
  return name_len > suffix_len && memcmp(name + name_len - suffix_len, kSuffix, suffix_len) == 0;
}

// Logs on the 1st, 2nd, 4th, 8th, ... occurrence only: these can arrive by
// the hundred thousand (see the unknown-id note below).
static bool is_power_of_two(uint32_t count) {
  return count != 0 && (count & (count - 1)) == 0;
}

// A record that failed to decode: the caller counts it in parser_errors (after this line), and only
// the 1st, 2nd, 4th, ... is logged, as a trace line. A frame of bad records must not block on one
// 8 ms line each. fmt needs at least one argument; the running count is appended.
#define LOG_BAD_RECORD(stats, fmt, ...)                                   \
  do {                                                                    \
    if (is_power_of_two(++(stats)->bad_records_this_call)) {              \
      debug_log_trace_linef(fmt " (%lu so far)", __VA_ARGS__,             \
                            (unsigned long)((stats)->parser_errors + 1)); \
    }                                                                     \
  } while (0)

// Decodes and applies one record, data[pos, end), whose extent was already
// checked by nt4_msgpack_skip(). Returns false (counted as a parser error) if
// its fields are not what NT4 says they must be; the caller then carries on
// with the next record, since it knows where this one ends.
static bool apply_record(const uint8_t *data, size_t end, size_t pos,
                         nt4_binary_frame_stats_t *stats) {
  const size_t record_pos = pos;
  ++pos;  // the 0x94 marker, checked by the caller

  // id is read signed, not unsigned: every real topic id is
  // non-negative (identical to before for those), but NT4.1 reserves
  // id -1 for the clock-sync ping/pong exchange (see
  // nt4/nt4_clock_sync.h) -- msgpack encodes -1 as a negative fixint
  // (0xFF), which nt4_msgpack_read_uint() can't parse at all (it only
  // recognizes non-negative markers).
  int64_t id = 0;
  uint64_t timestamp = 0;
  uint64_t type = 0;
  if (!nt4_msgpack_read_int(data, end, &pos, &id) ||
      !nt4_msgpack_read_uint(data, end, &pos, &timestamp) ||
      !nt4_msgpack_read_uint(data, end, &pos, &type)) {
    LOG_BAD_RECORD(stats, "[NT4] binary frame: failed to read id/timestamp/type header at pos %zu",
                   record_pos);
    return false;
  }
  const bool is_clock_sync = (id == -1);
  // Only -1 (clock sync) and 0..UINT32_MAX are meaningful ids. Truncating
  // anything else to 32 bits would alias another topic's id (-2, or
  // 2^32+k for k), so such a record is decoded (to stay in sync) but never
  // applied; it counts as an unknown id.
  const bool id_ok = id >= 0 && id <= (int64_t)UINT32_MAX;
  const uint32_t uid = id_ok ? (uint32_t)id : 0;

  // Every record in a binary frame carries this same timestamp ahead
  // of its type-specific payload below -- the ORIGINAL publisher's own
  // clock (e.g. a robot's FPGA time for CTRE swerve telemetry), not
  // this board's or the server's. When lag diagnostics are enabled,
  // record it separately rather than threading it through every
  // nt4_topics_set_*() call below; it measures whether this board's
  // receive cadence keeps pace with the source. Not called for the
  // id=-1 clock-sync record -- it isn't a real topic, and its own
  // timestamp field means something different (the server's local
  // time, handled below instead).
#if NT4_TOPIC_AGE_TRACKING
  if (id_ok) {
    nt4_topics_set_source_timestamp_us(uid, timestamp);
  }
#endif

  // A topic another module claimed at announce (nt4_router.h) gets its value
  // straight from here: a string in place, at any length the record has, since
  // it never goes through the topic table's 128-byte values.
  const nt4_router_t *router = nt4_router_get();
  if (id_ok && router != NULL && router->owns(uid)) {
    if (type == NT4_VALUE_STRING) {
      const char *text = NULL;
      size_t text_len = 0;
      if (!nt4_msgpack_read_string_view(data, end, &pos, &text, &text_len)) {
        LOG_BAD_RECORD(stats, "[NT4] binary frame: id=%lu type=string decode failed",
                       (unsigned long)id);
        return false;
      }
      router->string_value(uid, text, text_len);
    } else {
      router->other_value(uid, type);  // the record's extent is already known
    }
    ++stats->values_applied;
    return true;
  }

  bool applied = false;
  switch (type) {
    case NT4_VALUE_BOOLEAN: {
      if (pos >= end || (data[pos] != 0xC2 && data[pos] != 0xC3)) {
        LOG_BAD_RECORD(stats, "[NT4] binary frame: id=%lu type=bool bad marker 0x%02x",
                       (unsigned long)id, pos < end ? data[pos] : 0);
        return false;
      }
      const bool value = data[pos++] == 0xC3;
      applied = id_ok && nt4_topics_set_bool(uid, value);
      break;
    }
    case NT4_VALUE_DOUBLE: {
      double value = 0;
      if (!nt4_msgpack_read_double(data, end, &pos, &value)) {
        LOG_BAD_RECORD(stats, "[NT4] binary frame: id=%lu type=double decode failed",
                       (unsigned long)id);
        return false;
      }
      applied = id_ok && nt4_topics_set_double(uid, value);
      break;
    }
    case NT4_VALUE_INT: {
      int64_t value = 0;
      if (!nt4_msgpack_read_int(data, end, &pos, &value)) {
        LOG_BAD_RECORD(stats, "[NT4] binary frame: id=%lu type=int decode failed",
                       (unsigned long)id);
        return false;
      }
      if (is_clock_sync) {
        // A clock-sync pong (see nt4/nt4_clock_sync.h): timestamp above
        // is the server's own local time, value is this client's local
        // time as of whichever ping it's echoing -- reported through
        // *stats rather than calling nt4_clock_sync_on_pong()
        // directly, since that needs this client's *current* local
        // time (for the round-trip measurement), which this pure
        // parsing function has no clock to read (see nt4_clock_sync.h's
        // own comment on why every one of its functions takes time as
        // a parameter instead).
        stats->clock_sync_pong_seen = true;
        stats->clock_sync_server_time_us = timestamp;
        stats->clock_sync_echoed_local_time_us = value;
        return true;  // not a real topic -- not an unknown id either.
      }
      applied = id_ok && nt4_topics_set_int(uid, value);
      break;
    }
    case NT4_VALUE_STRING: {
      // Read in place: no copy, so no size cap here. A string too long for
      // the topic table (NT4_STRING_VALUE_MAX) is dropped on its own; the
      // later records in the frame are still applied.
      const char *text = NULL;
      size_t text_len = 0;
      if (!nt4_msgpack_read_string_view(data, end, &pos, &text, &text_len)) {
        LOG_BAD_RECORD(stats, "[NT4] binary frame: id=%lu type=string decode failed",
                       (unsigned long)id);
        return false;
      }
      // Stored as a C string, so text after an embedded NUL was never kept.
      const char *nul = text_len != 0 ? memchr(text, '\0', text_len) : NULL;
      if (nul != NULL) {
        text_len = (size_t)(nul - text);
      }
      if (text_len >= NT4_STRING_VALUE_MAX) {
        ++stats->oversize_values;
        if (is_power_of_two(stats->oversize_values)) {
          debug_log_trace_linef("[NT4] string id=%lu: %u bytes, too long to keep (%lu so far)",
                                (unsigned long)id, (unsigned)text_len,
                                (unsigned long)stats->oversize_values);
        }
        return true;
      }
      applied = id_ok && nt4_topics_set_string(uid, text, text_len);
      break;
    }
    case NT4_VALUE_RAW: {  // arbitrary binary, e.g. a WPILib struct-encoded
                           // value such as CTRE swerve telemetry's Pose2d.
      const uint8_t *bytes = NULL;
      size_t raw_len = 0;
      if (!nt4_msgpack_read_raw_view(data, end, &pos, &bytes, &raw_len)) {
        LOG_BAD_RECORD(stats, "[NT4] binary frame: id=%lu type=raw decode failed (marker 0x%02x)",
                       (unsigned long)id, pos < end ? data[pos] : 0);
        return false;
      }
      if (raw_len > NT4_STRING_VALUE_MAX) {
        ++stats->oversize_values;
        if (is_power_of_two(stats->oversize_values)) {
          debug_log_trace_linef("[NT4] raw id=%lu: %u bytes, too long to keep (%lu so far)",
                                (unsigned long)id, (unsigned)raw_len,
                                (unsigned long)stats->oversize_values);
        }
        return true;
      }
      applied = id_ok && nt4_topics_set_raw(uid, bytes, raw_len);
      break;
    }
    case NT4_VALUE_STRING_ARRAY: {  // string[] -- e.g. WPILib
                                    // CameraServer's
                                    // "/CameraPublisher/<name>/streams".
      uint8_t buf[NT4_STRING_ARRAY_ENTRY_MAX];
      size_t element_count = 0;
      size_t total_len = 0;
      size_t dropped = 0;
      if (id_ok && keeps_every_element(uid)) {
        // A Selectable's "<base>/options", or the excluded pages: keep every element
        // within the NT4_OPTION_LIST_* limits (16 x 31 bytes), drop the rest.
        if (!nt4_msgpack_read_string_array_keep_fitting(
                data, end, &pos, buf, sizeof(buf), NT4_OPTION_LIST_MAX_ELEMENTS,
                NT4_OPTION_LIST_MAX_ELEMENT_LEN, &element_count, &total_len, &dropped)) {
          LOG_BAD_RECORD(stats, "[NT4] binary frame: id=%lu type=string[] decode failed",
                         (unsigned long)id);
          return false;
        }
        if (dropped != 0) {
          debug_log_trace_linef(
              "[NT4] string[] id=%lu: %u entries dropped (over 16 or over 31 bytes)",
              (unsigned long)id, (unsigned)dropped);
        }
        applied = nt4_topics_set_string_array(uid, buf, total_len, element_count);
        break;
      }
      // Retention policy: keep only "mjpg:" elements (see
      // NT4_STRING_ARRAY_KEEP_PREFIX). Anything else, or anything that
      // does not fit, is consumed and dropped without failing the frame.
      if (!nt4_msgpack_read_string_array_keep_prefix(
              data, end, &pos, buf, NT4_STRING_ARRAY_VALUE_MAX, NT4_STRING_ARRAY_MAX_ELEMENTS,
              NT4_STRING_ARRAY_KEEP_PREFIX, &element_count, &total_len, &dropped)) {
        LOG_BAD_RECORD(stats, "[NT4] binary frame: id=%lu type=string[] decode failed",
                       (unsigned long)id);
        return false;
      }
      if (dropped != 0) {
        debug_log_trace_linef("[NT4] string[] id=%lu: %u mjpg entries did not fit, dropped",
                              (unsigned long)id, (unsigned)dropped);
      }
      applied = id_ok && nt4_topics_set_string_array(uid, buf, total_len, element_count);
      break;
    }
    default:
      // A type this client has no decoder for (float, int[], double[], ...).
      // The record's extent is already known, so it is simply stepped over
      // and the rest of the frame still applies. Its tag is logged because
      // an unsupported type is the usual cause of a "topic doesn't update"
      // report.
      ++stats->unsupported_values;
      if (is_power_of_two(stats->unsupported_values)) {
        debug_log_trace_linef("[NT4] id=%lu has unsupported type=%lu, skipped (%lu so far)",
                              (unsigned long)id, (unsigned long)type,
                              (unsigned long)stats->unsupported_values);
      }
      return true;
  }

  if (applied) {
    ++stats->values_applied;
  } else {
    ++stats->unknown_topic_ids;
    // Decoded fine, but no announced topic in the table currently maps
    // to this id -- e.g. a value for an id whose announce hasn't been
    // processed yet, or one left over from before an id reassignment.
    // Visible here (id + the type tag it actually arrived as) because
    // this is exactly the bucket a misrouted/orphaned update falls
    // into invisibly otherwise.
    //
    // Only on the 1st, 2nd, 4th, 8th, ... such value, with the running
    // count. Logging every one (it once did) is unbounded: with the topic
    // table full, every value for a dropped topic lands here -- 288k in
    // one 55 s flood test -- and each line was also republished over NT4,
    // while the flood crowded everything else out of the UDP log queue.
    // (It is a trace line now: UDP only.)
    if (is_power_of_two(stats->unknown_topic_ids)) {
      debug_log_trace_linef(
          "[NT4] value for unrecognized id=%lu arrived as type=%lu (discarded; %lu so far)\n",
          (unsigned long)id, (unsigned long)type, (unsigned long)stats->unknown_topic_ids);
    }
  }
  return true;
}

size_t nt4_binary_frame_apply_prefix(const uint8_t *data, size_t len,
                                     nt4_binary_frame_stats_t *stats,
                                     nt4_binary_frame_result_t *result) {
  stats->clock_sync_pong_seen = false;
  stats->bad_records_this_call = 0;

  size_t pos = 0;
  while (pos < len) {
    if (data[pos] != 0x94 /* fixarray of length 4 */) {
      LOG_BAD_RECORD(stats, "[NT4] binary frame: bad record marker 0x%02x at pos %zu", data[pos],
                     pos);
      ++stats->parser_errors;
      *result = NT4_BINARY_FRAME_MALFORMED;
      return pos;
    }
    // Find where the record ends before decoding it, so that a value this
    // client cannot (or will not) keep costs only its own record.
    size_t end = pos;
    const nt4_msgpack_skip_result_t extent = nt4_msgpack_skip(data, len, &end);
    if (extent == NT4_MSGPACK_SKIP_TRUNCATED) {
      *result = NT4_BINARY_FRAME_PARTIAL;
      return pos;
    }
    if (extent == NT4_MSGPACK_SKIP_MALFORMED) {
      LOG_BAD_RECORD(stats, "[NT4] binary frame: malformed record at pos %zu", pos);
      ++stats->parser_errors;
      *result = NT4_BINARY_FRAME_MALFORMED;
      return pos;
    }
    if (!apply_record(data, end, pos, stats)) {
      ++stats->parser_errors;
    }
    pos = end;
  }
  *result = NT4_BINARY_FRAME_COMPLETE;
  return pos;
}

bool nt4_binary_frame_apply(const uint8_t *data, size_t len, nt4_binary_frame_stats_t *stats) {
  const uint32_t errors_before = stats->parser_errors;
  nt4_binary_frame_result_t result;
  (void)nt4_binary_frame_apply_prefix(data, len, stats, &result);
  if (result == NT4_BINARY_FRAME_PARTIAL) {
    // A whole frame was handed over, so a cut-off last record is malformed.
    LOG_BAD_RECORD(stats, "[NT4] binary frame: truncated record of %zu bytes in all", len);
    ++stats->parser_errors;
  }
  return stats->parser_errors == errors_before;
}
