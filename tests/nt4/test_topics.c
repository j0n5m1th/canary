#include "nt4_topics.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "debug_log.h"
#include "unity.h"

void setUp(void) {
  nt4_topics_reset();
}
void tearDown(void) {}

static void test_unannounced_name_has_no_value(void) {
  bool v;
  TEST_ASSERT_FALSE(nt4_topics_has_value("/FMSInfo/IsRedAlliance"));
  TEST_ASSERT_FALSE(nt4_topics_get_bool("/FMSInfo/IsRedAlliance", &v));
}

static void test_announce_then_set_bool_then_get(void) {
  nt4_topics_announce(1, "/FMSInfo/IsRedAlliance", "boolean");
  TEST_ASSERT_TRUE(nt4_topics_set_bool(1, true));

  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/FMSInfo/IsRedAlliance", &value));
  TEST_ASSERT_TRUE(value);
}

static void test_set_value_for_unannounced_id_fails(void) {
  TEST_ASSERT_FALSE(nt4_topics_set_bool(42, true));
}

static void test_get_wrong_type_fails(void) {
  nt4_topics_announce(2, "/FMSInfo/StationNumber", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(2, 3));

  double d;
  bool b;
  TEST_ASSERT_FALSE(nt4_topics_get_double("/FMSInfo/StationNumber", &d));
  TEST_ASSERT_FALSE(nt4_topics_get_bool("/FMSInfo/StationNumber", &b));

  int64_t i = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/FMSInfo/StationNumber", &i));
  TEST_ASSERT_EQUAL_INT64(3, i);
}

static void test_name_lookup_ignores_one_leading_slash_mismatch(void) {
  nt4_topics_announce(3, "/FMSInfo/GameData", "string");
  TEST_ASSERT_TRUE(nt4_topics_set_string(3, "REKIL", 5));

  char out[32];
  TEST_ASSERT_TRUE(nt4_topics_get_string("FMSInfo/GameData", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("REKIL", out);
}

// find_by_name() pre-filters on a stored name hash; the hash must cover
// the same leading-slash-insensitive equality names_equal() implements,
// or an announce would stop matching an entry created without the slash
// and silently create a duplicate.
static void test_announce_matches_local_entry_created_without_leading_slash(void) {
  nt4_topics_set_string_local("Canary/ActivePage", "string", "FMS");
  nt4_topics_announce(12, "/Canary/ActivePage", "string");
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  TEST_ASSERT_TRUE(nt4_topics_set_string(12, "Diag", 4));
  char out[16];
  TEST_ASSERT_TRUE(nt4_topics_get_string("Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("Diag", out);
}

// find_by_name()/find_by_id() are hash-indexed (open addressing): with the
// table completely full -- the index's worst-case load -- every topic must
// still be found by both its name and its id, and a lookup for a name that
// isn't there must still miss.
static void test_full_table_every_topic_found_by_name_and_id(void) {
  char name[48];
  for (uint32_t i = 0; i < NT4_MAX_TOPICS; ++i) {
    snprintf(name, sizeof(name), "/Robot/Pages/p%u/Widgets/%u/Col", i / 8, i % 8);
    nt4_topics_announce(1000 + i * 3, name, "int");  // sparse, non-sequential ids
  }
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_TOPICS, nt4_topics_count());
  for (uint32_t i = 0; i < NT4_MAX_TOPICS; ++i) {
    TEST_ASSERT_TRUE(nt4_topics_set_int(1000 + i * 3, (int64_t)i));  // by id
  }
  for (uint32_t i = 0; i < NT4_MAX_TOPICS; ++i) {
    snprintf(name, sizeof(name), "/Robot/Pages/p%u/Widgets/%u/Col", i / 8, i % 8);
    int64_t value = -1;
    TEST_ASSERT_TRUE(nt4_topics_get_int(name, &value));  // by name
    TEST_ASSERT_EQUAL_INT64((int64_t)i, value);
  }
  int64_t value = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_int("/Robot/Pages/p99/Widgets/0/Col", &value));
  TEST_ASSERT_FALSE(nt4_topics_set_int(1001, 1));  // an id no topic has
}

// A reconnect re-announces every topic under new ids. Values must follow
// the new ids (the id index is rebuilt after ids change), and the old ids
// must stop resolving.
// BEHAVIOR: NT4-CONN-003
static void test_reconnect_with_shuffled_ids_routes_values_to_right_topics(void) {
  char name[32];
  for (uint32_t i = 0; i < 50; ++i) {
    snprintf(name, sizeof(name), "/T/%u", i);
    nt4_topics_announce(i + 1, name, "int");
  }
  // "Reconnect": same names, ids reversed (topic i now has id 100 - i),
  // with a value arriving between re-announces the way a real server
  // interleaves them.
  for (uint32_t i = 0; i < 50; ++i) {
    snprintf(name, sizeof(name), "/T/%u", i);
    nt4_topics_announce(100 - i, name, "int");
    TEST_ASSERT_TRUE(nt4_topics_set_int(100 - i, (int64_t)(i * 10)));
  }
  TEST_ASSERT_EQUAL_size_t(50, nt4_topics_count());
  for (uint32_t i = 0; i < 50; ++i) {
    snprintf(name, sizeof(name), "/T/%u", i);
    int64_t value = -1;
    TEST_ASSERT_TRUE(nt4_topics_get_int(name, &value));
    TEST_ASSERT_EQUAL_INT64((int64_t)(i * 10), value);
  }
  TEST_ASSERT_FALSE(nt4_topics_set_int(1, 0));  // old id 1 (was /T/0) is gone: nothing has it now
}

// The indexes must not survive a reset: a lookup afterwards finds nothing,
// and reusing slot 0 for a different topic finds only the new one.
static void test_reset_clears_lookup_indexes(void) {
  nt4_topics_announce(7, "/Old", "int");
  nt4_topics_reset();
  int64_t value = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_int("/Old", &value));
  TEST_ASSERT_FALSE(nt4_topics_set_int(7, 1));
  nt4_topics_announce(7, "/New", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(7, 5));
  TEST_ASSERT_TRUE(nt4_topics_get_int("/New", &value));
  TEST_ASSERT_EQUAL_INT64(5, value);
  TEST_ASSERT_FALSE(nt4_topics_get_int("/Old", &value));
}

// nt4_topic_ref_t: misses until the topic exists, then finds it (the new
// topic's revision bump triggers the re-look), and reads current values
// through the cached slot -- including later value updates.
static void test_topic_ref_finds_topic_once_announced_and_tracks_values(void) {
  nt4_topic_ref_t ref = {0};
  char out[16];
  TEST_ASSERT_FALSE(nt4_topics_get_string_ref(&ref, "/Canary/ActivePage", out, sizeof(out)));
  nt4_topics_announce(4, "/Other", "int");  // unrelated new topic: still a miss
  TEST_ASSERT_FALSE(nt4_topics_get_string_ref(&ref, "/Canary/ActivePage", out, sizeof(out)));

  nt4_topics_announce(9, "/Canary/ActivePage", "string");
  TEST_ASSERT_FALSE(
      nt4_topics_get_string_ref(&ref, "/Canary/ActivePage", out, sizeof(out)));  // no value yet
  TEST_ASSERT_TRUE(nt4_topics_set_string(9, "FMS", 3));
  TEST_ASSERT_TRUE(nt4_topics_get_string_ref(&ref, "/Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("FMS", out);
  TEST_ASSERT_TRUE(nt4_topics_set_string(9, "Field", 5));
  TEST_ASSERT_TRUE(nt4_topics_get_string_ref(&ref, "/Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("Field", out);

  // A reconnect re-announce under a new id keeps the same slot.
  nt4_topics_announce(77, "/Canary/ActivePage", "string");
  TEST_ASSERT_TRUE(nt4_topics_set_string(77, "CTRESwerve", 10));
  TEST_ASSERT_TRUE(nt4_topics_get_string_ref(&ref, "/Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("CTRESwerve", out);
}

// A topic created locally (not by an announce) is found through a ref too,
// and bool refs work the same way.
static void test_topic_ref_finds_local_topic_and_reads_bool(void) {
  nt4_topic_ref_t str_ref = {0};
  char out[16];
  nt4_topics_set_string_local("/Canary/ActivePage", "string", "FMS");
  TEST_ASSERT_TRUE(nt4_topics_get_string_ref(&str_ref, "Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("FMS", out);

  nt4_topic_ref_t bool_ref = {0};
  bool value = true;
  TEST_ASSERT_FALSE(nt4_topics_get_bool_ref(&bool_ref, "/Canary/BootselMode", &value));
  nt4_topics_announce(3, "/Canary/BootselMode", "boolean");
  TEST_ASSERT_TRUE(nt4_topics_set_bool(3, false));
  TEST_ASSERT_TRUE(nt4_topics_get_bool_ref(&bool_ref, "/Canary/BootselMode", &value));
  TEST_ASSERT_FALSE(value);
  TEST_ASSERT_TRUE(nt4_topics_set_bool(3, true));
  TEST_ASSERT_TRUE(nt4_topics_get_bool_ref(&bool_ref, "/Canary/BootselMode", &value));
  TEST_ASSERT_TRUE(value);
}

// A ref taken before a reset must not read through its stale slot: after
// the reset, slot 0 holds a different topic.
static void test_topic_ref_survives_reset(void) {
  nt4_topic_ref_t ref = {0};
  bool value = false;
  nt4_topics_announce(1, "/A", "boolean");
  TEST_ASSERT_TRUE(nt4_topics_set_bool(1, true));
  TEST_ASSERT_TRUE(nt4_topics_get_bool_ref(&ref, "/A", &value));

  nt4_topics_reset();
  nt4_topics_announce(1, "/B", "boolean");  // reuses slot 0
  TEST_ASSERT_TRUE(nt4_topics_set_bool(1, true));
  TEST_ASSERT_FALSE_MESSAGE(nt4_topics_get_bool_ref(&ref, "/A", &value),
                            "ref read /B's value through a stale pre-reset slot");
  nt4_topics_announce(2, "/A", "boolean");
  TEST_ASSERT_TRUE(nt4_topics_set_bool(2, false));
  TEST_ASSERT_TRUE(nt4_topics_get_bool_ref(&ref, "/A", &value));
  TEST_ASSERT_FALSE(value);
}

static void test_numeric_topic_refs_read_values_and_survive_reset(void) {
  nt4_topic_ref_t ref = {0};
  double double_value = 0.0;
  int64_t int_value = 0;

  nt4_topics_announce(10, "/DriveState/Value", "double");
  TEST_ASSERT_TRUE(nt4_topics_set_double(10, 3.25));
  TEST_ASSERT_TRUE(nt4_topics_get_double_ref(&ref, "/DriveState/Value", &double_value));
  TEST_ASSERT_EQUAL_DOUBLE(3.25, double_value);
  TEST_ASSERT_FALSE(nt4_topics_get_int_ref(&ref, "/DriveState/Value", &int_value));

  nt4_topics_reset();
  nt4_topics_announce(11, "/DriveState/Value", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(11, -7));
  TEST_ASSERT_FALSE(nt4_topics_get_double_ref(&ref, "/DriveState/Value", &double_value));
  TEST_ASSERT_TRUE(nt4_topics_get_int_ref(&ref, "/DriveState/Value", &int_value));
  TEST_ASSERT_EQUAL_INT64(-7, int_value);
}

static void test_name_lookup_does_not_match_different_topic_by_leaf_alone(void) {
  // A topic under a different parent path with the same trailing segment
  // must NOT be treated as the same topic.
  nt4_topics_announce(4, "/vision/StationNumber", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(4, 99));

  int64_t value = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_int("/FMSInfo/StationNumber", &value));
}

static void test_announce_updates_existing_topic_by_name_on_id_change(void) {
  // Simulates a reconnect: the server re-announces the same topic name
  // with a different (per-connection) id. The stored id must follow the
  // name, and the previously stored value should still be reachable by
  // name even though set_* now needs the new id.
  nt4_topics_announce(10, "/FMSInfo/IsRedAlliance", "boolean");
  TEST_ASSERT_TRUE(nt4_topics_set_bool(10, true));

  nt4_topics_announce(99, "/FMSInfo/IsRedAlliance", "boolean");  // reconnect, new id
  TEST_ASSERT_FALSE(nt4_topics_set_bool(10, false));             // old id no longer valid
  TEST_ASSERT_TRUE(nt4_topics_set_bool(99, false));

  bool value = true;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/FMSInfo/IsRedAlliance", &value));
  TEST_ASSERT_FALSE(value);
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());  // did not create a duplicate entry
}

static void test_string_value_exactly_at_capacity_is_rejected(void) {
  nt4_topics_announce(5, "/x", "string");
  char big[NT4_STRING_VALUE_MAX];
  for (size_t i = 0; i < sizeof(big); ++i)
    big[i] = 'a';
  // value_len == capacity leaves no room for the NUL terminator.
  TEST_ASSERT_FALSE(nt4_topics_set_string(5, big, sizeof(big)));
}

static void test_get_string_output_buffer_too_small_fails(void) {
  nt4_topics_announce(6, "/x", "string");
  TEST_ASSERT_TRUE(nt4_topics_set_string(6, "hello", 5));
  char out[3];
  TEST_ASSERT_FALSE(nt4_topics_get_string("/x", out, sizeof(out)));
}

static void test_announce_then_set_raw_then_get(void) {
  nt4_topics_announce(20, "/DriveState/Pose", "struct:Pose2d");
  const uint8_t bytes[] = {0x01, 0x02, 0x03, 0x04};
  TEST_ASSERT_TRUE(nt4_topics_set_raw(20, bytes, sizeof(bytes)));

  uint8_t out[16];
  size_t out_len = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_raw("/DriveState/Pose", out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(4, out_len);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(bytes, out, 4);
}

static void test_get_raw_wrong_type_fails(void) {
  nt4_topics_announce(21, "/x", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(21, 3));

  uint8_t out[16];
  size_t out_len = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_raw("/x", out, sizeof(out), &out_len));
}

static void test_get_raw_output_buffer_too_small_fails(void) {
  nt4_topics_announce(22, "/x", "raw");
  const uint8_t bytes[8] = {0};
  TEST_ASSERT_TRUE(nt4_topics_set_raw(22, bytes, sizeof(bytes)));

  uint8_t out[4];
  size_t out_len = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_raw("/x", out, sizeof(out), &out_len));
}

static void test_set_raw_value_exceeding_capacity_is_rejected(void) {
  nt4_topics_announce(23, "/x", "raw");
  uint8_t big[NT4_STRING_VALUE_MAX + 1];
  TEST_ASSERT_FALSE(nt4_topics_set_raw(23, big, sizeof(big)));
}

static void test_announce_then_set_string_array_then_get(void) {
  nt4_topics_announce(30, "/CameraPublisher/TestCam/streams", "string[]");
  const char *elements[] = {"abc", "de"};
  uint8_t packed[16];
  size_t offset = 0;
  for (size_t i = 0; i < 2; ++i) {
    size_t len = strlen(elements[i]);
    memcpy(packed + offset, elements[i], len + 1);
    offset += len + 1;
  }
  TEST_ASSERT_TRUE(nt4_topics_set_string_array(30, packed, offset, 2));

  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/CameraPublisher/TestCam/streams", &count));
  TEST_ASSERT_EQUAL_size_t(2, count);

  char out[16];
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_element("/CameraPublisher/TestCam/streams", 0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("abc", out);
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_element("/CameraPublisher/TestCam/streams", 1, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("de", out);
}

static void test_string_array_topic_ref_reads_updated_values(void) {
  nt4_topics_announce(37, "/CameraPublisher/TestCam/streams", "string[]");
  const uint8_t packed[] = {'m', 'j', 'p', 'g', 0, 'w', 'h', 'e', 'p', 0};
  TEST_ASSERT_TRUE(nt4_topics_set_string_array(37, packed, sizeof(packed), 2));

  nt4_topic_ref_t ref = {0};
  size_t count = 0;
  char out[16];
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_count_ref(&ref, "/CameraPublisher/TestCam/streams", &count));
  TEST_ASSERT_EQUAL_size_t(2, count);
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element_ref(&ref, "/CameraPublisher/TestCam/streams",
                                                           0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("mjpg", out);
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element_ref(&ref, "/CameraPublisher/TestCam/streams",
                                                           1, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("whep", out);

  const uint8_t updated[] = {'m', 'j', 'p', 'g', '2', 0};
  TEST_ASSERT_TRUE(nt4_topics_set_string_array(37, updated, sizeof(updated), 1));
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_count_ref(&ref, "/CameraPublisher/TestCam/streams", &count));
  TEST_ASSERT_EQUAL_size_t(1, count);
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element_ref(&ref, "/CameraPublisher/TestCam/streams",
                                                           0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("mjpg2", out);
}

static void test_string_array_index_out_of_range_fails(void) {
  nt4_topics_announce(31, "/x/streams", "string[]");
  const uint8_t packed[] = "abc";
  TEST_ASSERT_TRUE(nt4_topics_set_string_array(31, packed, sizeof(packed), 1));

  char out[16];
  TEST_ASSERT_FALSE(nt4_topics_get_string_array_element("/x/streams", 1, out, sizeof(out)));
}

static void test_get_string_array_wrong_type_fails(void) {
  nt4_topics_announce(32, "/x", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(32, 3));

  size_t count = 0;
  char out[16];
  TEST_ASSERT_FALSE(nt4_topics_get_string_array_count("/x", &count));
  TEST_ASSERT_FALSE(nt4_topics_get_string_array_element("/x", 0, out, sizeof(out)));
}

static void test_set_string_array_too_many_elements_is_rejected(void) {
  nt4_topics_announce(33, "/x/streams", "string[]");
  const uint8_t packed[] = "a";
  TEST_ASSERT_FALSE(
      nt4_topics_set_string_array(33, packed, sizeof(packed), NT4_STRING_ARRAY_MAX_ELEMENTS + 1));
}

static void test_set_string_array_exceeding_storage_capacity_is_rejected(void) {
  nt4_topics_announce(34, "/x/streams", "string[]");
  uint8_t big[NT4_STRING_ARRAY_ENTRY_MAX + 1] = {0};
  TEST_ASSERT_FALSE(nt4_topics_set_string_array(34, big, sizeof(big), 1));
}

// Sized against a REAL captured "/CameraPublisher/<name>/streams" value
// from a live Systemcore with 2 Limelight cameras: 8 elements ("whep:"/
// "mjpg:" x usb0/usb1/usb2/wlan0), ~254 packed bytes -- comfortably inside
// NT4_STRING_ARRAY_VALUE_MAX/_MAX_ELEMENTS, unlike the original "1-2
// entries" guess this codebase shipped with, which would have rejected
// this exact real value.
static void test_set_string_array_real_systemcore_streams_value(void) {
  const char *elements[] = {
      "whep:http://172.27.0.1:5817/whep",  "whep:http://172.26.0.1:5817/whep",
      "whep:http://192.168.7.2:5817/whep", "whep:http://172.30.0.1:5817/whep",
      "mjpg:http://172.27.0.1:5819",       "mjpg:http://172.26.0.1:5819",
      "mjpg:http://192.168.7.2:5819",      "mjpg:http://172.30.0.1:5819",
  };
  const size_t count = sizeof(elements) / sizeof(elements[0]);
  uint8_t packed[NT4_STRING_ARRAY_VALUE_MAX];
  size_t offset = 0;
  for (size_t i = 0; i < count; ++i) {
    const size_t len = strlen(elements[i]);
    memcpy(packed + offset, elements[i], len + 1);
    offset += len + 1;
  }
  TEST_ASSERT_TRUE(offset < NT4_STRING_ARRAY_VALUE_MAX);

  nt4_topics_announce(35, "/CameraPublisher/limelightsc1/streams", "string[]");
  TEST_ASSERT_TRUE(nt4_topics_set_string_array(35, packed, offset, count));

  size_t stored_count = 0;
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_count("/CameraPublisher/limelightsc1/streams", &stored_count));
  TEST_ASSERT_EQUAL_size_t(count, stored_count);
  char out[64];
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element("/CameraPublisher/limelightsc1/streams", 6,
                                                       out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("mjpg:http://192.168.7.2:5819", out);
}

static void test_set_string_local_creates_entry_readable_by_name(void) {
  nt4_topics_set_string_local("/Canary/ActivePage", "string", "FMS");

  char out[32];
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("FMS", out);
  TEST_ASSERT_TRUE(nt4_topics_get_announced_type("/Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("string", out);
}

// BEHAVIOR: SYSDIAG-006
static void test_set_bool_local_creates_a_boolean_entry_that_follows_each_set(void) {
  TEST_ASSERT_FALSE(nt4_topics_has_value("/Canary/Test/LocalFlag"));
  nt4_topics_set_bool_local("/Canary/Test/LocalFlag", true);

  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/Canary/Test/LocalFlag", &value));
  TEST_ASSERT_TRUE(value);
  char type[16];
  TEST_ASSERT_TRUE(nt4_topics_get_announced_type("/Canary/Test/LocalFlag", type, sizeof(type)));
  TEST_ASSERT_EQUAL_STRING("boolean", type);

  nt4_topics_set_bool_local("/Canary/Test/LocalFlag", false);
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/Canary/Test/LocalFlag", &value));
  TEST_ASSERT_FALSE(value);
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());  // the second set reused the entry
}

// A local topic is pinned: a server unannounce of the same name (a reconnect clearing the table) does
// not remove what the board mirrored itself.
// BEHAVIOR: SYSDIAG-006
static void test_a_bool_local_topic_survives_an_unannounce(void) {
  nt4_topics_set_bool_local("/Canary/Test/LocalFlag", true);
  // Neither the local-only id nor a server id with the same name removes it.
  TEST_ASSERT_FALSE(nt4_topics_unannounce(UINT32_MAX, "/Canary/Test/LocalFlag"));
  TEST_ASSERT_FALSE(nt4_topics_unannounce(7, "/Canary/Test/LocalFlag"));
  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/Canary/Test/LocalFlag", &value));
  TEST_ASSERT_TRUE(value);
}

static void test_set_string_local_updates_existing_entry_without_value_yet(void) {
  nt4_topics_announce(9, "/Canary/ActivePage", "string");
  TEST_ASSERT_FALSE(nt4_topics_has_value("/Canary/ActivePage"));

  nt4_topics_set_string_local("/Canary/ActivePage", "string", "CTRESwerve");

  char out[32];
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("CTRESwerve", out);
}

// The scenario nt4_topics_set_string_local() exists for: a client that
// both publishes AND subscribes to the same topic can't rely on the
// server echoing its own published value back -- see its own header
// comment. A local set must not disturb the entry's real server-assigned
// id: a later binary value frame using that id (as if from the server,
// even though in this test it's simulating one that would arrive from
// some OTHER client publishing the same topic) must still land on the
// same, single table entry.
static void test_set_string_local_preserves_existing_id_for_later_id_based_set(void) {
  nt4_topics_announce(9, "/Canary/ActivePage", "string");
  nt4_topics_set_string_local("/Canary/ActivePage", "string", "CTRESwerve");

  TEST_ASSERT_TRUE(nt4_topics_set_string(9, "FMS", 3));

  char out[32];
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("FMS", out);
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
}

static void test_set_string_local_value_exceeding_capacity_is_rejected(void) {
  char big[NT4_STRING_VALUE_MAX + 1];
  memset(big, 'a', sizeof(big) - 1);
  big[sizeof(big) - 1] = '\0';

  nt4_topics_set_string_local("/Canary/ActivePage", "string", big);

  TEST_ASSERT_FALSE(nt4_topics_has_value("/Canary/ActivePage"));
}

static void test_get_name_at_enumerates_in_insertion_order(void) {
  nt4_topics_announce(1, "/Robot/Pages/MyPage/GridCols", "int");
  nt4_topics_announce(2, "/Robot/Pages/MyPage/GridRows", "int");

  char out[NT4_TOPIC_NAME_MAX];
  TEST_ASSERT_TRUE(nt4_topics_get_name_at(0, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/Robot/Pages/MyPage/GridCols", out);
  TEST_ASSERT_TRUE(nt4_topics_get_name_at(1, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/Robot/Pages/MyPage/GridRows", out);
}

static void test_get_name_at_out_of_range_fails(void) {
  char out[NT4_TOPIC_NAME_MAX];
  TEST_ASSERT_FALSE(nt4_topics_get_name_at(0, out, sizeof(out)));

  nt4_topics_announce(1, "/x", "int");
  TEST_ASSERT_FALSE(nt4_topics_get_name_at(1, out, sizeof(out)));
}

static void test_get_name_at_output_buffer_too_small_fails(void) {
  nt4_topics_announce(1, "/FMSInfo/IsRedAlliance", "boolean");
  char out[4];
  TEST_ASSERT_FALSE(nt4_topics_get_name_at(0, out, sizeof(out)));
}

static void test_name_at_returns_same_string_as_copying_getter(void) {
  nt4_topics_announce(1, "/Robot/Pages/MyPage/GridCols", "int");
  nt4_topics_announce(2, "/Robot/Pages/MyPage/GridRows", "int");

  char out[NT4_TOPIC_NAME_MAX];
  TEST_ASSERT_TRUE(nt4_topics_get_name_at(0, out, sizeof(out)));
  const char *direct = nt4_topics_name_at(0);
  TEST_ASSERT_NOT_NULL(direct);
  TEST_ASSERT_EQUAL_STRING(out, direct);
  TEST_ASSERT_EQUAL_STRING("/Robot/Pages/MyPage/GridCols", direct);
  TEST_ASSERT_EQUAL_STRING("/Robot/Pages/MyPage/GridRows", nt4_topics_name_at(1));
}

static void test_name_at_out_of_range_returns_null(void) {
  TEST_ASSERT_NULL(nt4_topics_name_at(0));
  nt4_topics_announce(1, "/x", "int");
  TEST_ASSERT_NULL(nt4_topics_name_at(1));
}

static void test_name_at_pointer_survives_later_announces(void) {
  // The zero-copy contract: a name pointer stays valid (same bytes) as
  // more topics are announced -- slots only append, never reorder.
  nt4_topics_announce(1, "/a", "int");
  const char *first = nt4_topics_name_at(0);
  nt4_topics_announce(2, "/b", "int");
  nt4_topics_announce(3, "/c", "int");
  TEST_ASSERT_EQUAL_STRING("/a", first);
  TEST_ASSERT_EQUAL_STRING("/a", nt4_topics_name_at(0));
}

// BEHAVIOR: NT4-CONN-006
static void test_revision_starts_at_zero_and_bumps_only_on_new_topic(void) {
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_revision());

  nt4_topics_announce(1, "/a", "int");
  const uint32_t after_first = nt4_topics_revision();
  TEST_ASSERT_EQUAL_UINT32(1, after_first);

  // A re-announce of an existing name (e.g. a reconnect re-delivering the
  // same topic with a new per-connection id) must NOT bump the revision:
  // a scan gated on it has nothing new to discover.
  nt4_topics_announce(99, "/a", "int");
  TEST_ASSERT_EQUAL_UINT32(after_first, nt4_topics_revision());

  // A genuinely new topic does bump it.
  nt4_topics_announce(2, "/b", "int");
  TEST_ASSERT_EQUAL_UINT32(after_first + 1, nt4_topics_revision());
}

// A topic republished as a different type is a real change: anything that
// inferred something from the old type has to look again.
// BEHAVIOR: NT4-CONN-006
static void test_revision_bumps_on_type_change_reannounce(void) {
  nt4_topics_announce(1, "/a", "string");
  const uint32_t before = nt4_topics_revision();
  nt4_topics_announce(2, "/a", "int");
  TEST_ASSERT_EQUAL_UINT32(before + 1, nt4_topics_revision());
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  char type[16];
  TEST_ASSERT_TRUE(nt4_topics_get_announced_type("/a", type, sizeof(type)));
  TEST_ASSERT_EQUAL_STRING("int", type);
}

// BEHAVIOR: NT4-CONN-006
static void test_revision_ignores_value_updates(void) {
  nt4_topics_announce(1, "/a", "double");
  const uint32_t before = nt4_topics_revision();
  TEST_ASSERT_TRUE(nt4_topics_set_double(1, 3.5));
  TEST_ASSERT_EQUAL_UINT32(before, nt4_topics_revision());
}

// BEHAVIOR: NT4-CONN-006
static void test_revision_bumps_on_local_string_create(void) {
  // nt4_topics_set_string_local() can create a new entry (self-published
  // topics like ActivePage) -- that's a new topic a scan could discover,
  // so it must bump the revision too.
  const uint32_t before = nt4_topics_revision();
  nt4_topics_set_string_local("/Canary/ActivePage", "string", "FMS");
  TEST_ASSERT_EQUAL_UINT32(before + 1, nt4_topics_revision());
  // Updating the same local topic again must not bump it.
  const uint32_t after_create = nt4_topics_revision();
  nt4_topics_set_string_local("/Canary/ActivePage", "string", "Field");
  TEST_ASSERT_EQUAL_UINT32(after_create, nt4_topics_revision());
}

static void test_revision_resets_with_the_table(void) {
  nt4_topics_announce(1, "/a", "int");
  TEST_ASSERT_TRUE(nt4_topics_revision() > 0);
  nt4_topics_reset();
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_revision());
}

static void test_get_announced_type_available_before_any_value(void) {
  nt4_topics_announce(1, "/DriveState/Pose", "struct:Pose2d");

  char out[NT4_TOPIC_TYPE_MAX];
  TEST_ASSERT_TRUE(nt4_topics_get_announced_type("/DriveState/Pose", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("struct:Pose2d", out);
  // No value has been published for this topic yet.
  TEST_ASSERT_FALSE(nt4_topics_has_value("/DriveState/Pose"));
}

static void test_get_announced_type_unknown_name_fails(void) {
  char out[NT4_TOPIC_TYPE_MAX];
  TEST_ASSERT_FALSE(nt4_topics_get_announced_type("/nope", out, sizeof(out)));
}

static void test_get_announced_type_output_buffer_too_small_fails(void) {
  nt4_topics_announce(1, "/x", "boolean");
  char out[3];
  TEST_ASSERT_FALSE(nt4_topics_get_announced_type("/x", out, sizeof(out)));
}

static void test_readiness_states(void) {
  TEST_ASSERT_EQUAL_INT(NT4_TOPIC_ABSENT, nt4_topics_readiness("/x", NT4_VALUE_BOOLEAN));

  nt4_topics_announce(7, "/x", "boolean");
  TEST_ASSERT_EQUAL_INT(NT4_TOPIC_PENDING, nt4_topics_readiness("/x", NT4_VALUE_BOOLEAN));

  nt4_topics_set_bool(7, true);
  TEST_ASSERT_EQUAL_INT(NT4_TOPIC_READY, nt4_topics_readiness("/x", NT4_VALUE_BOOLEAN));
  // Right topic, wrong expected type.
  TEST_ASSERT_EQUAL_INT(NT4_TOPIC_PENDING, nt4_topics_readiness("/x", NT4_VALUE_INT));
}

#if NT4_TOPIC_AGE_TRACKING
static uint32_t s_fake_now;
static uint32_t fake_clock(void) {
  return s_fake_now;
}

static void test_updated_ms_unannounced_topic_fails(void) {
  uint32_t updated_ms = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_updated_ms("/nope", &updated_ms));
}

static void test_updated_ms_announced_but_no_value_fails(void) {
  nt4_topics_announce(1, "/x", "boolean");
  uint32_t updated_ms = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_updated_ms("/x", &updated_ms));
}

static void test_updated_ms_reflects_clock_at_time_of_each_set(void) {
  nt4_topics_set_clock(fake_clock);
  nt4_topics_announce(1, "/x", "boolean");

  s_fake_now = 12345;
  TEST_ASSERT_TRUE(nt4_topics_set_bool(1, true));
  uint32_t updated_ms = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_updated_ms("/x", &updated_ms));
  TEST_ASSERT_EQUAL_UINT32(12345, updated_ms);

  s_fake_now = 54321;
  TEST_ASSERT_TRUE(nt4_topics_set_bool(1, false));
  TEST_ASSERT_TRUE(nt4_topics_get_updated_ms("/x", &updated_ms));
  TEST_ASSERT_EQUAL_UINT32(54321, updated_ms);

  nt4_topics_set_clock(NULL);  // don't leak a stale clock into later tests
}

static void test_updated_ms_with_no_clock_registered_reads_zero(void) {
  nt4_topics_announce(1, "/x", "boolean");
  TEST_ASSERT_TRUE(nt4_topics_set_bool(1, true));

  uint32_t updated_ms = 123;  // poisoned, to prove it gets overwritten
  TEST_ASSERT_TRUE(nt4_topics_get_updated_ms("/x", &updated_ms));
  TEST_ASSERT_EQUAL_UINT32(0, updated_ms);
}
#endif  // NT4_TOPIC_AGE_TRACKING

static void test_table_full_drops_new_topic_but_keeps_existing(void) {
  char name[16];
  for (uint32_t i = 0; i < NT4_MAX_TOPICS; ++i) {
    snprintf(name, sizeof(name), "/t%lu", (unsigned long)i);
    nt4_topics_announce(i, name, "int");
  }
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_TOPICS, nt4_topics_count());

  nt4_topics_announce(1000, "/overflow", "int");  // table is full
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_TOPICS, nt4_topics_count());
  TEST_ASSERT_FALSE(nt4_topics_has_value("/overflow"));

  // Existing topics are unaffected.
  TEST_ASSERT_TRUE(nt4_topics_set_int(0, 123));
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/t0", &value));
  TEST_ASSERT_EQUAL_INT64(123, value);
}

// A full table drops announces for new names -- and counts them, since the
// topic can then never update (see nt4_topics_dropped_announces()).
static void test_full_table_counts_dropped_announces(void) {
  char name[32];
  for (uint32_t i = 0; i < NT4_MAX_TOPICS + 3; ++i) {
    snprintf(name, sizeof(name), "/t/%lu", (unsigned long)i);
    nt4_topics_announce(i + 1, name, "double");
  }
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_TOPICS, nt4_topics_count());
  TEST_ASSERT_EQUAL_UINT32(3, nt4_topics_dropped_announces());
  nt4_topics_announce(1, "/t/0", "double");  // re-announce of a known name isn't a drop
  TEST_ASSERT_EQUAL_UINT32(3, nt4_topics_dropped_announces());
  nt4_topics_reset();
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_dropped_announces());
}

// Raw values are hex-dumped on the trace log channel (UDP only), so at most once per
// NT4_RAW_DUMP_INTERVAL_MS per topic, not once per value (a 250 Hz struct topic would
// otherwise queue 250 lines a second and crowd the log queue). The state lives in a small
// table keyed by topic id, not in every topic slot.
static int s_raw_dumps = 0;
static char s_last_raw_dump[256];
static void count_raw_dump(const char *line, size_t len) {
  (void)len;
  if (strstr(line, "<raw ") == NULL) {
    return;  // the transport also sees the table's other log lines (announces, ...)
  }
  ++s_raw_dumps;
  snprintf(s_last_raw_dump, sizeof(s_last_raw_dump), "%s", line);
}
static uint32_t s_dump_clock_ms = 0;
static uint32_t dump_clock(void) {
  return s_dump_clock_ms;
}

static void begin_raw_dump_capture(void) {
  s_raw_dumps = 0;
  s_last_raw_dump[0] = '\0';
  s_dump_clock_ms = 5000;
  debug_log_set_transport(count_raw_dump);
  nt4_topics_set_clock(dump_clock);
}

static void end_raw_dump_capture(void) {
  debug_log_set_transport(NULL);
  nt4_topics_set_clock(NULL);
}

// BEHAVIOR: LOG-004
static void test_raw_value_dumps_are_rate_limited_per_topic(void) {
  const uint8_t bytes[] = {0x01, 0x02};
  begin_raw_dump_capture();
  nt4_topics_announce(1, "/a", "raw");
  nt4_topics_announce(2, "/b", "raw");

  TEST_ASSERT_TRUE(nt4_topics_set_raw(1, bytes, sizeof(bytes)));  // first value: dumped
  TEST_ASSERT_EQUAL_INT(1, s_raw_dumps);
  for (int i = 0; i < 100; ++i) {  // 250 Hz for 0.4 s: none dumped
    s_dump_clock_ms += 4;
    TEST_ASSERT_TRUE(nt4_topics_set_raw(1, bytes, sizeof(bytes)));
  }
  TEST_ASSERT_EQUAL_INT(1, s_raw_dumps);
  TEST_ASSERT_TRUE(nt4_topics_set_raw(2, bytes, sizeof(bytes)));  // another topic's first
  TEST_ASSERT_EQUAL_INT(2, s_raw_dumps);

  s_dump_clock_ms = 5000 + NT4_RAW_DUMP_INTERVAL_MS;  // interval over: dumped again
  TEST_ASSERT_TRUE(nt4_topics_set_raw(1, bytes, sizeof(bytes)));
  TEST_ASSERT_EQUAL_INT(3, s_raw_dumps);
  TEST_ASSERT_NOT_NULL(
      strstr(s_last_raw_dump, "/a = <raw 2 bytes: 01 02 > (101 updates since the last dump)"));

  // The values themselves are always stored.
  uint8_t out[4];
  size_t out_len = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_raw("/a", out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(2, out_len);

  end_raw_dump_capture();
}

// BEHAVIOR: LOG-004
static void test_raw_dumps_are_bounded_when_more_topics_are_raw_than_the_table_holds(void) {
  const uint8_t bytes[] = {0x07};
  begin_raw_dump_capture();
  char name[16];
  for (uint32_t id = 1; id <= NT4_RAW_DUMP_TRACKED + 1; ++id) {
    snprintf(name, sizeof(name), "/raw/%lu", (unsigned long)id);
    nt4_topics_announce(id, name, "raw");
    TEST_ASSERT_TRUE(nt4_topics_set_raw(id, bytes, sizeof(bytes)));
  }
  // The first NT4_RAW_DUMP_TRACKED topics dump; the next one is not logged at all...
  TEST_ASSERT_EQUAL_INT(NT4_RAW_DUMP_TRACKED, s_raw_dumps);
  // ...however often and however late it updates, so a flood of raw topics cannot flood the log.
  s_dump_clock_ms += 10 * NT4_RAW_DUMP_INTERVAL_MS;
  for (int i = 0; i < 50; ++i) {
    TEST_ASSERT_TRUE(nt4_topics_set_raw(NT4_RAW_DUMP_TRACKED + 1, bytes, sizeof(bytes)));
  }
  TEST_ASSERT_EQUAL_INT(NT4_RAW_DUMP_TRACKED, s_raw_dumps);
  // Its value is stored regardless.
  uint8_t out[4];
  size_t out_len = 0;
  snprintf(name, sizeof(name), "/raw/%lu", (unsigned long)(NT4_RAW_DUMP_TRACKED + 1));
  TEST_ASSERT_TRUE(nt4_topics_get_raw(name, out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(1, out_len);
  end_raw_dump_capture();
}

// BEHAVIOR: LOG-004
static void test_a_reset_forgets_which_raw_topics_were_dumped(void) {
  const uint8_t bytes[] = {0x01};
  begin_raw_dump_capture();
  nt4_topics_announce(1, "/a", "raw");
  TEST_ASSERT_TRUE(nt4_topics_set_raw(1, bytes, sizeof(bytes)));
  TEST_ASSERT_EQUAL_INT(1, s_raw_dumps);

  nt4_topics_reset();
  nt4_topics_announce(1, "/a", "raw");
  TEST_ASSERT_TRUE(
      nt4_topics_set_raw(1, bytes, sizeof(bytes)));  // same clock reading: a first value again
  TEST_ASSERT_EQUAL_INT(2, s_raw_dumps);
  end_raw_dump_capture();
}

// BEHAVIOR: LOG-004
static void test_raw_dump_state_follows_the_topic_id_when_slots_move(void) {
  const uint8_t bytes[] = {0x01};
  begin_raw_dump_capture();
  nt4_topics_announce(1, "/a", "raw");
  nt4_topics_announce(2, "/b", "raw");
  TEST_ASSERT_TRUE(nt4_topics_set_raw(1, bytes, sizeof(bytes)));
  TEST_ASSERT_TRUE(nt4_topics_set_raw(2, bytes, sizeof(bytes)));
  TEST_ASSERT_EQUAL_INT(2, s_raw_dumps);

  // Unannouncing "/a" moves "/b" into its slot; "/b" must keep its own rate-limit state.
  TEST_ASSERT_TRUE(nt4_topics_unannounce(1, "/a"));
  s_dump_clock_ms += 10;
  TEST_ASSERT_TRUE(nt4_topics_set_raw(2, bytes, sizeof(bytes)));
  TEST_ASSERT_EQUAL_INT(2, s_raw_dumps);  // still inside "/b"'s interval: not dumped again
  end_raw_dump_capture();
}

// nt4_topics_generation_ref(): 0 with no value, then a new number on every
// store (an identical value included), per topic, and never a number from
// before a reset.
static void test_generation_changes_on_every_store_and_only_then(void) {
  nt4_topic_ref_t ref = {0};
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_generation_ref(&ref, "/g"));  // unknown
  nt4_topics_announce(7, "/g", "double");
  nt4_topics_announce(8, "/other", "double");
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_generation_ref(&ref, "/g"));  // no value yet

  TEST_ASSERT_TRUE(nt4_topics_set_double(7, 1.0));
  const uint32_t first = nt4_topics_generation_ref(&ref, "/g");
  TEST_ASSERT_NOT_EQUAL_UINT32(0, first);
  TEST_ASSERT_EQUAL_UINT32(first, nt4_topics_generation_ref(&ref, "/g"));  // nothing new

  TEST_ASSERT_TRUE(nt4_topics_set_double(8, 5.0));  // another topic's store
  TEST_ASSERT_EQUAL_UINT32(first, nt4_topics_generation_ref(&ref, "/g"));

  TEST_ASSERT_TRUE(nt4_topics_set_double(7, 1.0));  // same value, still new
  const uint32_t second = nt4_topics_generation_ref(&ref, "/g");
  TEST_ASSERT_NOT_EQUAL_UINT32(first, second);

  nt4_topics_reset();
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_generation_ref(&ref, "/g"));
  nt4_topics_announce(9, "/g", "double");
  TEST_ASSERT_TRUE(nt4_topics_set_double(9, 1.0));
  const uint32_t after_reset = nt4_topics_generation_ref(&ref, "/g");
  TEST_ASSERT_NOT_EQUAL_UINT32(0, after_reset);
  TEST_ASSERT_NOT_EQUAL_UINT32(first, after_reset);
  TEST_ASSERT_NOT_EQUAL_UINT32(second, after_reset);
}

static void test_raw_ref_reads_like_by_name_getter(void) {
  const uint8_t bytes[] = {9, 8, 7};
  nt4_topic_ref_t ref = {0};
  uint8_t out[8];
  size_t out_len = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_raw_ref(&ref, "/r", out, sizeof(out), &out_len));
  nt4_topics_announce(3, "/r", "raw");
  TEST_ASSERT_TRUE(nt4_topics_set_raw(3, bytes, sizeof(bytes)));
  TEST_ASSERT_TRUE(nt4_topics_get_raw_ref(&ref, "/r", out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(3, out_len);
  TEST_ASSERT_EQUAL_UINT8_ARRAY(bytes, out, 3);
  TEST_ASSERT_FALSE(nt4_topics_get_raw_ref(&ref, "/r", out, 2, &out_len));  // too small
}

// ---- unannounce / eviction -------------------------------------------------

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_removes_topic_by_name(void) {
  nt4_topics_announce(1, "/a", "int");
  nt4_topics_announce(2, "/b", "double");
  TEST_ASSERT_TRUE(nt4_topics_set_int(1, 5));
  TEST_ASSERT_TRUE(nt4_topics_set_double(2, 1.5));

  TEST_ASSERT_TRUE(nt4_topics_unannounce(1, "/a"));
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  int64_t i;
  char type[16];
  TEST_ASSERT_FALSE(nt4_topics_get_int("/a", &i));
  TEST_ASSERT_FALSE(nt4_topics_has_value("/a"));
  TEST_ASSERT_FALSE(nt4_topics_get_announced_type("/a", type, sizeof(type)));
  TEST_ASSERT_EQUAL(NT4_TOPIC_ABSENT, nt4_topics_readiness("/a", NT4_VALUE_INT));
  TEST_ASSERT_FALSE(nt4_topics_set_int(1, 6));  // values for the dead id are unknown
  // The survivor (moved into the freed slot) is intact and still found by
  // both name and id.
  double d;
  TEST_ASSERT_TRUE(nt4_topics_get_double("/b", &d));
  TEST_ASSERT_EQUAL_DOUBLE(1.5, d);
  TEST_ASSERT_TRUE(nt4_topics_set_double(2, 2.5));
  TEST_ASSERT_EQUAL_STRING("/b", nt4_topics_name_at(0));
  TEST_ASSERT_NULL(nt4_topics_name_at(1));
}

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_unknown_id_or_mismatched_name_is_a_noop(void) {
  nt4_topics_announce(1, "/a", "int");
  TEST_ASSERT_FALSE(nt4_topics_unannounce(77, "/a"));
  // A stale id (the new session gave id 1 to something else) must not evict
  // the topic that merely still carries it.
  TEST_ASSERT_FALSE(nt4_topics_unannounce(1, "/other"));
  TEST_ASSERT_FALSE(nt4_topics_unannounce(1, NULL));
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  TEST_ASSERT_EQUAL(NT4_TOPIC_PENDING, nt4_topics_readiness("/a", NT4_VALUE_INT));
}

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_then_reannounce_under_new_id_and_type(void) {
  nt4_topics_announce(1, "/a", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(1, 5));
  const uint32_t rev = nt4_topics_revision();
  TEST_ASSERT_TRUE(nt4_topics_unannounce(1, "/a"));
  TEST_ASSERT_EQUAL_UINT32(rev, nt4_topics_revision());  // removal is not "something new"

  nt4_topics_announce(9, "/a", "double");
  TEST_ASSERT_EQUAL_UINT32(rev + 1, nt4_topics_revision());  // but the return is
  // No leftover value from the old incarnation.
  TEST_ASSERT_FALSE(nt4_topics_has_value("/a"));
  TEST_ASSERT_TRUE(nt4_topics_set_double(9, 4.0));
  double d;
  TEST_ASSERT_TRUE(nt4_topics_get_double("/a", &d));
  TEST_ASSERT_EQUAL_DOUBLE(4.0, d);
  char type[16];
  TEST_ASSERT_TRUE(nt4_topics_get_announced_type("/a", type, sizeof(type)));
  TEST_ASSERT_EQUAL_STRING("double", type);
  TEST_ASSERT_FALSE(nt4_topics_set_int(1, 1));
}

// The server sends no unannounce for a topic the board only published (it never subscribed to it),
// and a pinned entry refuses one, so an id can outlive its topic here. When the server gives that id
// to another topic, the new one gets the values.
// BEHAVIOR: NT4-CONN-016
static void test_an_id_given_to_a_new_topic_is_taken_from_the_entry_that_held_it(void) {
  nt4_topics_announce(1388, "/Canary/Status/DebugLog", "string");  // published, later withdrawn
  nt4_topics_announce(1388, "/Canary/ExcludedPages", "string");
  TEST_ASSERT_TRUE(nt4_topics_set_string(1388, "x", 1));
  char text[8] = "";
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Canary/ExcludedPages", text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("x", text);
  TEST_ASSERT_FALSE(nt4_topics_get_string("/Canary/Status/DebugLog", text, sizeof(text)));
}

// The same when the new holder of the id is an existing entry announced again, and when the old
// holder is one the board pinned by writing it itself: it keeps its value and takes a new id later.
// BEHAVIOR: NT4-CONN-016
static void test_a_reused_id_is_taken_from_a_pinned_entry_which_keeps_its_value(void) {
  nt4_topics_set_string_local("/Canary/ActivePage", "string", "FMS");
  nt4_topics_announce(1388, "/Canary/ActivePage", "string");
  nt4_topics_announce(5, "/Canary/BootselMode", "boolean");
  nt4_topics_announce(1388, "/Canary/BootselMode", "boolean");
  TEST_ASSERT_TRUE(nt4_topics_set_bool(1388, true));
  bool value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/Canary/BootselMode", &value));
  TEST_ASSERT_TRUE(value);
  char text[8] = "";
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Canary/ActivePage", text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("FMS", text);

  nt4_topics_announce(9, "/Canary/ActivePage", "string");
  TEST_ASSERT_TRUE(nt4_topics_set_string(9, "Radio", 5));
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Canary/ActivePage", text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("Radio", text);
}

// A topic the full table drops still has its id: the entry that held it gives it up all the same.
// BEHAVIOR: NT4-CONN-016
static void test_a_dropped_announce_still_takes_its_id_from_the_old_entry(void) {
  char name[16];
  for (int i = 0; i < NT4_MAX_TOPICS; ++i) {
    snprintf(name, sizeof(name), "/t%d", i);
    nt4_topics_announce((uint32_t)(100 + i), name, "int");
  }
  nt4_topics_announce(100, "/one-too-many", "int");
  TEST_ASSERT_FALSE(nt4_topics_set_int(100, 1));
}

// The two ids the table keeps for itself are never a server's: announcing one must neither spin on
// the entries that carry it nor take anything from them.
// BEHAVIOR: NT4-CONN-016
static void test_an_announce_of_a_reserved_id_returns(void) {
  nt4_topics_announce(1, "/a", "int");
  nt4_topics_announce(2, "/b", "int");
  nt4_topics_forget_ids();  // both now carry the stale id
  nt4_topics_announce(UINT32_MAX - 1, "/c", "int");
  nt4_topics_announce(UINT32_MAX, "/d", "int");
  nt4_topics_announce(3, "/a", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(3, 7));
  int64_t value = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/a", &value));
  TEST_ASSERT_EQUAL_INT64(7, value);
}

// BEHAVIOR: NT4-CONN-014
static void test_an_id_reused_by_a_new_session_feeds_only_the_new_topic(void) {
  // Session 1 publishes /old under id 15; the table survives the reconnect.
  nt4_topics_announce(15, "/old", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(15, 1));
  nt4_topics_forget_ids();  // the connection ended
  // Session 2's server hands id 15 to /new.
  nt4_topics_announce(15, "/new", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(15, 2));
  int64_t v = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/new", &v));
  TEST_ASSERT_EQUAL_INT64(2, v);
  TEST_ASSERT_TRUE(nt4_topics_get_int("/old", &v));
  TEST_ASSERT_EQUAL_INT64(1, v);  // the old value is kept, not overwritten
  // /old comes back under a new id: it works again.
  nt4_topics_announce(16, "/old", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(16, 3));
  TEST_ASSERT_TRUE(nt4_topics_get_int("/old", &v));
  TEST_ASSERT_EQUAL_INT64(3, v);
  TEST_ASSERT_TRUE(nt4_topics_get_int("/new", &v));
  TEST_ASSERT_EQUAL_INT64(2, v);
}

// BEHAVIOR: NT4-CONN-014
static void test_a_reused_id_never_reaches_a_pinned_topic(void) {
  nt4_topics_set_string_local("/Canary/ActivePage", "string", "Swerve");  // pinned
  nt4_topics_announce(5, "/Canary/ActivePage", "string");                 // the server's id for it
  nt4_topics_forget_ids();                                                // the connection ended
  nt4_topics_announce(5, "/new", "int");  // a new session reuses id 5
  TEST_ASSERT_TRUE(nt4_topics_set_int(5, 7));
  int64_t v = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/new", &v));
  TEST_ASSERT_EQUAL_INT64(7, v);
  char out[16];
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Canary/ActivePage", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("Swerve", out);
}

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_churn_never_fills_the_table(void) {
  // 5 x the table size in distinct names, each live only briefly.
  for (uint32_t n = 0; n < 5 * NT4_MAX_TOPICS; ++n) {
    char name[32];
    snprintf(name, sizeof(name), "/churn/%lu", (unsigned long)n);
    nt4_topics_announce(1000 + n, name, "int");
    TEST_ASSERT_TRUE(nt4_topics_set_int(1000 + n, (int64_t)n));
    if (n >= 10) {  // keep a sliding window of 10 live topics
      char old[32];
      snprintf(old, sizeof(old), "/churn/%lu", (unsigned long)(n - 10));
      TEST_ASSERT_TRUE(nt4_topics_unannounce(1000 + n - 10, old));
      int64_t v;
      TEST_ASSERT_FALSE(nt4_topics_get_int(old, &v));
    }
  }
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_dropped_announces());
  TEST_ASSERT_EQUAL_size_t(10, nt4_topics_count());
  int64_t v;
  char last[32];
  snprintf(last, sizeof(last), "/churn/%lu", (unsigned long)(5 * NT4_MAX_TOPICS - 1));
  TEST_ASSERT_TRUE(nt4_topics_get_int(last, &v));
  TEST_ASSERT_EQUAL_INT64(5 * NT4_MAX_TOPICS - 1, v);
}

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_frees_a_full_table(void) {
  for (uint32_t n = 0; n < NT4_MAX_TOPICS; ++n) {
    char name[32];
    snprintf(name, sizeof(name), "/t/%lu", (unsigned long)n);
    nt4_topics_announce(n, name, "int");
  }
  nt4_topics_announce(5000, "/extra", "int");
  TEST_ASSERT_EQUAL_UINT32(1, nt4_topics_dropped_announces());
  TEST_ASSERT_TRUE(nt4_topics_unannounce(100, "/t/100"));
  nt4_topics_announce(5001, "/extra", "int");
  TEST_ASSERT_EQUAL_UINT32(1, nt4_topics_dropped_announces());  // not dropped this time
  TEST_ASSERT_TRUE(nt4_topics_set_int(5001, 7));
  int64_t v;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/extra", &v));
  // Every other topic is still addressable by name and id after the compaction.
  for (uint32_t n = 0; n < NT4_MAX_TOPICS; ++n) {
    if (n == 100)
      continue;
    char name[32];
    snprintf(name, sizeof(name), "/t/%lu", (unsigned long)n);
    TEST_ASSERT_TRUE(nt4_topics_set_int(n, (int64_t)n));
    TEST_ASSERT_TRUE(nt4_topics_get_int(name, &v));
    TEST_ASSERT_EQUAL_INT64((int64_t)n, v);
  }
}

// BEHAVIOR: NT4-CONN-010
static void test_cached_ref_never_reads_another_topics_value(void) {
  nt4_topics_announce(1, "/a", "int");
  nt4_topics_announce(2, "/b", "int");
  nt4_topics_announce(3, "/c", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(1, 111));
  TEST_ASSERT_TRUE(nt4_topics_set_int(2, 222));
  TEST_ASSERT_TRUE(nt4_topics_set_int(3, 333));

  nt4_topic_ref_t ref_a = {0}, ref_c = {0};
  int64_t v;
  TEST_ASSERT_TRUE(nt4_topics_get_int_ref(&ref_a, "/a", &v));
  TEST_ASSERT_EQUAL_INT64(111, v);
  TEST_ASSERT_TRUE(nt4_topics_get_int_ref(&ref_c, "/c", &v));
  const uint32_t gen_a = nt4_topics_generation_ref(&ref_a, "/a");
  TEST_ASSERT_NOT_EQUAL(0, gen_a);

  // /a dies; /c (last slot) is moved into /a's slot, and a new topic then
  // takes the vacated last slot.
  TEST_ASSERT_TRUE(nt4_topics_unannounce(1, "/a"));
  nt4_topics_announce(4, "/d", "int");
  TEST_ASSERT_TRUE(nt4_topics_set_int(4, 444));

  TEST_ASSERT_FALSE(nt4_topics_get_int_ref(&ref_a, "/a", &v));  // not 333, not 444
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_generation_ref(&ref_a, "/a"));
  TEST_ASSERT_TRUE(nt4_topics_get_int_ref(&ref_c, "/c", &v));  // moved, still /c's own value
  TEST_ASSERT_EQUAL_INT64(333, v);

  // /a comes back (new id): the ref picks it up by name, with a fresh
  // generation, and no value until one arrives.
  nt4_topics_announce(8, "/a", "int");
  TEST_ASSERT_FALSE(nt4_topics_get_int_ref(&ref_a, "/a", &v));
  TEST_ASSERT_TRUE(nt4_topics_set_int(8, 999));
  TEST_ASSERT_TRUE(nt4_topics_get_int_ref(&ref_a, "/a", &v));
  TEST_ASSERT_EQUAL_INT64(999, v);
  TEST_ASSERT_NOT_EQUAL(gen_a, nt4_topics_generation_ref(&ref_a, "/a"));
}

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_frees_the_string_array_pool_slot(void) {
  const uint8_t packed[] = {'m', 'j', 'p', 'g', ':', 'x', 0};
  for (int round = 0; round < 3 * NT4_STRING_ARRAY_POOL_SIZE; ++round) {
    char name[32];
    snprintf(name, sizeof(name), "/CameraPublisher/c%d/streams", round);
    nt4_topics_announce(100 + (uint32_t)round, name, "string[]");
    TEST_ASSERT_TRUE(nt4_topics_set_string_array(100 + (uint32_t)round, packed, sizeof(packed), 1));
    size_t count = 0;
    TEST_ASSERT_TRUE(nt4_topics_get_string_array_count(name, &count));
    TEST_ASSERT_EQUAL_size_t(1, count);
    TEST_ASSERT_TRUE(nt4_topics_unannounce(100 + (uint32_t)round, name));
    TEST_ASSERT_FALSE(nt4_topics_get_string_array_count(name, &count));
  }
  // A re-created topic must not inherit the freed entry's contents.
  nt4_topics_announce(7, "/CameraPublisher/fresh/streams", "string[]");
  size_t count;
  TEST_ASSERT_FALSE(nt4_topics_get_string_array_count("/CameraPublisher/fresh/streams", &count));
}

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_never_evicts_local_topics(void) {
  nt4_topics_set_string_local("/Canary/ActivePage", "string", "FMS");
  nt4_topics_set_double_local("/sys/battery", 12.5);
  TEST_ASSERT_FALSE(nt4_topics_unannounce(UINT32_MAX, "/Canary/ActivePage"));
  // Even once a real server announce has given the local topic a real id.
  nt4_topics_announce(5, "/Canary/ActivePage", "string");
  TEST_ASSERT_FALSE(nt4_topics_unannounce(5, "/Canary/ActivePage"));
  char s[16];
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Canary/ActivePage", s, sizeof(s)));
  TEST_ASSERT_EQUAL_STRING("FMS", s);
  double d;
  TEST_ASSERT_TRUE(nt4_topics_get_double("/sys/battery", &d));
  TEST_ASSERT_EQUAL_size_t(2, nt4_topics_count());
}

// BEHAVIOR: NT4-CONN-010
static void test_unannounce_is_leading_slash_insensitive_like_lookups(void) {
  nt4_topics_announce(1, "/a", "int");
  TEST_ASSERT_TRUE(nt4_topics_unannounce(1, "a"));
  TEST_ASSERT_EQUAL_size_t(0, nt4_topics_count());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_unannounce_removes_topic_by_name);
  RUN_TEST(test_unannounce_unknown_id_or_mismatched_name_is_a_noop);
  RUN_TEST(test_unannounce_then_reannounce_under_new_id_and_type);
  RUN_TEST(test_an_id_reused_by_a_new_session_feeds_only_the_new_topic);
  RUN_TEST(test_a_reused_id_never_reaches_a_pinned_topic);
  RUN_TEST(test_unannounce_churn_never_fills_the_table);
  RUN_TEST(test_unannounce_frees_a_full_table);
  RUN_TEST(test_cached_ref_never_reads_another_topics_value);
  RUN_TEST(test_unannounce_frees_the_string_array_pool_slot);
  RUN_TEST(test_unannounce_never_evicts_local_topics);
  RUN_TEST(test_unannounce_is_leading_slash_insensitive_like_lookups);
  RUN_TEST(test_raw_value_dumps_are_rate_limited_per_topic);
  RUN_TEST(test_raw_dumps_are_bounded_when_more_topics_are_raw_than_the_table_holds);
  RUN_TEST(test_a_reset_forgets_which_raw_topics_were_dumped);
  RUN_TEST(test_raw_dump_state_follows_the_topic_id_when_slots_move);
  RUN_TEST(test_generation_changes_on_every_store_and_only_then);
  RUN_TEST(test_raw_ref_reads_like_by_name_getter);
  RUN_TEST(test_unannounced_name_has_no_value);
  RUN_TEST(test_a_dropped_announce_still_takes_its_id_from_the_old_entry);
  RUN_TEST(test_an_announce_of_a_reserved_id_returns);
  RUN_TEST(test_an_id_given_to_a_new_topic_is_taken_from_the_entry_that_held_it);
  RUN_TEST(test_a_reused_id_is_taken_from_a_pinned_entry_which_keeps_its_value);
  RUN_TEST(test_announce_then_set_bool_then_get);
  RUN_TEST(test_set_value_for_unannounced_id_fails);
  RUN_TEST(test_get_wrong_type_fails);
  RUN_TEST(test_name_lookup_ignores_one_leading_slash_mismatch);
  RUN_TEST(test_announce_matches_local_entry_created_without_leading_slash);
  RUN_TEST(test_full_table_every_topic_found_by_name_and_id);
  RUN_TEST(test_reconnect_with_shuffled_ids_routes_values_to_right_topics);
  RUN_TEST(test_reset_clears_lookup_indexes);
  RUN_TEST(test_topic_ref_finds_topic_once_announced_and_tracks_values);
  RUN_TEST(test_topic_ref_finds_local_topic_and_reads_bool);
  RUN_TEST(test_topic_ref_survives_reset);
  RUN_TEST(test_numeric_topic_refs_read_values_and_survive_reset);
  RUN_TEST(test_name_lookup_does_not_match_different_topic_by_leaf_alone);
  RUN_TEST(test_announce_updates_existing_topic_by_name_on_id_change);
  RUN_TEST(test_string_value_exactly_at_capacity_is_rejected);
  RUN_TEST(test_get_string_output_buffer_too_small_fails);
  RUN_TEST(test_set_string_local_creates_entry_readable_by_name);
  RUN_TEST(test_set_bool_local_creates_a_boolean_entry_that_follows_each_set);
  RUN_TEST(test_a_bool_local_topic_survives_an_unannounce);
  RUN_TEST(test_set_string_local_updates_existing_entry_without_value_yet);
  RUN_TEST(test_set_string_local_preserves_existing_id_for_later_id_based_set);
  RUN_TEST(test_set_string_local_value_exceeding_capacity_is_rejected);
  RUN_TEST(test_announce_then_set_raw_then_get);
  RUN_TEST(test_get_raw_wrong_type_fails);
  RUN_TEST(test_get_raw_output_buffer_too_small_fails);
  RUN_TEST(test_set_raw_value_exceeding_capacity_is_rejected);
  RUN_TEST(test_announce_then_set_string_array_then_get);
  RUN_TEST(test_string_array_topic_ref_reads_updated_values);
  RUN_TEST(test_string_array_index_out_of_range_fails);
  RUN_TEST(test_get_string_array_wrong_type_fails);
  RUN_TEST(test_set_string_array_too_many_elements_is_rejected);
  RUN_TEST(test_set_string_array_exceeding_storage_capacity_is_rejected);
  RUN_TEST(test_set_string_array_real_systemcore_streams_value);
  RUN_TEST(test_get_name_at_enumerates_in_insertion_order);
  RUN_TEST(test_get_name_at_out_of_range_fails);
  RUN_TEST(test_get_name_at_output_buffer_too_small_fails);
  RUN_TEST(test_name_at_returns_same_string_as_copying_getter);
  RUN_TEST(test_name_at_out_of_range_returns_null);
  RUN_TEST(test_name_at_pointer_survives_later_announces);
  RUN_TEST(test_revision_starts_at_zero_and_bumps_only_on_new_topic);
  RUN_TEST(test_revision_bumps_on_type_change_reannounce);
  RUN_TEST(test_revision_ignores_value_updates);
  RUN_TEST(test_revision_bumps_on_local_string_create);
  RUN_TEST(test_revision_resets_with_the_table);
  RUN_TEST(test_get_announced_type_available_before_any_value);
  RUN_TEST(test_get_announced_type_unknown_name_fails);
  RUN_TEST(test_get_announced_type_output_buffer_too_small_fails);
  RUN_TEST(test_readiness_states);
#if NT4_TOPIC_AGE_TRACKING
  RUN_TEST(test_updated_ms_unannounced_topic_fails);
  RUN_TEST(test_updated_ms_announced_but_no_value_fails);
  RUN_TEST(test_updated_ms_reflects_clock_at_time_of_each_set);
  RUN_TEST(test_updated_ms_with_no_clock_registered_reads_zero);
#endif
  RUN_TEST(test_table_full_drops_new_topic_but_keeps_existing);
  RUN_TEST(test_full_table_counts_dropped_announces);
  return UNITY_END();
}
