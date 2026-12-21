// BEHAVIOR: ALERT-001 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "alerts_protocol.h"

#include <stdint.h>
#include <string.h>

// ALERTS_STR_MAX lives here, not in alerts_protocol.h -- the parser takes
// caller-supplied buffer sizes, so it has no size constant of its own;
// the table's is what the real call sites size their buffers to.
#include "alerts_table.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

// ----------------------------------------------------------------------
// alerts_protocol_parse_frame
// ----------------------------------------------------------------------

static void test_parse_frame_needs_at_least_the_length_field(void) {
  const uint8_t buf[1] = {0x00};
  alerts_frame_t frame;
  TEST_ASSERT_FALSE(alerts_protocol_parse_frame(buf, 0, &frame));
  TEST_ASSERT_FALSE(alerts_protocol_parse_frame(buf, 1, &frame));
}

static void test_parse_frame_zero_length_is_the_empty_ping(void) {
  const uint8_t buf[2] = {0x00, 0x00};
  alerts_frame_t frame;
  TEST_ASSERT_TRUE(alerts_protocol_parse_frame(buf, sizeof(buf), &frame));
  TEST_ASSERT_EQUAL_UINT8(ALERTS_MSG_EMPTY, frame.type);
  TEST_ASSERT_EQUAL_size_t(0, frame.remainder_len);
  TEST_ASSERT_EQUAL_size_t(2, frame.total_len);
}

static void test_parse_frame_incomplete_waits_for_more_bytes(void) {
  // Claims a 30-byte body (matching the worked pigeon-alert example below)
  // but only 10 bytes are actually available yet.
  const uint8_t buf[12] = {0x00, 0x1e, 0x19, 0, 0, 0, 0, 0, 0, 0, 0x08, 'A'};
  alerts_frame_t frame;
  TEST_ASSERT_FALSE(alerts_protocol_parse_frame(buf, sizeof(buf), &frame));
}

// The exact "pigeon-alert" PATH declaration captured from a real
// Systemcore: index 8,
// payload "Alerts/2/pigeon-alert".
static const uint8_t kPigeonAlertPathFrame[] = {
    0x00, 0x1e, 0x19, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x08, 'A', 'l', 'e', 'r', 't',
    's',  '/',  '2',  '/',  'p',  'i',  'g',  'e',  'o',  'n',  '-',  'a', 'l', 'e', 'r', 't',
};

static void test_parse_frame_decodes_the_captured_path_message(void) {
  alerts_frame_t frame;
  TEST_ASSERT_TRUE(
      alerts_protocol_parse_frame(kPigeonAlertPathFrame, sizeof(kPigeonAlertPathFrame), &frame));
  TEST_ASSERT_EQUAL_UINT8(ALERTS_MSG_PATH, frame.type);
  TEST_ASSERT_EQUAL_size_t(sizeof(kPigeonAlertPathFrame), frame.total_len);
  TEST_ASSERT_EQUAL_size_t(29, frame.remainder_len);  // len(30) - type(1)
}

static void test_get_indexed_extracts_index_and_payload(void) {
  alerts_frame_t frame;
  TEST_ASSERT_TRUE(
      alerts_protocol_parse_frame(kPigeonAlertPathFrame, sizeof(kPigeonAlertPathFrame), &frame));

  uint64_t index = 0;
  const uint8_t *payload = NULL;
  size_t payload_len = 0;
  TEST_ASSERT_TRUE(alerts_protocol_get_indexed(&frame, &index, &payload, &payload_len));
  TEST_ASSERT_EQUAL_UINT64(8, index);
  TEST_ASSERT_EQUAL_size_t(21, payload_len);
  TEST_ASSERT_EQUAL_MEMORY("Alerts/2/pigeon-alert", payload, payload_len);
}

static void test_get_indexed_rejects_non_alert_message_types(void) {
  // A console/log line (type 0x0b) with a well-formed >=8-byte remainder
  // -- still not one of the three alert message types, so this must be
  // ignored rather than misread as an alert.
  // Length must be 9 -- the type byte plus the 8 remainder bytes that
  // follow it. Declaring 10 here would make
  // the frame incomplete, so parse_frame() correctly reports "need more
  // bytes" and the assertion below never gets to test what it means to.
  const uint8_t buf[] = {0x00, 0x09, 0x0b, 0, 0, 0, 0, 0, 0, 0, 1};
  alerts_frame_t frame;
  TEST_ASSERT_TRUE(alerts_protocol_parse_frame(buf, sizeof(buf), &frame));

  uint64_t index;
  const uint8_t *payload;
  size_t payload_len;
  TEST_ASSERT_FALSE(alerts_protocol_get_indexed(&frame, &index, &payload, &payload_len));
}

static void test_get_indexed_rejects_short_remainder(void) {
  // The one confirmed DS->robot message shape: type 0x1b, a 1-byte
  // remainder -- nowhere near the 8 bytes an index would need. Must not
  // be misread as an indexed alert message even if some future capture
  // ever reused 0x1b as an alert type by coincidence.
  const uint8_t buf[] = {0x00, 0x02, 0x1b, 0x00};
  alerts_frame_t frame;
  TEST_ASSERT_TRUE(alerts_protocol_parse_frame(buf, sizeof(buf), &frame));
  TEST_ASSERT_EQUAL_size_t(1, frame.remainder_len);

  uint64_t index;
  const uint8_t *payload;
  size_t payload_len;
  TEST_ASSERT_FALSE(alerts_protocol_get_indexed(&frame, &index, &payload, &payload_len));
}

// ----------------------------------------------------------------------
// alerts_protocol_parse_path
// ----------------------------------------------------------------------

static void test_parse_path_basic(void) {
  const char *payload = "Alerts/2/pigeon-alert";
  char group[32];
  char id[32];
  int level = -1;
  TEST_ASSERT_TRUE(alerts_protocol_parse_path(payload, strlen(payload), group, sizeof(group),
                                              &level, id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("Alerts", group);
  TEST_ASSERT_EQUAL_INT(2, level);
  TEST_ASSERT_EQUAL_STRING("pigeon-alert", id);
}

static void test_parse_path_id_may_contain_further_slashes(void) {
  // A real CTRE-registered alert id, observed verbatim on the wire --
  // splitting on every '/' instead of just the first two would wrongly
  // chop this into more than three pieces.
  const char *payload = "Phoenix 6/0/Pigeon 2 0 (\"can_s2\") FirmVersCheck";
  char group[32];
  char id[64];
  int level = -1;
  TEST_ASSERT_TRUE(alerts_protocol_parse_path(payload, strlen(payload), group, sizeof(group),
                                              &level, id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("Phoenix 6", group);
  TEST_ASSERT_EQUAL_INT(0, level);
  TEST_ASSERT_EQUAL_STRING("Pigeon 2 0 (\"can_s2\") FirmVersCheck", id);
}

static void test_parse_path_missing_second_slash_fails(void) {
  const char *payload = "OnlyOneSlash/here";
  char group[32];
  char id[32];
  int level = -1;
  TEST_ASSERT_FALSE(alerts_protocol_parse_path(payload, strlen(payload), group, sizeof(group),
                                               &level, id, sizeof(id)));
}

static void test_parse_path_missing_any_slash_fails(void) {
  const char *payload = "nothing to split here";
  char group[32];
  char id[32];
  int level = -1;
  TEST_ASSERT_FALSE(alerts_protocol_parse_path(payload, strlen(payload), group, sizeof(group),
                                               &level, id, sizeof(id)));
}

static void test_parse_path_truncates_into_small_buffers(void) {
  const char *payload = "AVeryLongGroupNameIndeed/1/AVeryLongIdNameIndeed";
  char group[8];
  char id[8];
  int level = -1;
  TEST_ASSERT_TRUE(alerts_protocol_parse_path(payload, strlen(payload), group, sizeof(group),
                                              &level, id, sizeof(id)));
  TEST_ASSERT_EQUAL_INT(1, level);
  // Truncated but always NUL-terminated within the given buffer size.
  TEST_ASSERT_EQUAL_size_t(7, strlen(group));
  TEST_ASSERT_EQUAL_size_t(7, strlen(id));
}

// The server sends nothing to a client that does not greet it, so these
// exact bytes are load-bearing -- captured from the real Driver Station
// and verified by replay. Pinned here so a well-meaning "cleanup" of the
// magic numbers fails loudly instead of silently breaking the feature
// again, since nothing else in this repo can tell you they are wrong.
static void test_client_hello_is_the_captured_byte_sequence(void) {
  const uint8_t expected[] = {
      0x00, 0x01, 0xFE, 0x00, 0x02, 0x12, 0x00, 0x00, 0x02, 0x1B, 0x02,
  };
  TEST_ASSERT_EQUAL_size_t(sizeof(expected), (size_t)ALERTS_CLIENT_HELLO_LEN);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected, alerts_client_hello, sizeof(expected));
}

// The hello is three frames in this channel's own envelope, so this
// module's own parser should walk it exactly -- a cheap consistency check
// that the constant is well-formed rather than an arbitrary blob.
static void test_client_hello_decodes_as_three_well_formed_frames(void) {
  const uint8_t expected_types[] = {0xFE, 0x12, 0x1B};
  size_t offset = 0;
  for (int i = 0; i < 3; ++i) {
    alerts_frame_t frame;
    TEST_ASSERT_TRUE(alerts_protocol_parse_frame(alerts_client_hello + offset,
                                                 ALERTS_CLIENT_HELLO_LEN - offset, &frame));
    TEST_ASSERT_EQUAL_UINT8(expected_types[i], frame.type);
    // None of the three is an indexed alert message.
    uint64_t index;
    const uint8_t *payload;
    size_t payload_len;
    TEST_ASSERT_FALSE(alerts_protocol_get_indexed(&frame, &index, &payload, &payload_len));
    offset += frame.total_len;
  }
  TEST_ASSERT_EQUAL_size_t((size_t)ALERTS_CLIENT_HELLO_LEN, offset);
}

// The real shape vendor libraries produce: an id carrying spaces, quotes
// and parentheses, in a group whose name also contains a space. Every
// other path fixture here is hand-written and tidy, which is exactly the
// kind that keeps passing while real traffic breaks.
static void test_parse_path_handles_real_vendor_id(void) {
  const char payload[] = "Phoenix 6/0/Pigeon 2 0 (\"can_s2\") FirmVersCheck";
  char group[ALERTS_STR_MAX];
  char id[ALERTS_STR_MAX];
  int level = -1;

  TEST_ASSERT_TRUE(alerts_protocol_parse_path(payload, strlen(payload), group, sizeof(group),
                                              &level, id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("Phoenix 6", group);
  TEST_ASSERT_EQUAL_INT(0, level);
  TEST_ASSERT_EQUAL_STRING("Pigeon 2 0 (\"can_s2\") FirmVersCheck", id);
}

// A level with more digits than an int holds must saturate, not overflow (UB).
static void test_parse_path_huge_level_saturates(void) {
  const char *payload = "Alerts/99999999999999/x";
  char group[32];
  char id[32];
  int level = -1;
  TEST_ASSERT_TRUE(alerts_protocol_parse_path(payload, strlen(payload), group, sizeof(group),
                                              &level, id, sizeof(id)));
  TEST_ASSERT_EQUAL_INT(2147483647, level);
  TEST_ASSERT_EQUAL_STRING("x", id);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_parse_path_handles_real_vendor_id);
  RUN_TEST(test_client_hello_is_the_captured_byte_sequence);
  RUN_TEST(test_client_hello_decodes_as_three_well_formed_frames);
  RUN_TEST(test_parse_frame_needs_at_least_the_length_field);
  RUN_TEST(test_parse_frame_zero_length_is_the_empty_ping);
  RUN_TEST(test_parse_frame_incomplete_waits_for_more_bytes);
  RUN_TEST(test_parse_frame_decodes_the_captured_path_message);
  RUN_TEST(test_get_indexed_extracts_index_and_payload);
  RUN_TEST(test_get_indexed_rejects_non_alert_message_types);
  RUN_TEST(test_get_indexed_rejects_short_remainder);
  RUN_TEST(test_parse_path_basic);
  RUN_TEST(test_parse_path_id_may_contain_further_slashes);
  RUN_TEST(test_parse_path_missing_second_slash_fails);
  RUN_TEST(test_parse_path_missing_any_slash_fails);
  RUN_TEST(test_parse_path_truncates_into_small_buffers);
  RUN_TEST(test_parse_path_huge_level_saturates);
  return UNITY_END();
}
