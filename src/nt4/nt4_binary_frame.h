#pragma once

// Decodes a NT4 WebSocket binary frame: a back-to-back sequence of
// MessagePack 4-element arrays `[id, timestamp, type, value]`, one per
// updated topic, and applies each value to the topic table.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t values_applied;
  uint32_t unknown_topic_ids;
  uint32_t parser_errors;
  // Bad records since the current nt4_binary_frame_apply*() call began; throttles their log
  // lines per call (reset there, unlike the accumulating counters).
  uint32_t bad_records_this_call;
  // A string or raw value too long for the topic table (over
  // NT4_STRING_VALUE_MAX): dropped on its own, the rest of the frame applied.
  uint32_t oversize_values;
  // A value of a type this client has no decoder for (float, numeric
  // arrays, ...): stepped over, the rest of the frame applied.
  uint32_t unsupported_values;

  // Set true (and reset to false at the start of every
  // nt4_binary_frame_apply() call, unlike the accumulating counters
  // above) when this call decoded an NT4.1 clock-sync pong -- a record
  // with topic id -1, echoing a value the caller's own ping (see
  // nt4/nt4_clock_sync.h) previously sent. If true, clock_sync_server_time_us
  // (the record's own timestamp field) and clock_sync_echoed_local_time_us
  // (the record's decoded int value) are valid; a caller that cares about
  // clock sync should pass both, plus its own current local time, to
  // nt4_clock_sync_on_pong() right after this call returns.
  bool clock_sync_pong_seen;
  uint64_t clock_sync_server_time_us;
  int64_t clock_sync_echoed_local_time_us;
} nt4_binary_frame_stats_t;

typedef enum {
  NT4_BINARY_FRAME_COMPLETE,   // every byte was a whole record
  NT4_BINARY_FRAME_PARTIAL,    // stopped at a record cut off by the end of data
  NT4_BINARY_FRAME_MALFORMED,  // stopped at bytes that are not a record at all
} nt4_binary_frame_result_t;

// Names one topic whose string[] value is kept whole (within the NT4_OPTION_LIST_* limits of
// nt4_topics.h), as a "<base>/options" list is, rather than filtered to its
// NT4_STRING_ARRAY_KEEP_PREFIX elements: an application's own list. The string is borrowed and must
// outlive the registration; NULL removes it. One registration at a time.
void nt4_binary_frame_keep_whole(const char *name);

// Processes every record in data[0, len), accumulating into *stats
// (fields are only ever incremented, never reset -- callers own the
// lifetime of the counters). Each record's extent is found before it is
// decoded, so one record's problem costs only that record: a value for an
// unknown id (unknown_topic_ids), a value too long to keep
// (oversize_values), a type with no decoder (unsupported_values) or a record
// whose fields are the wrong kind (parser_errors) never drops the records
// after it. Only bytes that are not msgpack at all stop the frame.
//
// Returns false if any parser error occurred (including a cut-off last
// record); everything decodable was still applied.
bool nt4_binary_frame_apply(const uint8_t *data, size_t len, nt4_binary_frame_stats_t *stats);

// The streaming form, for a frame that arrives in pieces (larger than the
// receive buffer): decodes the whole records at the front of data[0, len)
// and returns how many bytes they took. *result says why it stopped:
// COMPLETE (consumed everything), PARTIAL (the next record is not all here
// yet: keep the returned tail and call again with more bytes) or MALFORMED
// (the bytes at the returned offset are not a record; counted as a parser
// error).
size_t nt4_binary_frame_apply_prefix(const uint8_t *data, size_t len,
                                     nt4_binary_frame_stats_t *stats,
                                     nt4_binary_frame_result_t *result);

#ifdef __cplusplus
}
#endif
