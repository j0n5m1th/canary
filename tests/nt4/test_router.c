// The topic router (nt4_router.h) through the real announce parser and binary
// frame decoder: claimed topics bypass the topic table, dropped ones are never
// stored, everything else is unchanged.

#include "nt4_router.h"

#include <stdio.h>
#include <string.h>

#include "nt4_announce.h"
#include "nt4_binary_frame.h"
#include "nt4_topics.h"
#include "unity.h"

// A router like the page loader's: claims /Canary/Pages/...
static int s_announces, s_unannounces, s_strings, s_others, s_classified_announcing;
static uint32_t s_owned_id;
static char s_last_name[80], s_last_type[32];
static size_t s_last_len;
static char s_last_text[4096];
static uint64_t s_last_other_type;

static nt4_route_t classify(const char *name, bool announcing) {
  if (announcing) {
    ++s_classified_announcing;
  }
  if (strncmp(name, "/Canary/Pages/", 13) == 0) {
    return NT4_ROUTE_CLAIM;
  }
  return NT4_ROUTE_TABLE;
}
static void announce(uint32_t id, const char *name, const char *type) {
  ++s_announces;
  s_owned_id = id;
  snprintf(s_last_name, sizeof(s_last_name), "%s", name);
  snprintf(s_last_type, sizeof(s_last_type), "%s", type);
}
static void unannounce(uint32_t id, const char *name) {
  (void)name;
  ++s_unannounces;
  if (id == s_owned_id) {
    s_owned_id = 0;
  }
}
static bool owns(uint32_t id) {
  return id != 0 && id == s_owned_id;
}
static void string_value(uint32_t id, const char *text, size_t len) {
  (void)id;
  ++s_strings;
  s_last_len = len;
  memcpy(s_last_text, text, len < sizeof(s_last_text) ? len : sizeof(s_last_text));
}
static void other_value(uint32_t id, uint64_t type) {
  (void)id;
  ++s_others;
  s_last_other_type = type;
}
static void value_too_large(uint32_t id) {
  (void)id;
}
static const nt4_router_t kRouter = {classify,     announce,    unannounce,     owns,
                                     string_value, other_value, value_too_large};

void setUp(void) {
  nt4_topics_reset();
  nt4_router_set(&kRouter);
  s_announces = s_unannounces = s_strings = s_others = s_classified_announcing = 0;
  s_owned_id = 0;
  s_last_len = 0;
}
void tearDown(void) {
  nt4_router_set(NULL);
}

static void announce_json(uint32_t id, const char *name, const char *type) {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"announce\",\"params\":{\"name\":\"%s\",\"id\":%lu,\"type\":\"%s\","
           "\"properties\":{}}}]",
           name, (unsigned long)id, type);
  nt4_announce_apply_text(buf);
}

// A claimed topic's announce goes to the router, not the table.
// BEHAVIOR: NT4-ROUTE-001
static void test_claimed_announce_goes_to_the_router_not_the_table(void) {
  announce_json(7, "/Canary/Pages/Shot", "json");
  TEST_ASSERT_EQUAL_INT(1, s_announces);
  TEST_ASSERT_EQUAL_STRING("/Canary/Pages/Shot", s_last_name);
  TEST_ASSERT_EQUAL_STRING("json", s_last_type);
  TEST_ASSERT_EQUAL_size_t(0, nt4_topics_count());
}

// A claimed topic's string value reaches the router whole, far over the
// table's value size, and the records after it still apply.
// BEHAVIOR: NT4-ROUTE-001
static void test_claimed_string_value_arrives_whole_at_any_length(void) {
  announce_json(7, "/Canary/Pages/Shot", "string");
  nt4_topics_announce(8, "/After", "boolean");
  static uint8_t frame[4000];
  size_t n = 0;
  const size_t text_len = 3000;
  frame[n++] = 0x94;
  frame[n++] = 0x07;
  frame[n++] = 0x00;
  frame[n++] = 0x04;
  frame[n++] = 0xDA;  // str16
  frame[n++] = (uint8_t)(text_len >> 8);
  frame[n++] = (uint8_t)text_len;
  for (size_t i = 0; i < text_len; ++i) {
    frame[n++] = (uint8_t)('a' + i % 26);
  }
  const uint8_t after[] = {0x94, 0x08, 0x00, 0x00, 0xC3};
  memcpy(frame + n, after, sizeof(after));
  n += sizeof(after);

  nt4_binary_frame_stats_t stats = {0};
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(frame, n, &stats));
  TEST_ASSERT_EQUAL_INT(1, s_strings);
  TEST_ASSERT_EQUAL_size_t(text_len, s_last_len);
  TEST_ASSERT_EQUAL_CHAR('a', s_last_text[0]);
  TEST_ASSERT_EQUAL_CHAR('a' + (text_len - 1) % 26, s_last_text[text_len - 1]);
  TEST_ASSERT_EQUAL_UINT32(0, stats.oversize_values);
  TEST_ASSERT_EQUAL_UINT32(2, stats.values_applied);
  bool after_value = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/After", &after_value));
  TEST_ASSERT_TRUE(after_value);
}

// A claimed topic published with the wrong type is reported, not stored.
// BEHAVIOR: NT4-ROUTE-001
static void test_claimed_topic_of_another_type_is_reported(void) {
  announce_json(7, "/Canary/Pages/Shot", "int");
  const uint8_t frame[] = {0x94, 0x07, 0x00, 0x02, 0x05};  // int 5
  nt4_binary_frame_stats_t stats = {0};
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(frame, sizeof(frame), &stats));
  TEST_ASSERT_EQUAL_INT(0, s_strings);
  TEST_ASSERT_EQUAL_INT(1, s_others);
  TEST_ASSERT_EQUAL_UINT64(2, s_last_other_type);
}

// Unannounces follow the same routes; ordinary topics are untouched.
// BEHAVIOR: NT4-ROUTE-001
static void test_unannounce_follows_the_route(void) {
  announce_json(7, "/Canary/Pages/Shot", "string");
  announce_json(10, "/Robot/Speed", "double");
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  nt4_announce_apply_text(
      "[{\"method\":\"unannounce\",\"params\":{\"name\":\"/Canary/Pages/Shot\",\"id\":7}}]");
  TEST_ASSERT_EQUAL_INT(1, s_unannounces);
  TEST_ASSERT_FALSE(owns(7));
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  nt4_announce_apply_text(
      "[{\"method\":\"unannounce\",\"params\":{\"name\":\"/Robot/Speed\",\"id\":10}}]");
  TEST_ASSERT_EQUAL_INT(1, s_unannounces);
  TEST_ASSERT_EQUAL_size_t(0, nt4_topics_count());
  // An announce is classified once; an unannounce does not count as one.
  TEST_ASSERT_EQUAL_INT(2, s_classified_announcing);
}

// With no router everything goes to the table as before.
// BEHAVIOR: NT4-ROUTE-001
static void test_without_a_router_everything_goes_to_the_table(void) {
  nt4_router_set(NULL);
  announce_json(7, "/Canary/Pages/Shot", "string");
  TEST_ASSERT_EQUAL_size_t(1, nt4_topics_count());
  TEST_ASSERT_EQUAL_INT(0, s_announces);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_claimed_announce_goes_to_the_router_not_the_table);
  RUN_TEST(test_claimed_string_value_arrives_whole_at_any_length);
  RUN_TEST(test_claimed_topic_of_another_type_is_reported);
  RUN_TEST(test_unannounce_follows_the_route);
  RUN_TEST(test_without_a_router_everything_goes_to_the_table);
  return UNITY_END();
}
