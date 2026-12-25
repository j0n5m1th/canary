// BEHAVIOR: NT4-CONN-011, PAGE-026, PAGE-033
//
// The Selectable's "<base>/options" string[]: kept whole (every
// element, in order) up to 16 elements of 31 bytes, through the REAL
// binary-frame decoder, msgpack reader and topic table; the camera "mjpg:"
// filter is untouched for every other string[].

#include <stdio.h>
#include <string.h>

#include "nt4_binary_frame.h"
#include "nt4_msgpack.h"
#include "nt4_topics.h"
#include "unity.h"

void setUp(void) {
  nt4_binary_frame_keep_whole(NULL);
  nt4_topics_reset();
}
void tearDown(void) {}

static nt4_binary_frame_stats_t zero_stats(void) {
  nt4_binary_frame_stats_t stats = {0};
  return stats;
}

// Builds one binary-frame record [id, 0, 20(string[]), array of items].
static size_t build_array_record(uint8_t *data, size_t cap, uint8_t id, const char *const *items,
                                 size_t count) {
  size_t pos = 0;
  data[pos++] = 0x94;
  data[pos++] = id;
  data[pos++] = 0x00;
  data[pos++] = 0x14;
  if (count < 16) {
    data[pos++] = (uint8_t)(0x90 | count);
  } else {
    data[pos++] = 0xDC;
    data[pos++] = (uint8_t)(count >> 8);
    data[pos++] = (uint8_t)(count & 0xFF);
  }
  for (size_t i = 0; i < count; ++i) {
    pos += nt4_msgpack_write_string(items[i], strlen(items[i]), data + pos, cap - pos);
  }
  return pos;
}

static void announce_options(uint32_t id, const char *name) {
  nt4_topics_announce(id, name, "string[]");
}

static void expect_element(const char *topic, size_t index, const char *expected) {
  char out[64];
  TEST_ASSERT_TRUE_MESSAGE(nt4_topics_get_string_array_element(topic, index, out, sizeof(out)),
                           expected);
  TEST_ASSERT_EQUAL_STRING(expected, out);
}

static void test_a_normal_options_list_is_kept_whole_in_the_robots_order(void) {
  announce_options(1, "/Tunables/Auto Selectable/options");
  const char *items[] = {"Zebra", "Apple", "Left Start", "Center", "Right"};
  uint8_t data[256];
  const size_t len = build_array_record(data, sizeof(data), 1, items, 5);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);

  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/Tunables/Auto Selectable/options", &count));
  TEST_ASSERT_EQUAL_size_t(5, count);
  for (size_t i = 0; i < 5; ++i) {
    expect_element("/Tunables/Auto Selectable/options", i, items[i]);
  }
}

static void test_an_empty_options_array_is_stored_as_zero_elements(void) {
  announce_options(1, "/Tunables/X/options");
  const uint8_t data[] = {0x94, 0x01, 0x00, 0x14, 0x90};
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, sizeof(data), &stats));
  size_t count = 99;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/Tunables/X/options", &count));
  TEST_ASSERT_EQUAL_size_t(0, count);
}

static void test_options_are_not_filtered_by_the_mjpg_prefix(void) {
  announce_options(1, "/a/options");
  announce_options(2, "/a/streams");
  const char *items[] = {"whep:x", "mjpg:y", "other"};
  uint8_t data[128];
  size_t len = build_array_record(data, sizeof(data), 1, items, 3);
  len += build_array_record(data + len, sizeof(data) - len, 2, items, 3);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/a/options", &count));
  TEST_ASSERT_EQUAL_size_t(3, count);  // everything kept
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/a/streams", &count));
  TEST_ASSERT_EQUAL_size_t(1, count);  // existing camera path: only mjpg:
  expect_element("/a/streams", 0, "mjpg:y");
}

// A topic the application registers is kept whole like an option list; any other string[] is
// filtered to its "mjpg:" elements, and so is that one once the registration is gone.
// BEHAVIOR: NT4-LAYER-002
static void test_only_a_registered_topic_is_kept_whole(void) {
  announce_options(2, "/app/names");
  const char *both[] = {"one", "two"};
  uint8_t record[64];
  const size_t record_len = build_array_record(record, sizeof(record), 2, both, 2);
  nt4_binary_frame_stats_t before = zero_stats();
  size_t kept = 9;
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(record, record_len, &before));
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/app/names", &kept));
  TEST_ASSERT_EQUAL_size_t(0, kept);

  nt4_binary_frame_keep_whole("/app/names");
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(record, record_len, &before));
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/app/names", &kept));
  TEST_ASSERT_EQUAL_size_t(2, kept);

  nt4_binary_frame_keep_whole(NULL);
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(record, record_len, &before));
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/app/names", &kept));
  TEST_ASSERT_EQUAL_size_t(0, kept);
}

// The list of excluded pages, registered as excluded_pages_feed_init() does.
static void test_the_excluded_pages_list_is_kept_whole(void) {
  nt4_binary_frame_keep_whole("/Canary/ExcludedPages");
  announce_options(1, "/Canary/ExcludedPages");
  const char *items[] = {"FMS", "Radio", "Factory"};
  uint8_t data[128];
  const size_t len = build_array_record(data, sizeof(data), 1, items, 3);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/Canary/ExcludedPages", &count));
  TEST_ASSERT_EQUAL_size_t(3, count);
  expect_element("/Canary/ExcludedPages", 0, "FMS");
  expect_element("/Canary/ExcludedPages", 2, "Factory");
}

static void test_sixteen_options_of_31_bytes_fit_exactly(void) {
  announce_options(1, "/c/options");
  static char names[16][32];
  const char *items[16];
  for (int i = 0; i < 16; ++i) {
    memset(names[i], (char)('a' + i), 30);
    names[i][30] = (char)('A' + i);
    names[i][31] = '\0';
    items[i] = names[i];
  }
  uint8_t data[1024];
  const size_t len = build_array_record(data, sizeof(data), 1, items, 16);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/c/options", &count));
  TEST_ASSERT_EQUAL_size_t(16, count);
  for (size_t i = 0; i < 16; ++i) {
    expect_element("/c/options", i, items[i]);
  }
}

static void test_options_beyond_16_are_dropped_not_fatal(void) {
  announce_options(1, "/d/options");
  nt4_topics_announce(2, "/d/after", "int");
  static char names[40][12];
  const char *items[40];
  for (int i = 0; i < 40; ++i) {
    snprintf(names[i], sizeof(names[i]), "opt%d", i);
    items[i] = names[i];
  }
  uint8_t data[1024];
  size_t len = build_array_record(data, sizeof(data), 1, items, 40);
  // A following record in the same frame must still apply.
  const uint8_t tail[] = {0x94, 0x02, 0x00, 0x02, 0x07};
  memcpy(data + len, tail, sizeof(tail));
  len += sizeof(tail);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
  TEST_ASSERT_EQUAL_UINT32(2, stats.values_applied);

  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/d/options", &count));
  TEST_ASSERT_EQUAL_size_t(16, count);
  expect_element("/d/options", 0, "opt0");
  expect_element("/d/options", 15, "opt15");
  int64_t after = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/d/after", &after));
  TEST_ASSERT_EQUAL_INT64(7, after);
}

static void test_an_option_over_31_bytes_is_dropped_never_truncated(void) {
  announce_options(1, "/e/options");
  const char *items[] = {"short", "0123456789012345678901234567890X" /* 32 bytes */, "after",
                         "0123456789012345678901234567890" /* 31 bytes */};
  uint8_t data[256];
  const size_t len = build_array_record(data, sizeof(data), 1, items, 4);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/e/options", &count));
  TEST_ASSERT_EQUAL_size_t(3, count);
  expect_element("/e/options", 0, "short");
  expect_element("/e/options", 1, "after");
  expect_element("/e/options", 2, "0123456789012345678901234567890");
}

static void test_a_huge_element_does_not_overflow_and_is_consumed(void) {
  announce_options(1, "/f/options");
  nt4_topics_announce(2, "/f/after", "int");
  uint8_t data[512];
  size_t pos = 0;
  data[pos++] = 0x94;
  data[pos++] = 0x01;
  data[pos++] = 0x00;
  data[pos++] = 0x14;
  data[pos++] = 0x92;  // 2 elements
  data[pos++] = 0xD9;  // str8 of 200 bytes
  data[pos++] = 200;
  memset(data + pos, 'z', 200);
  pos += 200;
  pos += nt4_msgpack_write_string("ok", 2, data + pos, sizeof(data) - pos);
  const uint8_t tail[] = {0x94, 0x02, 0x00, 0x02, 0x09};
  memcpy(data + pos, tail, sizeof(tail));
  pos += sizeof(tail);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, pos, &stats));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/f/options", &count));
  TEST_ASSERT_EQUAL_size_t(1, count);
  expect_element("/f/options", 0, "ok");
  int64_t after = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_int("/f/after", &after));
  TEST_ASSERT_EQUAL_INT64(9, after);
}

static void test_an_options_value_that_changes_replaces_the_old_one_and_moves_the_generation(void) {
  announce_options(1, "/g/options");
  nt4_topic_ref_t ref = {0};
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_generation_ref(&ref, "/g/options"));  // no value yet

  const char *first[] = {"a", "b", "c"};
  uint8_t data[128];
  size_t len = build_array_record(data, sizeof(data), 1, first, 3);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  const uint32_t g1 = nt4_topics_generation_ref(&ref, "/g/options");
  TEST_ASSERT_NOT_EQUAL(0, g1);

  const char *second[] = {"x"};
  len = build_array_record(data, sizeof(data), 1, second, 1);
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_NOT_EQUAL(g1, nt4_topics_generation_ref(&ref, "/g/options"));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count_ref(&ref, "/g/options", &count));
  TEST_ASSERT_EQUAL_size_t(1, count);
  expect_element("/g/options", 0, "x");
  char out[8];
  TEST_ASSERT_FALSE(nt4_topics_get_string_array_element("/g/options", 1, out, sizeof(out)));
}

static void test_the_pool_is_shared_and_a_full_pool_keeps_the_old_value_without_crashing(void) {
  // Fill every pool slot with a camera array, then try an options list.
  char name[32];
  const char *cam[] = {"mjpg:http://a/"};
  uint8_t data[64];
  for (int i = 0; i < NT4_STRING_ARRAY_POOL_SIZE; ++i) {
    snprintf(name, sizeof(name), "/cam%d/streams", i);
    nt4_topics_announce((uint32_t)(10 + i), name, "string[]");
    const size_t len = build_array_record(data, sizeof(data), (uint8_t)(10 + i), cam, 1);
    nt4_binary_frame_stats_t stats = zero_stats();
    TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
    TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);
  }
  announce_options(1, "/h/options");
  const char *opts[] = {"a", "b"};
  const size_t len = build_array_record(data, sizeof(data), 1, opts, 2);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));  // not a parser error
  TEST_ASSERT_EQUAL_UINT32(0, stats.parser_errors);
  TEST_ASSERT_EQUAL_UINT32(0, stats.values_applied);  // counted like an unusable value
  size_t count = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_string_array_count("/h/options", &count));
}

static void test_unannouncing_an_options_topic_frees_its_pool_slot(void) {
  announce_options(1, "/i/options");
  const char *opts[] = {"a"};
  uint8_t data[64];
  size_t len = build_array_record(data, sizeof(data), 1, opts, 1);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_TRUE(nt4_topics_unannounce(1, "/i/options"));
  // After re-announcing, the old value is gone and can be set again.
  announce_options(1, "/i/options");
  size_t count = 0;
  TEST_ASSERT_FALSE(nt4_topics_get_string_array_count("/i/options", &count));
  len = build_array_record(data, sizeof(data), 1, opts, 1);
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/i/options", &count));
}

static void test_only_the_options_suffix_selects_the_whole_list_retention(void) {
  announce_options(1, "/j/options");
  announce_options(2, "/j/options2");
  announce_options(3, "options");     // no "/" before it: not an option list
  announce_options(4, "/options");    // name == suffix: no base path, not an option list
  announce_options(5, "/j/Options");  // case-sensitive
  const char *items[] = {"whep:x", "mjpg:y", "other"};
  uint8_t data[256];
  size_t len = 0;
  for (uint8_t id = 1; id <= 5; ++id) {
    len += build_array_record(data + len, sizeof(data) - len, id, items, 3);
  }
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/j/options", &count));
  TEST_ASSERT_EQUAL_size_t(3, count);  // whole list
  const char *others[] = {"/j/options2", "options", "/options", "/j/Options"};
  for (size_t i = 0; i < 4; ++i) {
    TEST_ASSERT_TRUE(nt4_topics_get_string_array_count(others[i], &count));
    TEST_ASSERT_EQUAL_size_t_MESSAGE(1, count, others[i]);  // mjpg: filter, as before
  }
  // A value for an id that was never announced is just an unknown id, not a crash.
  const uint8_t unknown[] = {0x94, 0x63, 0x00, 0x14, 0x91, 0xA1, 'a'};
  stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(unknown, sizeof(unknown), &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.unknown_topic_ids);
}

static void test_the_constants_match_the_documented_limits(void) {
  TEST_ASSERT_EQUAL_INT(16, NT4_OPTION_LIST_MAX_ELEMENTS);
  TEST_ASSERT_EQUAL_INT(31, NT4_OPTION_LIST_MAX_ELEMENT_LEN);
  TEST_ASSERT_EQUAL_INT(512, NT4_STRING_ARRAY_ENTRY_MAX);
  TEST_ASSERT_TRUE(NT4_STRING_ARRAY_ENTRY_MAX >= NT4_STRING_ARRAY_VALUE_MAX);
  TEST_ASSERT_EQUAL_INT(
      4, NT4_STRING_ARRAY_LARGE_SLOTS);  // one per selectable on a page (four by layout)
  TEST_ASSERT_EQUAL_INT(7, NT4_STRING_ARRAY_POOL_SIZE);
}

// A prefix subscription ("<base>/") is how one slot delivers a selectable's options, default and
// selected/value: the server announces every child and sends their values, and the topic table stores
// whatever is announced (it has no notion of how a topic was subscribed), so the exact-name getters
// the widget uses find them all.
static void test_the_children_of_a_prefix_subscription_are_all_stored_and_found_by_exact_name(
    void) {
  nt4_topics_announce(1, "/Tunables/Auto Selectable/.type", "string");
  nt4_topics_announce(2, "/Tunables/Auto Selectable/options", "string[]");
  nt4_topics_announce(3, "/Tunables/Auto Selectable/default", "string");
  nt4_topics_announce(4, "/Tunables/Auto Selectable/selected/value", "string");
  nt4_topics_announce(5, "/Tunables/Auto Selectable/selected/tune",
                      "string");  // our own publisher's announce
  TEST_ASSERT_EQUAL_size_t(5, nt4_topics_count());
  const char *opts[] = {"Left", "Right"};
  uint8_t data[128];
  const size_t len = build_array_record(data, sizeof(data), 2, opts, 2);
  nt4_binary_frame_stats_t stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_TRUE(nt4_topics_set_string(3, "Left", 4));
  TEST_ASSERT_TRUE(nt4_topics_set_string(4, "Right", 5));
  nt4_topic_ref_t ref = {0};
  size_t count = 0;
  char text[16];
  TEST_ASSERT_TRUE(
      nt4_topics_get_string_array_count_ref(&ref, "/Tunables/Auto Selectable/options", &count));
  TEST_ASSERT_EQUAL_size_t(
      2, count);  // the "/options" suffix rule still routes it to the option decoder
  expect_element("/Tunables/Auto Selectable/options", 1, "Right");
  TEST_ASSERT_TRUE(nt4_topics_get_string("/Tunables/Auto Selectable/default", text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("Left", text);
  TEST_ASSERT_TRUE(
      nt4_topics_get_string("/Tunables/Auto Selectable/selected/value", text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("Right", text);
  // Exact lookups are unaffected by neighbors: a sibling selectable's "/options" is its own topic.
  TEST_ASSERT_FALSE(
      nt4_topics_get_string_array_count("/Tunables/Auto Selectable 2/options", &count));
}

// The longest leaf of the longest base a selectable accepts (NT4_TOPIC_NAME_MAX - 16) fills the table's name
// storage exactly and is stored whole (the widget refuses a longer base rather than let a name be
// cut into another topic's).
static void test_the_longest_leaf_of_the_longest_base_is_stored_whole(void) {
  char base[NT4_TOPIC_NAME_MAX];
  memset(base, 'b', NT4_TOPIC_NAME_MAX - 16);
  base[0] = '/';
  base[NT4_TOPIC_NAME_MAX - 16] = '\0';
  char leaf[NT4_TOPIC_NAME_MAX + 16];
  snprintf(leaf, sizeof(leaf), "%s/selected/value", base);
  TEST_ASSERT_EQUAL_size_t(NT4_TOPIC_NAME_MAX - 1, strlen(leaf));
  nt4_topics_announce(1, leaf, "string");
  TEST_ASSERT_TRUE(nt4_topics_set_string(1, "x", 1));
  char text[8];
  TEST_ASSERT_TRUE(nt4_topics_get_string(leaf, text, sizeof(text)));
}

// Four option lists fit at once next to the cameras' two "streams" arrays; the cameras' empty "modes"
// arrays and a selectable's empty list cost nothing; the excluded pages take the third small entry,
// and the pool's eighth array is refused without a crash.
static void test_four_full_option_lists_and_two_camera_arrays_fit_and_an_eighth_does_not(void) {
  char name[48];
  uint8_t data[640];
  char text[16][32];
  const char *items[16];
  for (int i = 0; i < 16; ++i) {
    snprintf(text[i], sizeof(text[i]), "Option name that is %02d chars...", i);
    items[i] = text[i];
  }
  for (uint8_t w = 0; w < 4; ++w) {  // the largest an option list can be, four times
    snprintf(name, sizeof(name), "/Tunables/C%u/options", (unsigned)w);
    announce_options(w + 1u, name);
    const size_t len = build_array_record(data, sizeof(data), (uint8_t)(w + 1u), items, 16);
    nt4_binary_frame_stats_t stats = zero_stats();
    TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, stats.values_applied, name);
  }
  // Two cameras: "streams" (mjpg entries kept) and "modes" (all dropped: empty, no entry needed).
  const char *streams[] = {"whep:http://a/", "mjpg:http://10.0.0.2:1181/stream.mjpg",
                           "mjpg:http://10.0.0.3:1181/stream.mjpg"};
  const char *modes[] = {"640x480 MJPEG 30fps"};
  for (uint8_t c = 0; c < 2; ++c) {
    snprintf(name, sizeof(name), "/CameraPublisher/c%u/streams", (unsigned)c);
    announce_options(10u + c, name);
    snprintf(name, sizeof(name), "/CameraPublisher/c%u/modes", (unsigned)c);
    announce_options(20u + c, name);
    nt4_binary_frame_stats_t stats = zero_stats();
    size_t len = build_array_record(data, sizeof(data), (uint8_t)(10u + c), streams, 3);
    TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
    TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);
    len = build_array_record(data, sizeof(data), (uint8_t)(20u + c), modes, 1);
    TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
    TEST_ASSERT_EQUAL_UINT32(2, stats.values_applied);
  }
  announce_options(30, "/Tunables/Empty/options");
  nt4_binary_frame_stats_t stats = zero_stats();
  size_t len = build_array_record(data, sizeof(data), 30, items, 0);
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  size_t count = 99;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/Tunables/Empty/options", &count));
  TEST_ASSERT_EQUAL_size_t(0, count);
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/CameraPublisher/c0/modes", &count));
  TEST_ASSERT_EQUAL_size_t(0, count);
  for (uint8_t w = 0; w < 4; ++w) {
    snprintf(name, sizeof(name), "/Tunables/C%u/options", (unsigned)w);
    TEST_ASSERT_TRUE(nt4_topics_get_string_array_count(name, &count));
    TEST_ASSERT_EQUAL_size_t(16, count);
    expect_element(name, 15, "Option name that is 15 chars...");
  }
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/CameraPublisher/c1/streams", &count));
  TEST_ASSERT_EQUAL_size_t(2, count);
  // The third small entry is for the excluded pages: the whole list of built-in pages fits it.
  nt4_binary_frame_keep_whole("/Canary/ExcludedPages");
  const char *excluded[] = {"Pre-Match", "FMS",      "Swerve", "Field",  "Alerts",
                            "Radio",     "Overview", "System", "Factory"};
  announce_options(31, "/Canary/ExcludedPages");
  len = build_array_record(data, sizeof(data), 31, excluded, 9);
  stats = zero_stats();
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_EQUAL_UINT32(1, stats.values_applied);
  // The pool is now full (4 large + 3 small): an eighth non-empty array is refused, not a crash.
  announce_options(40, "/Tunables/Eighth/options");
  stats = zero_stats();
  len = build_array_record(data, sizeof(data), 40, items, 1);
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_EQUAL_UINT32(0, stats.values_applied);
  TEST_ASSERT_FALSE(nt4_topics_get_string_array_count("/Tunables/Eighth/options", &count));
}

// A list that grows past what its small entry holds moves to a large one.
static void test_a_list_that_outgrows_its_entry_moves_to_a_large_one(void) {
  announce_options(1, "/g/options");
  uint8_t data[640];
  const char *small[] = {"a"};
  nt4_binary_frame_stats_t stats = zero_stats();
  size_t len = build_array_record(data, sizeof(data), 1, small, 1);
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));  // takes a small entry
  char text[16][32];
  const char *items[16];
  for (int i = 0; i < 16; ++i) {
    snprintf(text[i], sizeof(text[i]), "Option name that is %02d chars...", i);  // 31 bytes
    items[i] = text[i];
  }
  len = build_array_record(data, sizeof(data), 1, items, 16);  // 512 bytes: needs a large entry
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  size_t count = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/g/options", &count));
  TEST_ASSERT_EQUAL_size_t(16, count);
  expect_element("/g/options", 15, "Option name that is 15 chars...");
  len = build_array_record(data, sizeof(data), 1, small, 1);  // and back down
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(data, len, &stats));
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/g/options", &count));
  TEST_ASSERT_EQUAL_size_t(1, count);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_normal_options_list_is_kept_whole_in_the_robots_order);
  RUN_TEST(test_an_empty_options_array_is_stored_as_zero_elements);
  RUN_TEST(test_options_are_not_filtered_by_the_mjpg_prefix);
  RUN_TEST(test_only_a_registered_topic_is_kept_whole);
  RUN_TEST(test_the_excluded_pages_list_is_kept_whole);
  RUN_TEST(test_sixteen_options_of_31_bytes_fit_exactly);
  RUN_TEST(test_options_beyond_16_are_dropped_not_fatal);
  RUN_TEST(test_an_option_over_31_bytes_is_dropped_never_truncated);
  RUN_TEST(test_a_huge_element_does_not_overflow_and_is_consumed);
  RUN_TEST(test_an_options_value_that_changes_replaces_the_old_one_and_moves_the_generation);
  RUN_TEST(test_the_pool_is_shared_and_a_full_pool_keeps_the_old_value_without_crashing);
  RUN_TEST(test_unannouncing_an_options_topic_frees_its_pool_slot);
  RUN_TEST(test_only_the_options_suffix_selects_the_whole_list_retention);
  RUN_TEST(test_the_constants_match_the_documented_limits);
  RUN_TEST(test_the_children_of_a_prefix_subscription_are_all_stored_and_found_by_exact_name);
  RUN_TEST(test_the_longest_leaf_of_the_longest_base_is_stored_whole);
  RUN_TEST(test_four_full_option_lists_and_two_camera_arrays_fit_and_an_eighth_does_not);
  RUN_TEST(test_a_list_that_outgrows_its_entry_moves_to_a_large_one);
  return UNITY_END();
}
