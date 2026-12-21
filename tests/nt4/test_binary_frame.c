#include "nt4_binary_frame.h"

#include <stdio.h>
#include <string.h>

#include "debug_log.h"
#include "nt4_msgpack.h"
#include "nt4_topics.h"
#include "unity.h"

void setUp(void) {
  nt4_topics_reset();
}
void tearDown(void) {}

static nt4_binary_frame_stats_t zero_stats(void) {
  nt4_binary_frame_stats_t stats = {0};
  return stats;
}

// The unrecognized-id line is a trace line (UDP only), so it is counted at the transport.
static int s_trace_lines = 0;
static void count_trace_line(const char *line, size_t len) {
  (void)line;
  (void)len;
  ++s_trace_lines;
}

static void test_decodes_bool_record(void) {
  nt4_topics_announce(1, "/FMSInfo/IsRedAlliance", "boolean");
  // [id=1, ts=0, type=0(bool), value=true]
  const uint8_t data[] = {0x94, 0x01, 0x00, 0x00, 0xC3};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);

  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/FMSInfo/IsRedAlliance", &value));
  TEST_ASSERT_TRUE(value);
}

static void test_decodes_int_record(void) {
  nt4_topics_announce(2, "/FMSInfo/StationNumber", "int");
  // [id=2, ts=0, type=2(int), value=3]
  const uint8_t data[] = {0x94, 0x02, 0x00, 0x02, 0x03};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));

  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/FMSInfo/StationNumber", &value));
  TEST_ASSERT_EQUAL_INT64(3, value);
}

static void test_decodes_double_record(void) {
  nt4_topics_announce(3, "/x", "double");
  // [id=3, ts=0, type=1(double), value=3.5]
  const uint8_t data[] = {0x94, 0x03, 0x00, 0x01, 0xCB, 0x40, 0x0C,
                          0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));

  double value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_double("/x", &value));
  TEST_ASSERT_EQUAL_DOUBLE(3.5, value);
}

static void test_decodes_string_record(void) {
  nt4_topics_announce(4, "/FMSInfo/GameData", "string");
  // [id=4, ts=0, type=4(string), value="REKIL" (fixstr)]
  const uint8_t data[] = {0x94, 0x04, 0x00, 0x04, 0xA5, 'R', 'E', 'K', 'I', 'L'};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));

  char out[16];
  TEST_ASSERT_TRUE(nt4_topics_get_string("/FMSInfo/GameData", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("REKIL", out);
}

static void test_decodes_raw_record(void) {
  nt4_topics_announce(5, "/DriveState/Pose", "struct:Pose2d");
  // [id=5, ts=0, type=5(raw), value=bin8[0xAA,0xBB,0xCC]]
  const uint8_t data[] = {0x94, 0x05, 0x00, 0x05, 0xC4, 0x03, 0xAA, 0xBB, 0xCC};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);

  uint8_t out[16];
  size_t out_len = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_raw("/DriveState/Pose", out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(3, out_len);
  TEST_ASSERT_EQUAL_UINT8(0xAA, out[0]);
  TEST_ASSERT_EQUAL_UINT8(0xBB, out[1]);
  TEST_ASSERT_EQUAL_UINT8(0xCC, out[2]);
}

// NT4.1's "string[]" tag (20) -- WPILib CameraServer's
// "/CameraPublisher/<name>/streams", confirmed against a real pyntcore
// server (see the cameras-tier plan).
static void test_decodes_string_array_record(void) {
  nt4_topics_announce(6, "/CameraPublisher/TestCam/streams", "string[]");
  // [id=6, ts=0, type=20(string[]), value=fixarray(1)["mjpg:http://a/"]]
  const uint8_t data[] = {0x94, 0x06, 0x00, 0x14, 0x91, 0xAE, 'm', 'j', 'p', 'g',
                          ':',  'h',  't',  't',  'p',  ':',  '/', '/', 'a', '/'};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);

  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/CameraPublisher/TestCam/streams", &count));
  TEST_ASSERT_EQUAL_size_t(1, count);
  char out[32];
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_element("/CameraPublisher/TestCam/streams", 0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("mjpg:http://a/", out);
}

// An array with more elements than this client keeps room for is consumed
// and its non-"mjpg:" elements dropped (retention policy), without aborting
// the frame: a following record in the same frame still applies.
// BEHAVIOR: CAM-DISC-012
static void test_oversized_non_mjpg_string_array_is_skipped_not_fatal(void) {
  nt4_topics_announce(1, "/a/streams", "string[]");
  nt4_topics_announce(2, "/b", "int");
  // array16(17) of empty strings -- 17 > NT4_STRING_ARRAY_MAX_ELEMENTS (16).
  uint8_t data[4 + 3 + 17 + 5];
  size_t pos = 0;
  data[pos++] = 0x94;
  data[pos++] = 0x01;
  data[pos++] = 0x00;
  data[pos++] = 0x14;
  data[pos++] = 0xDC;  // array16
  data[pos++] = 0x00;
  data[pos++] = 17;
  for (int i = 0; i < 17; ++i) {
    data[pos++] = 0xA0;  // empty fixstr
  }
  const uint8_t next[] = {0x94, 0x02, 0x00, 0x02, 0x09};
  memcpy(data + pos, next, sizeof(next));
  pos += sizeof(next);

  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, pos, &stats));
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
  TEST_ASSERT_EQUAL_UINT32(2, stats.values_applied);  // empty array stored + the int

  size_t count = 99;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/a/streams", &count));
  TEST_ASSERT_EQUAL_size_t(0, count);
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/b", &value));
  TEST_ASSERT_EQUAL_INT64(9, value);
}

// A truly malformed array (a non-str element) still fails the frame.
static void test_malformed_string_array_is_still_a_parser_error(void) {
  nt4_topics_announce(1, "/a/streams", "string[]");
  const uint8_t data[] = {0x94, 0x01, 0x00, 0x14, 0x91, 0x05};  // fixarray(1)[int 5]
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_FALSE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.parser_errors);
}

// The exact value a current Systemcore publishes: 18 elements (9 whep + 9
// mjpg), ~600 packed bytes. Over both limits as sent, but only the mjpg
// entries are retained, and they fit.
// BEHAVIOR: CAM-DISC-012, CAM-DISC-013
static void test_systemcore_18_element_streams_value_keeps_only_mjpg(void) {
  nt4_topics_announce(1, "/CameraPublisher/limelightsc3/streams", "string[]");
  nt4_topics_announce(2, "/after", "int");

  static const char *const elements[] = {
      "whep:http://10.12.34.220:5837/whep", "whep:http://172.27.0.220:5837/whep",
      "whep:http://172.26.0.220:5837/whep", "whep:http://172.30.0.220:5837/whep",
      "whep:http://10.12.34.2:5837/whep",   "whep:http://172.27.0.1:5837/whep",
      "whep:http://172.26.0.1:5837/whep",   "whep:http://192.168.7.2:5837/whep",
      "whep:http://172.30.0.1:5837/whep",   "mjpg:http://10.12.34.220:5830",
      "mjpg:http://172.27.0.220:5830",      "mjpg:http://172.26.0.220:5830",
      "mjpg:http://172.30.0.220:5830",      "mjpg:http://10.12.34.2:5830",
      "mjpg:http://172.27.0.1:5830",        "mjpg:http://172.26.0.1:5830",
      "mjpg:http://192.168.7.2:5830",       "mjpg:http://172.30.0.1:5830",
  };
  const size_t count = sizeof(elements) / sizeof(elements[0]);
  TEST_ASSERT_EQUAL_size_t(18, count);

  uint8_t data[1024];
  size_t pos = 0;
  data[pos++] = 0x94;
  data[pos++] = 0x01;
  data[pos++] = 0x00;
  data[pos++] = 0x14;
  data[pos++] = 0xDC;  // array16(18)
  data[pos++] = 0x00;
  data[pos++] = (uint8_t)count;
  for (size_t i = 0; i < count; ++i) {
    pos +=
        nt4_msgpack_write_string(elements[i], strlen(elements[i]), data + pos, sizeof(data) - pos);
  }
  TEST_ASSERT_TRUE(pos > 550);  // really is the big value
  const uint8_t next[] = {0x94, 0x02, 0x00, 0x02, 0x07};
  memcpy(data + pos, next, sizeof(next));
  pos += sizeof(next);

  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, pos, &stats));
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
  TEST_ASSERT_EQUAL_UINT32(2, stats.values_applied);

  size_t stored = 0;
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_count("/CameraPublisher/limelightsc3/streams", &stored));
  TEST_ASSERT_EQUAL_size_t(9, stored);
  for (size_t i = 0; i < 9; ++i) {
    char out[64];
    TEST_ASSERT_TRUE(nt4_topics_get_string_array_element("/CameraPublisher/limelightsc3/streams", i,
                                                         out, sizeof(out)));
    TEST_ASSERT_EQUAL_STRING(elements[9 + i], out);
  }
  int64_t after = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/after", &after));
  TEST_ASSERT_EQUAL_INT64(7, after);
}

// Even the kept mjpg entries are capped: the first ones that fit are stored,
// the value is not rejected and the frame is not aborted.
// BEHAVIOR: CAM-DISC-013
static void test_too_many_mjpg_entries_are_truncated_not_rejected(void) {
  nt4_topics_announce(1, "/a/streams", "string[]");
  uint8_t data[1024];
  size_t pos = 0;
  data[pos++] = 0x94;
  data[pos++] = 0x01;
  data[pos++] = 0x00;
  data[pos++] = 0x14;
  data[pos++] = 0xDC;
  data[pos++] = 0x00;
  data[pos++] = 40;
  for (int i = 0; i < 40; ++i) {
    char s[32];
    const int n = snprintf(s, sizeof(s), "mjpg:http://h%d", i);
    pos += nt4_msgpack_write_string(s, (size_t)n, data + pos, sizeof(data) - pos);
  }
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, pos, &stats));
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
  size_t stored = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/a/streams", &stored));
  TEST_ASSERT_EQUAL_size_t(NT4_STRING_ARRAY_MAX_ELEMENTS, stored);
  char out[32];
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element("/a/streams", 0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("mjpg:http://h0", out);
}

// A real "/CameraPublisher/<name>/streams" value captured from a live
// Systemcore (2 Limelight cameras): 8 elements, ~254 packed bytes -- this
// is what motivated raising NT4_STRING_ARRAY_VALUE_MAX/_MAX_ELEMENTS past
// an earlier "1-2 entries" guess that would have rejected it outright.
// Built with nt4_msgpack_write_string() (already tested elsewhere) rather
// than hand-transcribed bytes, since 8 real URLs is large enough that
// hand-counting each one's length byte invites exactly the kind of
// off-by-one this project's own "verify against reality" habit exists to
// catch.
static void test_decodes_real_systemcore_streams_value(void) {
  nt4_topics_announce(7, "/CameraPublisher/limelightsc1/streams", "string[]");

  const char *elements[] = {
      "whep:http://172.27.0.1:5817/whep",  "whep:http://172.26.0.1:5817/whep",
      "whep:http://192.168.7.2:5817/whep", "whep:http://172.30.0.1:5817/whep",
      "mjpg:http://172.27.0.1:5819",       "mjpg:http://172.26.0.1:5819",
      "mjpg:http://192.168.7.2:5819",      "mjpg:http://172.30.0.1:5819",
  };
  const size_t count = sizeof(elements) / sizeof(elements[0]);

  uint8_t data[512];
  size_t pos = 0;
  data[pos++] = 0x94;                     // fixarray(4): [id, ts, type, value]
  data[pos++] = 0x07;                     // id=7
  data[pos++] = 0x00;                     // ts=0
  data[pos++] = 0x14;                     // type=20 (string[])
  data[pos++] = (uint8_t)(0x90 | count);  // fixarray(count)
  for (size_t i = 0; i < count; ++i) {
    pos +=
        nt4_msgpack_write_string(elements[i], strlen(elements[i]), data + pos, sizeof(data) - pos);
  }

  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, pos, &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);

  size_t stored_count = 0;
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_count("/CameraPublisher/limelightsc1/streams", &stored_count));
  // The 4 whep: entries are dropped by the retention policy; 4 mjpg remain.
  TEST_ASSERT_EQUAL_size_t(4, stored_count);
  char out[64];
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element("/CameraPublisher/limelightsc1/streams", 2,
                                                       out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("mjpg:http://192.168.7.2:5819", out);
}

#if NT4_TOPIC_AGE_TRACKING
// The wire timestamp (field 2 of every record, ahead of the type-
// specific payload) is recorded via nt4_topics_set_source_timestamp_us()
// rather than threaded through the value setters themselves -- see that
// function's doc comment. This confirms it actually reaches the topic
// table, not just that it's parsed off the wire without desyncing the
// rest of the record (every other test here already covers that, always
// with ts=0).
static void test_decodes_source_timestamp_and_records_it(void) {
  nt4_topics_announce(1, "/a", "int");
  // [id=1, ts=42, type=2(int), value=7]
  const uint8_t data[] = {0x94, 0x01, 0x2A, 0x02, 0x07};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));

  uint64_t source_timestamp_us = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_source_timestamp_us("/a", &source_timestamp_us));
  TEST_ASSERT_EQUAL_UINT64(42, source_timestamp_us);
}
#endif  // NT4_TOPIC_AGE_TRACKING

// Regression test: the original single-file implementation aborted
// processing the ENTIRE binary frame on the first record for a topic id
// it didn't recognize (e.g. a value arriving just before its announce is
// applied), silently dropping every subsequent update batched in that
// frame. A correct implementation must still decode (to stay
// byte-synced) and skip just that one record, then keep going.
static void test_unknown_topic_mid_frame_does_not_drop_later_records(void) {
  nt4_topics_announce(1, "/a", "int");
  nt4_topics_announce(2, "/c", "int");
  // record A: known id=1, value=10
  // record B: UNKNOWN id=99, value=20
  // record C: known id=2, value=30
  const uint8_t data[] = {
      0x94, 0x01, 0x00, 0x02, 0x0A,  // A
      0x94, 0x63, 0x00, 0x02, 0x14,  // B (0x63 = 99)
      0x94, 0x02, 0x00, 0x02, 0x1E,  // C
  };
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(2, stats.values_applied);
  TEST_ASSERT_EQUAL_UINT32(1, stats.unknown_topic_ids);

  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/a", &value));
  TEST_ASSERT_EQUAL_INT64(10, value);
  TEST_ASSERT_TRUE(nt4_topics_get_int("/c", &value));  // record C was NOT dropped
  TEST_ASSERT_EQUAL_INT64(30, value);
}

static void test_bad_array_marker_is_a_parser_error(void) {
  const uint8_t data[] = {0x93, 0, 0, 0};  // fixarray of 3, not the expected 4
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_FALSE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.parser_errors);
  TEST_ASSERT_EQUAL_UINT32(0, stats.values_applied);
}

// BEHAVIOR: NT4-RX-002
static void test_unsupported_value_type_is_skipped_not_fatal(void) {
  nt4_topics_announce(1, "/a", "int");
  nt4_topics_announce(2, "/b", "float");
  nt4_topics_announce(3, "/c", "int");
  // record A: known id=1, type=2(int), value=1 -- decodes fine
  // record B: type=3 (float32), which this client has no decoder for
  // record C: after it, must still apply
  const uint8_t data[] = {
      0x94, 0x01, 0x00, 0x02, 0x01,                          // A
      0x94, 0x02, 0x00, 0x03, 0xCA, 0x3F, 0x80, 0x00, 0x00,  // B: float32 1.0
      0x94, 0x03, 0x00, 0x02, 0x07,                          // C
  };
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(2, stats.values_applied);
  TEST_ASSERT_EQUAL_UINT32(1, stats.unsupported_values);
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
  int64_t c = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/c", &c));
  TEST_ASSERT_EQUAL_INT64(7, c);
}

// An array-typed value (double[]) is a nested msgpack array: still stepped over whole.
// BEHAVIOR: NT4-RX-002
static void test_numeric_array_value_is_skipped_not_fatal(void) {
  nt4_topics_announce(1, "/arr", "double[]");
  nt4_topics_announce(2, "/after", "boolean");
  const uint8_t data[] = {
      0x94, 0x01, 0x00, 0x11, 0x92,  // type=17 (double[]), fixarray of 2
      0xCB, 0x3F, 0xF0, 0,    0,    0, 0,    0,    0,    0xCB, 0x40, 0x00,
      0,    0,    0,    0,    0,    0, 0x94, 0x02, 0x00, 0x00, 0xC3,  // /after = true
  };
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.unsupported_values);
  bool after = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/after", &after));
  TEST_ASSERT_TRUE(after);
}

// Builds [id, 0, 4, <str of n bytes 'x'>] into out using the narrowest str
// header (or str32 when force_str32), returns its length.
static size_t build_string_record(uint8_t *out, uint8_t id, size_t n, bool force_str32) {
  size_t pos = 0;
  out[pos++] = 0x94;
  out[pos++] = id;
  out[pos++] = 0x00;
  out[pos++] = 0x04;
  if (force_str32) {
    out[pos++] = 0xDB;
    out[pos++] = (uint8_t)(n >> 24);
    out[pos++] = (uint8_t)(n >> 16);
    out[pos++] = (uint8_t)(n >> 8);
    out[pos++] = (uint8_t)n;
  } else if (n < 32) {
    out[pos++] = (uint8_t)(0xA0 | n);
  } else if (n <= 0xFF) {
    out[pos++] = 0xD9;
    out[pos++] = (uint8_t)n;
  } else {
    out[pos++] = 0xDA;
    out[pos++] = (uint8_t)(n >> 8);
    out[pos++] = (uint8_t)n;
  }
  memset(out + pos, 'x', n);
  return pos + n;
}

// A string too long for the topic table must not abort the later records in
// the frame -- for any topic, since the /Canary/ prefix delivers other
// clients' long strings too.
// BEHAVIOR: NT4-RX-001
static void test_oversize_string_does_not_drop_later_records(void) {
  nt4_topics_announce(1, "/long", "string");
  nt4_topics_announce(2, "/after", "boolean");
  uint8_t data[400];
  size_t len = build_string_record(data, 1, 300, false);
  const uint8_t after[] = {0x94, 0x02, 0x00, 0x00, 0xC3};
  memcpy(data + len, after, sizeof(after));
  len += sizeof(after);

  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.oversize_values);
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
  TEST_ASSERT_EQUAL_UINT32(0, stats.unknown_topic_ids);
  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/after", &value));
  TEST_ASSERT_TRUE(value);
}

// The longest string the table keeps is NT4_STRING_VALUE_MAX - 1 bytes.
// BEHAVIOR: NT4-RX-001
static void test_string_at_table_limit_is_kept_one_over_is_dropped(void) {
  nt4_topics_announce(1, "/s", "string");
  uint8_t data[200];
  size_t len = build_string_record(data, 1, NT4_STRING_VALUE_MAX - 1, false);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);
  char out[NT4_STRING_VALUE_MAX];
  TEST_ASSERT_TRUE(nt4_topics_get_string("/s", out, sizeof(out)));
  TEST_ASSERT_EQUAL_size_t(NT4_STRING_VALUE_MAX - 1, strlen(out));

  len = build_string_record(data, 1, NT4_STRING_VALUE_MAX, false);
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.oversize_values);
}

// str32 (0xDB) is valid msgpack for any length; it must not abort the frame.
// BEHAVIOR: NT4-RX-001
static void test_str32_string_is_decoded(void) {
  nt4_topics_announce(1, "/s32", "string");
  uint8_t data[64];
  const size_t len = build_string_record(data, 1, 5, true);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  char out[16];
  TEST_ASSERT_TRUE(nt4_topics_get_string("/s32", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("xxxxx", out);
}

// BEHAVIOR: NT4-RX-001
static void test_oversize_raw_does_not_drop_later_records(void) {
  nt4_topics_announce(1, "/raw", "raw");
  nt4_topics_announce(2, "/after", "int");
  uint8_t data[400];
  size_t pos = 0;
  const uint8_t head[] = {0x94, 0x01, 0x00, 0x05, 0xC5, 0x01, 0x00};  // bin16, 256 bytes
  memcpy(data, head, sizeof(head));
  pos = sizeof(head);
  memset(data + pos, 0xAB, 256);
  pos += 256;
  const uint8_t after[] = {0x94, 0x02, 0x00, 0x02, 0x2A};
  memcpy(data + pos, after, sizeof(after));
  pos += sizeof(after);

  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, pos, &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.oversize_values);
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/after", &value));
  TEST_ASSERT_EQUAL_INT64(42, value);
}

// A record whose value does not match its type tag is a parser error, but the
// record's extent is known, so the records after it still apply.
static void test_mistyped_record_does_not_drop_later_records(void) {
  nt4_topics_announce(1, "/b", "boolean");
  nt4_topics_announce(2, "/after", "int");
  const uint8_t data[] = {
      0x94, 0x01, 0x00, 0x00, 0x05,  // type=bool but the value is fixint 5
      0x94, 0x02, 0x00, 0x02, 0x09,
  };
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_FALSE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.parser_errors);
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/after", &value));
  TEST_ASSERT_EQUAL_INT64(9, value);
}

// A frame of records that each fail to decode costs one trace line per power of two, never one
// blocking log line per record (each blocking line is ~8 ms on the board), and every record
// after a bad one still applies.
static int s_blocking_lines = 0;
static void count_blocking_line(const char *line) {
  (void)line;
  ++s_blocking_lines;
}

static void test_a_frame_of_bad_records_logs_on_a_power_of_two_schedule(void) {
  nt4_topics_announce(1, "/b", "boolean");
  nt4_topics_announce(2, "/ok", "int");
  nt4_topics_announce(3, "/d", "double");
  nt4_topics_announce(4, "/i", "int");
  static uint8_t frame[8192];
  size_t len = 0;
  int valid = 0;
  for (int i = 0; i < 1000; ++i) {
    const uint8_t bool_bad[] = {0x94, 0x01, 0x00, 0x00, 0x05};         // bool, value is fixint 5
    const uint8_t double_bad[] = {0x94, 0x03, 0x00, 0x01, 0xA1, 'x'};  // double, value is a string
    const uint8_t int_bad[] = {0x94, 0x04, 0x00, 0x02, 0xA1, 'x'};     // int, value is a string
    const uint8_t *bad = i % 3 == 0 ? bool_bad : (i % 3 == 1 ? double_bad : int_bad);
    const size_t bad_len = i % 3 == 0 ? sizeof(bool_bad) : sizeof(double_bad);
    memcpy(frame + len, bad, bad_len);
    len += bad_len;
    if (i % 250 == 249) {  // a good record in among them
      const uint8_t good[] = {0x94, 0x02, 0x00, 0x02, (uint8_t)(10 + i / 250)};
      memcpy(frame + len, good, sizeof(good));
      len += sizeof(good);
      ++valid;
    }
  }
  TEST_ASSERT_TRUE(len < sizeof(frame));

  nt4_binary_frame_stats_t stats = zero_stats();
  s_trace_lines = 0;
  s_blocking_lines = 0;
  debug_log_set_transport(count_trace_line);
  debug_log_set_sink(count_blocking_line);
  const bool clean = nt4_binary_frame_apply(frame, len, &stats);
  debug_log_set_sink(NULL);
  debug_log_set_transport(NULL);

  TEST_ASSERT_FALSE(clean);
  TEST_ASSERT_EQUAL_UINT32(1000, stats.parser_errors);  // the whole frame was walked
  TEST_ASSERT_EQUAL_UINT32((uint32_t)valid, stats.values_applied);
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/ok", &value));
  TEST_ASSERT_EQUAL_INT64(13, value);  // the last good record, after 999 bad ones
  TEST_ASSERT_EQUAL_INT(0, s_blocking_lines);
  TEST_ASSERT_EQUAL_INT(10, s_trace_lines);  // counts 1, 2, 4, ... 512
}

// The streaming form, fed a frame in every possible two-piece split, applies
// exactly the same records as one whole call: the receive path relies on
// this to decode a frame larger than its buffer.
// BEHAVIOR: NT4-RX-003
static void test_prefix_decoding_at_every_split_point_matches_whole(void) {
  uint8_t data[512];
  size_t len = 0;
  len += build_string_record(data + len, 1, 40, false);
  const uint8_t a[] = {0x94, 0x02, 0x00, 0x02, 0xCD, 0x12, 0x34};
  memcpy(data + len, a, sizeof(a));
  len += sizeof(a);
  len += build_string_record(data + len, 3, 200, false);  // oversize: dropped
  const uint8_t b[] = {0x94, 0x04, 0x00, 0x00, 0xC3};
  memcpy(data + len, b, sizeof(b));
  len += sizeof(b);

  for (size_t split = 0; split <= len; ++split) {
    nt4_topics_reset();
    nt4_topics_announce(1, "/s", "string");
    nt4_topics_announce(2, "/i", "int");
    nt4_topics_announce(3, "/big", "string");
    nt4_topics_announce(4, "/b", "boolean");

    // First piece: whatever whole records fit in data[0, split).
    uint8_t buf[512];
    memcpy(buf, data, split);
    nt4_binary_frame_stats_t stats = zero_stats();
    nt4_binary_frame_result_t result;
    const size_t used = nt4_binary_frame_apply_prefix(buf, split, &stats, &result);
    TEST_ASSERT_TRUE(used <= split);
    TEST_ASSERT_TRUE(result != NT4_BINARY_FRAME_MALFORMED);
    // Second piece: the kept tail plus the rest, as the receive buffer does.
    const size_t tail = split - used;
    memmove(buf, buf + used, tail);
    memcpy(buf + tail, data + split, len - split);
    const size_t used2 = nt4_binary_frame_apply_prefix(buf, tail + len - split, &stats, &result);
    TEST_ASSERT_EQUAL(NT4_BINARY_FRAME_COMPLETE, result);
    TEST_ASSERT_EQUAL_size_t(tail + len - split, used2);

    TEST_ASSERT_EQUAL_UINT32(3, stats.values_applied);
    TEST_ASSERT_EQUAL_UINT32(1, stats.oversize_values);
    TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
    int64_t i = 0;
    TEST_ASSERT_TRUE(nt4_topics_get_int("/i", &i));
    TEST_ASSERT_EQUAL_INT64(0x1234, i);
  }
}

// BEHAVIOR: NT4-RX-003
static void test_prefix_decoding_stops_at_garbage(void) {
  nt4_topics_announce(1, "/a", "int");
  const uint8_t data[] = {0x94, 0x01, 0x00, 0x02, 0x01, 0xC1, 0x00};
  nt4_binary_frame_stats_t stats = zero_stats();
  nt4_binary_frame_result_t result;
  const size_t used = nt4_binary_frame_apply_prefix(data, sizeof(data), &stats, &result);
  TEST_ASSERT_EQUAL(NT4_BINARY_FRAME_MALFORMED, result);
  TEST_ASSERT_EQUAL_size_t(5, used);
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);
  TEST_ASSERT_EQUAL_UINT32(1, stats.parser_errors);
}

// NT4.1's reserved clock-sync id (-1, see nt4/nt4_clock_sync.h) -- a
// server's pong echoing this client's own earlier ping. Reported through
// *stats rather than applied to any topic (id -1 isn't a real one).
static void test_decodes_clock_sync_pong(void) {
  // [id=-1(0xFF), ts=100(server time), type=2(int), value=50(echoed local time)]
  const uint8_t data[] = {0x94, 0xFF, 0x64, 0x02, 0x32};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));

  TEST_ASSERT_TRUE(stats.clock_sync_pong_seen);
  TEST_ASSERT_EQUAL_UINT64(100, stats.clock_sync_server_time_us);
  TEST_ASSERT_EQUAL_INT64(50, stats.clock_sync_echoed_local_time_us);
  // Not a real topic -- doesn't count as an unrecognized one either.
  TEST_ASSERT_EQUAL_UINT32(0, stats.unknown_topic_ids);
}

// clock_sync_pong_seen is reset at the start of every call (unlike the
// accumulating counters) -- a pong seen in one call must not leak into
// the next call's result for a frame that has no pong at all.
static void test_clock_sync_pong_seen_resets_between_calls(void) {
  const uint8_t pong[] = {0x94, 0xFF, 0x64, 0x02, 0x32};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(pong, sizeof(pong), &stats));
  TEST_ASSERT_TRUE(stats.clock_sync_pong_seen);

  nt4_topics_announce(1, "/a", "int");
  const uint8_t normal[] = {0x94, 0x01, 0x00, 0x02, 0x07};  // ordinary id=1 record
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(normal, sizeof(normal), &stats));
  TEST_ASSERT_FALSE(stats.clock_sync_pong_seen);
}

static void test_truncated_record_is_a_parser_error(void) {
  // Claims a uint32 timestamp width but the buffer ends early.
  const uint8_t data[] = {0x94, 0x01, 0xCE, 0x00, 0x01};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_FALSE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.parser_errors);
}

// Values for unknown ids are logged on a power-of-two schedule, not one line
// each: with a full topic table they can arrive by the hundred thousand.
static void test_unknown_id_logging_is_bounded(void) {
  const uint8_t record[] = {0x94, 0x63, 0x00, 0x02, 0x14};  // unknown id=99, int 20
  nt4_binary_frame_stats_t stats = zero_stats();
  s_trace_lines = 0;
  debug_log_set_transport(count_trace_line);
  for (int i = 0; i < 100; ++i) {
    TEST_ASSERT_TRUE(nt4_binary_frame_apply(record, sizeof(record), &stats));
  }
  debug_log_set_transport(NULL);
  TEST_ASSERT_EQUAL_UINT32(100, stats.unknown_topic_ids);
  TEST_ASSERT_EQUAL_INT(7, s_trace_lines);  // counts 1, 2, 4, 8, 16, 32, 64
}

// Only -1 (clock sync) and 0..UINT32_MAX are ids. -2 and 2^32+1 would alias
// ids 0xFFFFFFFE / 1 if truncated to 32 bits; they are decoded but ignored.
static void test_out_of_range_ids_do_not_alias_real_topics(void) {
  nt4_topics_announce(1, "/a", "int");
  // [id=2^32+1 (uint64), ts=0, type=2, value=9]
  const uint8_t big[] = {0x94, 0xCF, 0x00, 0x00, 0x00, 0x01, 0x00,
                         0x00, 0x00, 0x01, 0x00, 0x02, 0x09};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(big, sizeof(big), &stats));
  TEST_ASSERT_EQUAL_UINT32(0, stats.values_applied);
  TEST_ASSERT_EQUAL_UINT32(1, stats.unknown_topic_ids);
  TEST_ASSERT_FALSE(nt4_topics_has_value("/a"));

  // [id=-2, ts=0, type=2, value=9]
  const uint8_t neg[] = {0x94, 0xFE, 0x00, 0x02, 0x09};
  stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(neg, sizeof(neg), &stats));
  TEST_ASSERT_EQUAL_UINT32(0, stats.values_applied);
  TEST_ASSERT_FALSE(stats.clock_sync_pong_seen);

  // id 1 itself still applies.
  const uint8_t ok[] = {0x94, 0x01, 0x00, 0x02, 0x09};
  stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(ok, sizeof(ok), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);
}

// A Selectable option containing a NUL would be stored as two C strings but
// counted once, shifting every later index: it is dropped instead.
static void test_option_list_element_with_nul_is_dropped(void) {
  nt4_topics_announce(4, "/Sel/options", "string[]");
  const uint8_t data[] = {0x94, 0x04, 0x00, 0x14, 0x93,  // [4, 0, string[], 3 elements]
                          0xA1, 'a',                     // "a"
                          0xA3, 'b',  0x00, 'c',         // "b\0c"
                          0xA1, 'd'};                    // "d"
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/Sel/options", &count));
  TEST_ASSERT_EQUAL_size_t(2, count);
  char out[8];
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element("/Sel/options", 0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("a", out);
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element("/Sel/options", 1, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("d", out);
}

// Same for the retention-filtered (non-options) string[].
static void test_filtered_string_array_element_with_nul_is_dropped(void) {
  nt4_topics_announce(5, "/c/streams", "string[]");
  const uint8_t data[] = {0x94, 0x05, 0x00, 0x14, 0x92, 0xA7, 'm', 'j', 'p', 'g',
                          ':',  0x00, 'x',  0xA6, 'm',  'j',  'p', 'g', ':', 'y'};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/c/streams", &count));
  TEST_ASSERT_EQUAL_size_t(1, count);
  char out[16];
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element("/c/streams", 0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("mjpg:y", out);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_decodes_bool_record);
  RUN_TEST(test_decodes_int_record);
  RUN_TEST(test_decodes_double_record);
  RUN_TEST(test_decodes_string_record);
  RUN_TEST(test_decodes_raw_record);
  RUN_TEST(test_decodes_string_array_record);
  RUN_TEST(test_decodes_real_systemcore_streams_value);
  RUN_TEST(test_oversized_non_mjpg_string_array_is_skipped_not_fatal);
  RUN_TEST(test_malformed_string_array_is_still_a_parser_error);
  RUN_TEST(test_systemcore_18_element_streams_value_keeps_only_mjpg);
  RUN_TEST(test_too_many_mjpg_entries_are_truncated_not_rejected);
#if NT4_TOPIC_AGE_TRACKING
  RUN_TEST(test_decodes_source_timestamp_and_records_it);
#endif
  RUN_TEST(test_unknown_topic_mid_frame_does_not_drop_later_records);
  RUN_TEST(test_decodes_clock_sync_pong);
  RUN_TEST(test_clock_sync_pong_seen_resets_between_calls);
  RUN_TEST(test_bad_array_marker_is_a_parser_error);
  RUN_TEST(test_unsupported_value_type_is_skipped_not_fatal);
  RUN_TEST(test_numeric_array_value_is_skipped_not_fatal);
  RUN_TEST(test_oversize_string_does_not_drop_later_records);
  RUN_TEST(test_string_at_table_limit_is_kept_one_over_is_dropped);
  RUN_TEST(test_str32_string_is_decoded);
  RUN_TEST(test_oversize_raw_does_not_drop_later_records);
  RUN_TEST(test_mistyped_record_does_not_drop_later_records);
  RUN_TEST(test_a_frame_of_bad_records_logs_on_a_power_of_two_schedule);
  RUN_TEST(test_prefix_decoding_at_every_split_point_matches_whole);
  RUN_TEST(test_prefix_decoding_stops_at_garbage);
  RUN_TEST(test_truncated_record_is_a_parser_error);
  RUN_TEST(test_unknown_id_logging_is_bounded);
  RUN_TEST(test_out_of_range_ids_do_not_alias_real_topics);
  RUN_TEST(test_option_list_element_with_nul_is_dropped);
  RUN_TEST(test_filtered_string_array_element_with_nul_is_dropped);
  return UNITY_END();
}
