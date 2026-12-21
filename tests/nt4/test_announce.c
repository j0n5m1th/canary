#include "nt4_announce.h"

#include "nt4_topics.h"
#include "unity.h"

void setUp(void) {
  nt4_topics_reset();
}
void tearDown(void) {}

static void test_single_announce_registers_topic(void) {
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":7,\"name\":\"/FMSInfo/IsRedAlliance\","
      "\"type\":\"boolean\",\"properties\":{}}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
  TEST_ASSERT_TRUE(nt4_topics_set_bool(7, true));
  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/FMSInfo/IsRedAlliance", &value));
  TEST_ASSERT_TRUE(value);
}

static void test_batched_announces_all_applied(void) {
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":1,\"name\":\"/a\",\"type\":\"boolean\"}},"
      "{\"method\":\"announce\",\"params\":{\"id\":2,\"name\":\"/b\",\"type\":\"int\"}},"
      "{\"method\":\"announce\",\"params\":{\"id\":3,\"name\":\"/c\",\"type\":\"string\"}}]";
  TEST_ASSERT_EQUAL_size_t(3, nt4_announce_apply_text(payload));
  TEST_ASSERT_EQUAL_size_t(3, nt4_topics_count());
  TEST_ASSERT_TRUE(nt4_topics_set_int(2, 42));
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/b", &value));
  TEST_ASSERT_EQUAL_INT64(42, value);
}

// Regression test for the original single-file parser's unbounded field
// scan: when a field lookup for message N failed to find its key inside
// message N's own object, an unbounded forward search would keep going
// into message N+1's object and silently pick up ITS field instead. Here
// message 1 is missing "type" entirely; a correct implementation must
// fail message 1 (no cross-contamination from message 2's "type") and
// still correctly apply message 2.
static void test_field_lookup_is_bounded_to_its_own_message(void) {
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":1,\"name\":\"/a\",\"properties\":{}}},"
      "{\"method\":\"announce\",\"params\":{\"id\":2,\"name\":\"/b\",\"type\":\"boolean\"}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  TEST_ASSERT_FALSE(nt4_topics_has_value("/a"));
  TEST_ASSERT_TRUE(nt4_topics_set_bool(2, false));  // /b (and only /b) was registered
}

static void test_non_announce_method_is_ignored(void) {
  const char *payload =
      "[{\"method\":\"unannounce\",\"params\":{\"id\":9,\"name\":\"/x\",\"type\":\"int\"}}]";
  TEST_ASSERT_EQUAL_size_t(0, nt4_announce_apply_text(payload));
  TEST_ASSERT_EQUAL_size_t(0, nt4_topics_count());
}

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_message_evicts_and_reannounce_returns(void) {
  nt4_announce_apply_text(
      "[{\"method\":\"announce\",\"params\":{\"id\":4,\"name\":\"/x\",\"type\":\"int\"}},"
      "{\"method\":\"announce\",\"params\":{\"id\":5,\"name\":\"/y\",\"type\":\"int\"}}]");
  TEST_ASSERT_TRUE(nt4_topics_set_int(4, 1));
  // Unannounces are not counted as announces, and may be batched with them.
  TEST_ASSERT_EQUAL_size_t(
      1,
      nt4_announce_apply_text(
          "[{\"method\":\"unannounce\",\"params\":{\"name\":\"\\/x\",\"id\":4}},"
          "{\"method\":\"announce\",\"params\":{\"id\":6,\"name\":\"/x\",\"type\":\"double\"}}]"));
  TEST_ASSERT_EQUAL_size_t(2, nt4_topics_count());
  TEST_ASSERT_FALSE(nt4_topics_has_value("/x"));
  TEST_ASSERT_FALSE(nt4_topics_set_int(4, 2));
  TEST_ASSERT_TRUE(nt4_topics_set_double(6, 2.0));
  // Malformed (no id / no name) unannounces are ignored.
  nt4_announce_apply_text("[{\"method\":\"unannounce\",\"params\":{\"name\":\"/y\"}}]");
  nt4_announce_apply_text("[{\"method\":\"unannounce\",\"params\":{\"id\":5}}]");
  TEST_ASSERT_EQUAL_size_t(2, nt4_topics_count());
}

static void test_whitespace_around_colons_is_tolerated(void) {
  const char *payload =
      "[{ \"method\" : \"announce\" , \"params\" : { \"id\" : 5 , \"name\" : \"/x\" , "
      "\"type\" : \"int\" } }]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
}

static void test_brace_inside_string_value_does_not_confuse_object_scan(void) {
  // A literal '{' inside a JSON string must not be counted as a nesting
  // level -- otherwise the object-span scanner would never find this
  // message's closing brace.
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":1,\"name\":\"/weird{brace\","
      "\"type\":\"int\"}},"
      "{\"method\":\"announce\",\"params\":{\"id\":2,\"name\":\"/next\",\"type\":\"int\"}}]";
  TEST_ASSERT_EQUAL_size_t(2, nt4_announce_apply_text(payload));
  TEST_ASSERT_EQUAL_size_t(2, nt4_topics_count());
  TEST_ASSERT_TRUE(nt4_topics_set_int(2, 1));  // second message parsed at the right offset
}

static void test_escaped_quote_inside_string_does_not_end_it_early(void) {
  // The JSON string value is /a\"b (an escaped quote before the b). The
  // field extractor decodes JSON escapes, so the stored topic name is
  // /a"b with a real quote character, not a literal backslash -- what
  // this test actually guards against is stopping short at the escaped
  // quote and corrupting the id/type fields parsed after it in the same
  // object.
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":1,\"name\":\"/a\\\"b\",\"type\":\"int\"}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_set_int(1, 3));
  TEST_ASSERT_TRUE(nt4_topics_get_int("/a\"b", &value));
  TEST_ASSERT_EQUAL_INT64(3, value);
}

static void test_escaped_forward_slash_is_decoded(void) {
  // ntcore's own JSON writer escapes every forward slash in topic names
  // (observed on the wire as "\/FMSInfo\/IsRedAlliance"). A parser that
  // stored escapes raw would register the topic under a name containing
  // literal backslashes, which would never match a clean
  // "/FMSInfo/IsRedAlliance" lookup -- exactly what broke the LCD display
  // against a real WPILib sim NT4 server.
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":21,"
      "\"name\":\"\\/FMSInfo\\/IsRedAlliance\",\"type\":\"boolean\",\"properties\":{}}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
  TEST_ASSERT_TRUE(nt4_topics_set_bool(21, true));
  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/FMSInfo/IsRedAlliance", &value));
  TEST_ASSERT_TRUE(value);
}

// Regression test: NT4_TOPIC_TYPE_MAX was once 16, which "struct:
// ControlWord" (18 chars + NUL) doesn't fit in -- bounded_field_string()
// failed just on the "type" field, which failed the announce object's
// combined id/name/type check entirely, so the topic was never
// registered at all. Every value update for it then landed in
// nt4_binary_frame_stats_t::unknown_topic_ids forever, indistinguishable
// from a genuinely unknown topic -- this is what broke ControlWord
// against a real WPILib sim NT4 server.
static void test_long_struct_type_name_is_not_truncated_away(void) {
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":27,\"name\":\"/FMSInfo/ControlWord\","
      "\"type\":\"struct:ControlWord\",\"properties\":{}}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  const uint8_t raw[8] = {0};
  TEST_ASSERT_TRUE(nt4_topics_set_raw(27, raw, sizeof(raw)));
}

static void test_empty_array_applies_nothing(void) {
  TEST_ASSERT_EQUAL_size_t(0, nt4_announce_apply_text("[]"));
}

static void test_missing_id_field_is_not_applied(void) {
  const char *payload = "[{\"method\":\"announce\",\"params\":{\"name\":\"/x\",\"type\":\"int\"}}]";
  TEST_ASSERT_EQUAL_size_t(0, nt4_announce_apply_text(payload));
}

// The transport parses text frames in place out of its receive buffer
// (nt4_announce_apply_text_len()), where the payload is NOT NUL-terminated
// and is followed by whatever bytes come next -- here, a second, complete
// announce that must not be applied because it's past len.
static void test_apply_text_len_stops_at_len_without_nul_terminator(void) {
  const char first[] =
      "[{\"method\":\"announce\",\"params\":{\"id\":1,\"name\":\"/a\",\"type\":\"int\"}}]";
  const char buffer[] =
      "[{\"method\":\"announce\",\"params\":{\"id\":1,\"name\":\"/a\",\"type\":\"int\"}}]"
      "[{\"method\":\"announce\",\"params\":{\"id\":2,\"name\":\"/b\",\"type\":\"int\"}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text_len(buffer, sizeof(first) - 1));
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  TEST_ASSERT_FALSE(nt4_topics_set_int(2, 1));
}

// Field-key search must keep going past near-miss candidates (a '"' that
// starts something other than the wanted key, including a key that is a
// prefix or suffix of the wanted one) rather than giving up at the first.
static void test_field_key_found_past_near_miss_candidates(void) {
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"na\":1,\"xname\":\"/wrong\",\"typ\":0,"
      "\"id\":3,\"name\":\"/q\",\"type\":\"int\"}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
  TEST_ASSERT_TRUE(nt4_topics_set_int(3, 5));
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/q", &value));
  TEST_ASSERT_FALSE(nt4_topics_has_value("/wrong"));
}

// A stray close bracket must not drive the nesting depth negative: that
// misaligned every object boundary after it, so nothing later applied.
static void test_stray_close_bracket_does_not_misalign_later_objects(void) {
  const char *payload =
      "}][{\"method\":\"announce\",\"params\":{\"id\":5,\"name\":\"/"
      "after\",\"type\":\"boolean\"}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
  TEST_ASSERT_TRUE(nt4_topics_set_bool(5, true));
}

// A topic id that does not fit 32 bits must be rejected, not wrap to id 5.
static void test_oversized_topic_id_is_rejected_not_wrapped(void) {
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":4294967301,\"name\":\"/"
      "wrap\",\"type\":\"int\"}}]";
  TEST_ASSERT_EQUAL_size_t(0, nt4_announce_apply_text(payload));
  TEST_ASSERT_FALSE(nt4_topics_set_int(5, 1));
  TEST_ASSERT_EQUAL_size_t(0, nt4_topics_count());
  // The largest id still parses.
  TEST_ASSERT_EQUAL_size_t(
      1, nt4_announce_apply_text("[{\"method\":\"announce\",\"params\":{\"id\":4294967295,\"name\":"
                                 "\"/max\",\"type\":\"int\"}}]"));
}

// A "type" inside the (publisher-chosen) properties must not win, even when
// the server lists properties before the real type.
static void test_type_inside_properties_cannot_spoof_the_announced_type(void) {
  const char *payload =
      "[{\"method\":\"announce\",\"params\":{\"id\":8,\"name\":\"/spoof\","
      "\"properties\":{\"x\":{\"type\":\"boolean\"},\"type\":\"boolean\"},\"type\":\"double\"}}]";
  TEST_ASSERT_EQUAL_size_t(1, nt4_announce_apply_text(payload));
  char type[16];
  TEST_ASSERT_TRUE(nt4_topics_get_announced_type("/spoof", type, sizeof(type)));
  TEST_ASSERT_EQUAL_STRING("double", type);
  // Properties holding the only "type": the announce is incomplete.
  TEST_ASSERT_EQUAL_size_t(
      0, nt4_announce_apply_text("[{\"method\":\"announce\",\"params\":{\"id\":9,\"name\":\"/nt\","
                                 "\"properties\":{\"type\":\"int\"}}}]"));
  TEST_ASSERT_FALSE(nt4_topics_set_int(9, 1));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_single_announce_registers_topic);
  RUN_TEST(test_batched_announces_all_applied);
  RUN_TEST(test_field_lookup_is_bounded_to_its_own_message);
  RUN_TEST(test_non_announce_method_is_ignored);
  RUN_TEST(test_unannounce_message_evicts_and_reannounce_returns);
  RUN_TEST(test_whitespace_around_colons_is_tolerated);
  RUN_TEST(test_brace_inside_string_value_does_not_confuse_object_scan);
  RUN_TEST(test_escaped_quote_inside_string_does_not_end_it_early);
  RUN_TEST(test_escaped_forward_slash_is_decoded);
  RUN_TEST(test_long_struct_type_name_is_not_truncated_away);
  RUN_TEST(test_empty_array_applies_nothing);
  RUN_TEST(test_missing_id_field_is_not_applied);
  RUN_TEST(test_apply_text_len_stops_at_len_without_nul_terminator);
  RUN_TEST(test_field_key_found_past_near_miss_candidates);
  RUN_TEST(test_stray_close_bracket_does_not_misalign_later_objects);
  RUN_TEST(test_oversized_topic_id_is_rejected_not_wrapped);
  RUN_TEST(test_type_inside_properties_cannot_spoof_the_announced_type);
  return UNITY_END();
}
