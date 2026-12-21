#include <stdio.h>
#include <string.h>

#include "unity.h"

#include "pkg_version.h"

void setUp(void) {}
void tearDown(void) {}

static pkg_mismatch_t mismatch(const char *a, const char *b) {
  pkg_semver_t x, y;
  TEST_ASSERT_TRUE_MESSAGE(pkg_semver_parse(a, &x), a);
  TEST_ASSERT_TRUE_MESSAGE(pkg_semver_parse(b, &y), b);
  return pkg_semver_mismatch(&x, &y);
}

// BEHAVIOR: PKGVER-001
static void test_equal_versions_match_and_any_difference_is_a_mismatch(void) {
  TEST_ASSERT_EQUAL(PKG_MISMATCH_NONE, mismatch("0.4.1", "0.4.1"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_MINOR, mismatch("0.4.1", "0.4.2"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_MINOR, mismatch("0.4.2", "0.4.1"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_MINOR, mismatch("1.2.3", "1.3.0"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_MAJOR, mismatch("1.2.3", "2.2.3"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_MAJOR, mismatch("2.0.0", "1.9.9"));
}

// BEHAVIOR: PKGVER-001
static void test_semver_is_strict_so_zero_point_x_has_no_major_mismatch(void) {
  // Pre-1.0 versions follow the same rule as any other: only the major number makes a major mismatch.
  TEST_ASSERT_EQUAL(PKG_MISMATCH_MINOR, mismatch("0.4.1", "0.5.0"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_MAJOR, mismatch("0.9.0", "1.0.0"));
}

// BEHAVIOR: PKGVER-001
static void test_suffixes_and_a_leading_v_are_ignored(void) {
  TEST_ASSERT_EQUAL(PKG_MISMATCH_NONE, mismatch("0.4.1-rc.1", "0.4.1"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_NONE, mismatch("0.4.1-dev", "0.4.1+abc123"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_NONE, mismatch("v0.4.1", "0.4.1"));
  TEST_ASSERT_EQUAL(PKG_MISMATCH_MINOR, mismatch("0.4.1-rc.1", "0.4.2"));
}

// BEHAVIOR: PKGVER-001
static void test_anything_that_is_not_x_y_z_does_not_parse(void) {
  pkg_semver_t v;
  const char *const bad[] = {"",      "1",    "1.2",    "1.2.",   "1.2.x",  "1.2.3x",
                             "a.b.c", "1..3", "-1.2.3", " 1.2.3", "1.2.3.4"};
  for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
    TEST_ASSERT_FALSE_MESSAGE(pkg_semver_parse(bad[i], &v), bad[i]);
  }
  TEST_ASSERT_FALSE(pkg_semver_parse(NULL, &v));
  TEST_ASSERT_FALSE(pkg_semver_parse("1.2.3", NULL));
  TEST_ASSERT_FALSE_MESSAGE(pkg_semver_parse("99999999999.0.0", &v),
                            "an absurd number is refused, not wrapped");
}

static const char kGood[] = "{\"package\": \"canary\", \"version\": \"0.4.1\"}\n";

static pkg_response_t classify(const char *body, char *version, size_t size) {
  return pkg_version_classify_body(body, strlen(body), version, size);
}

// BEHAVIOR: PKGVER-002
static void test_the_version_is_read_from_the_packages_body(void) {
  char version[PKG_VERSION_TEXT_MAX];
  TEST_ASSERT_EQUAL(PKG_RESPONSE_VERSION, classify(kGood, version, sizeof(version)));
  TEST_ASSERT_EQUAL_STRING("0.4.1", version);
  // Key order and spacing do not matter.
  const char reordered[] = "{\"version\":\"1.2.3-rc.1\",\"package\":\"x\"}";
  TEST_ASSERT_EQUAL(PKG_RESPONSE_VERSION, classify(reordered, version, sizeof(version)));
  TEST_ASSERT_EQUAL_STRING("1.2.3-rc.1", version);
}

// BEHAVIOR: PKGVER-002
static void test_a_whole_body_that_is_not_the_package_says_so(void) {
  char version[PKG_VERSION_TEXT_MAX];
  const char *const not_package[] = {
      "",
      "{\"package\": \"x\"}",
      "{\"version\": 3}",
      "{\"version\": \"\"}",
      "{\"version\": \"0.4\\u002e1\"}",  // escapes are not decoded: refused
  };
  for (size_t i = 0; i < sizeof(not_package) / sizeof(not_package[0]); ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(PKG_RESPONSE_NOT_PACKAGE,
                              classify(not_package[i], version, sizeof(version)), not_package[i]);
  }
  // A version longer than the caller's buffer is refused, never truncated into a different version.
  char tiny[4];
  TEST_ASSERT_EQUAL(PKG_RESPONSE_NOT_PACKAGE, classify(kGood, tiny, sizeof(tiny)));
}

// BEHAVIOR: PKGVER-002
static void test_a_body_cut_off_inside_the_version_is_unknown_never_not_the_package(void) {
  char version[PKG_VERSION_TEXT_MAX];
  const char *const unknown[] = {
      "{\"version\": \"0.4.1",  // the version string is cut off
      "{\"version\":",          // the value has not arrived
      "{\"version\"",           //
  };
  for (size_t i = 0; i < sizeof(unknown) / sizeof(unknown[0]); ++i) {
    TEST_ASSERT_EQUAL_MESSAGE(PKG_RESPONSE_UNKNOWN, classify(unknown[i], version, sizeof(version)),
                              unknown[i]);
  }
  // Every prefix that ends inside the "version" value is unknown, never a version read from a partial
  // string: a transfer that stops there cannot change the alert.
  const char *const value = strstr(kGood, "\"0.4.1\"");
  const size_t value_end = (size_t)(value - kGood) + strlen("\"0.4.1\"");
  const size_t key_start = (size_t)(strstr(kGood, "\"version\"") - kGood);
  for (size_t n = key_start + strlen("\"version\""); n < value_end; ++n) {
    const pkg_response_t r = pkg_version_classify_body(kGood, n, version, sizeof(version));
    TEST_ASSERT_TRUE_MESSAGE(r == PKG_RESPONSE_UNKNOWN, "a cut-off value is unknown");
  }
  TEST_ASSERT_EQUAL(PKG_RESPONSE_VERSION,
                    pkg_version_classify_body(kGood, strlen(kGood), version, sizeof(version)));
}

// BEHAVIOR: PKGVER-003
static void test_no_package_or_matching_versions_make_no_alert(void) {
  pkg_alert_t alert;
  pkg_version_alert(NULL, "0.4.1", &alert);
  TEST_ASSERT_FALSE(alert.active);
  pkg_version_alert("0.4.1", "0.4.1", &alert);
  TEST_ASSERT_FALSE(alert.active);
  pkg_version_alert("0.4.1-rc.1", "0.4.1", &alert);
  TEST_ASSERT_FALSE(alert.active);
  // Nothing to compare: neither side's unreadable version is guessed at.
  pkg_version_alert("garbage", "0.4.1", &alert);
  TEST_ASSERT_FALSE(alert.active);
  pkg_version_alert("0.4.1", "", &alert);
  TEST_ASSERT_FALSE(alert.active);
}

// BEHAVIOR: PKGVER-003
static void test_a_minor_or_patch_difference_is_low_and_a_major_one_is_medium(void) {
  pkg_alert_t alert;
  pkg_version_alert("0.3.0", "0.4.1", &alert);
  TEST_ASSERT_TRUE(alert.active);
  TEST_ASSERT_EQUAL(PKG_ALERT_LEVEL_LOW, alert.level);
  TEST_ASSERT_EQUAL_STRING("Page builder package 0.3.0 differs from firmware 0.4.1", alert.text);

  pkg_version_alert("0.4.2", "0.4.1", &alert);
  TEST_ASSERT_EQUAL(PKG_ALERT_LEVEL_LOW, alert.level);

  pkg_version_alert("1.0.0", "0.4.1", &alert);
  TEST_ASSERT_TRUE(alert.active);
  TEST_ASSERT_EQUAL(PKG_ALERT_LEVEL_MEDIUM, alert.level);
}

// BEHAVIOR: PKGVER-003
static void test_the_alert_text_always_fits_the_alerts_table(void) {
  pkg_alert_t alert;
  pkg_version_alert("123456.123456.123456-rc.1+build.abcdef", "0.4.1-dev+abcdef0123456789", &alert);
  TEST_ASSERT_TRUE(alert.active);
  TEST_ASSERT_TRUE(strlen(alert.text) < PKG_ALERT_TEXT_MAX);
  TEST_ASSERT_EQUAL_STRING_LEN("Page builder package ", alert.text, 21);
}

// BEHAVIOR: PKGVER-004
static void test_the_alert_is_published_under_the_standard_alerts_topics(void) {
  char topic[96];
  TEST_ASSERT_EQUAL_UINT(
      strlen("/Netcomm/Alerts/Canary/2/page-builder-version/active"),
      pkg_alert_topic(topic, sizeof(topic), PKG_ALERT_LEVEL_LOW, "", PKG_LEAF_ACTIVE));
  TEST_ASSERT_EQUAL_STRING("/Netcomm/Alerts/Canary/2/page-builder-version/active", topic);
  pkg_alert_topic(topic, sizeof(topic), PKG_ALERT_LEVEL_MEDIUM, "", PKG_LEAF_TEXT);
  TEST_ASSERT_EQUAL_STRING("/Netcomm/Alerts/Canary/1/page-builder-version/text", topic);
  char small[10];
  TEST_ASSERT_EQUAL_UINT(0, pkg_alert_topic(small, sizeof(small), 1, "", PKG_LEAF_TEXT));
}

// BEHAVIOR: PKGVER-004
static void test_publish_and_unpublish_messages(void) {
  char msg[200];
  TEST_ASSERT_TRUE(
      pkg_wire_publish(msg, sizeof(msg), "/Netcomm/Alerts/Canary/2/x/text", "string", 2002) > 0);
  TEST_ASSERT_EQUAL_STRING(
      "[{\"method\":\"publish\",\"params\":{\"name\":\"/Netcomm/Alerts/Canary/2/x/"
      "text\",\"type\":\"string\","
      "\"pubuid\":2002}}]",
      msg);
  TEST_ASSERT_TRUE(pkg_wire_unpublish(msg, sizeof(msg), 2002) > 0);
  TEST_ASSERT_EQUAL_STRING("[{\"method\":\"unpublish\",\"params\":{\"pubuid\":2002}}]", msg);
  char small[16];
  TEST_ASSERT_EQUAL_UINT(0, pkg_wire_publish(small, sizeof(small), "/a", "int", 1));
}

// BEHAVIOR: PKGVER-004
static void test_value_messages_are_msgpack_arrays_of_id_time_type_value(void) {
  uint8_t buf[64];
  size_t n = pkg_wire_int_value(buf, sizeof(buf), 2000, 0x0102030405060708ull, 7);
  TEST_ASSERT_EQUAL_UINT(1 + 9 + 9 + 1 + 9, n);
  TEST_ASSERT_EQUAL_UINT8(0x94, buf[0]);  // array of 4
  TEST_ASSERT_EQUAL_UINT8(0xCF, buf[1]);  // uint64 pubuid
  TEST_ASSERT_EQUAL_HEX8(0x07, buf[8]);   // ...2000 = 0x07D0, big-endian
  TEST_ASSERT_EQUAL_UINT8(0xD0, buf[9]);
  TEST_ASSERT_EQUAL_UINT8(0xCF, buf[10]);
  TEST_ASSERT_EQUAL_HEX8(0x01, buf[11]);  // the timestamp, big-endian
  TEST_ASSERT_EQUAL_HEX8(0x08, buf[18]);
  TEST_ASSERT_EQUAL_HEX8(0x02, buf[19]);  // type int
  TEST_ASSERT_EQUAL_UINT8(0xCF, buf[20]);
  TEST_ASSERT_EQUAL_HEX8(0x07, buf[28]);

  n = pkg_wire_string_value(buf, sizeof(buf), 2001, 5, "hi");
  TEST_ASSERT_EQUAL_UINT(1 + 9 + 9 + 1 + 3, n);
  TEST_ASSERT_EQUAL_HEX8(0x04, buf[19]);   // type string
  TEST_ASSERT_EQUAL_UINT8(0xA2, buf[20]);  // fixstr of length 2
  TEST_ASSERT_EQUAL_HEX8('h', buf[21]);
}

// BEHAVIOR: PKGVER-004
static void test_a_value_is_never_stamped_zero_and_never_overruns(void) {
  uint8_t buf[64];
  TEST_ASSERT_EQUAL_UINT(0, pkg_wire_int_value(buf, sizeof(buf), 1, 0, 1));
  TEST_ASSERT_EQUAL_UINT(0, pkg_wire_string_value(buf, sizeof(buf), 1, 0, "x"));
  uint8_t tiny[20];
  TEST_ASSERT_EQUAL_UINT(0, pkg_wire_int_value(tiny, sizeof(tiny), 1, 5, 1));
  TEST_ASSERT_EQUAL_UINT(0, pkg_wire_string_value(tiny, 21, 1, 5, "this text does not fit"));
}

// BEHAVIOR: PKGVER-004
static void test_each_board_publishes_its_own_alert_id(void) {
  char id[PKG_ALERT_ID_MAX];
  TEST_ASSERT_TRUE(pkg_alert_id(id, sizeof(id), "e661a4d1") > 0);
  TEST_ASSERT_EQUAL_STRING("page-builder-version.e661a4d1", id);
  TEST_ASSERT_TRUE(pkg_alert_id(id, sizeof(id), "") > 0);
  TEST_ASSERT_EQUAL_STRING("page-builder-version", id);
  char topic[96];
  pkg_alert_topic(topic, sizeof(topic), PKG_ALERT_LEVEL_LOW, "e661a4d1", PKG_LEAF_TEXT);
  TEST_ASSERT_EQUAL_STRING("/Netcomm/Alerts/Canary/2/page-builder-version.e661a4d1/text", topic);
  char tiny[8];
  TEST_ASSERT_EQUAL_UINT(0, pkg_alert_id(tiny, sizeof(tiny), "e661a4d1"));
}

// BEHAVIOR: PKGVER-004
static void test_the_hubs_clock_is_measured_from_one_ping_and_never_stamps_zero(void) {
  pkg_hub_clock_t clock = {0};
  // Before a pong the local time itself is used.
  TEST_ASSERT_EQUAL_UINT64(5000, pkg_hub_clock_to_server(&clock, 5000));
  TEST_ASSERT_EQUAL_UINT64(1, pkg_hub_clock_to_server(&clock, 0));
  // Sent at local 1,000,000, answered at local 1,000,400 with server time 9,000,200: the server read it halfway.
  pkg_hub_clock_pong(&clock, 9000200, 1000000, 1000400);
  TEST_ASSERT_TRUE(clock.have);
  TEST_ASSERT_EQUAL_INT64(9000200 - 1000200, clock.offset_us);
  TEST_ASSERT_EQUAL_UINT64(2000000 + 8000000, pkg_hub_clock_to_server(&clock, 2000000));
  // A pong that cannot be from this ping (from the future, or far too slow) is not a measurement.
  pkg_hub_clock_t other = {0};
  pkg_hub_clock_pong(&other, 1, 500, 100);
  pkg_hub_clock_pong(&other, 1, 0, 20000000ull);
  TEST_ASSERT_FALSE(other.have);
  // A server clock behind the local one still never yields a zero or negative timestamp.
  pkg_hub_clock_t behind = {true, -1000000000};
  TEST_ASSERT_EQUAL_UINT64(1, pkg_hub_clock_to_server(&behind, 5));
}

// BEHAVIOR: PKGVER-004
static void test_the_time_ping_and_its_pong_are_nt4_messages(void) {
  uint8_t buf[32];
  const size_t n = pkg_wire_clock_ping(buf, sizeof(buf), 0x0102030405060708ull);
  TEST_ASSERT_EQUAL_UINT(1 + 1 + 1 + 1 + 9, n);
  TEST_ASSERT_EQUAL_UINT8(0x94, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(0xFF, buf[1]);  // id -1
  TEST_ASSERT_EQUAL_HEX8(0x00, buf[2]);
  TEST_ASSERT_EQUAL_HEX8(0x02, buf[3]);
  TEST_ASSERT_EQUAL_UINT(0, pkg_wire_clock_ping(buf, 8, 1));

  // [-1, 123456789, int, 42] as the server writes it (compact msgpack integers), with another record after it.
  const uint8_t pong[] = {0x94, 0xFF, 0xCE, 0x07, 0x5B, 0xCD, 0x15,
                          0x02, 0x2A, 0x94, 0x07, 0x01, 0x02, 0x03};
  uint64_t server = 0, echoed = 0;
  size_t consumed = 0;
  TEST_ASSERT_TRUE(pkg_wire_clock_pong(pong, sizeof(pong), &server, &echoed, &consumed));
  TEST_ASSERT_EQUAL_UINT64(123456789, server);
  TEST_ASSERT_EQUAL_UINT64(42, echoed);
  TEST_ASSERT_EQUAL_UINT(9, consumed);
  // Anything else is not a pong.
  const uint8_t value[] = {0x94, 0x07, 0x01, 0x02, 0x03};
  TEST_ASSERT_FALSE(pkg_wire_clock_pong(value, sizeof(value), &server, &echoed, &consumed));
  TEST_ASSERT_FALSE(pkg_wire_clock_pong(pong, 5, &server, &echoed, &consumed));
}

static pkg_alert_t want_alert(bool active, int level, const char *text) {
  pkg_alert_t a;
  memset(&a, 0, sizeof(a));
  a.active = active;
  a.level = level;
  snprintf(a.text, sizeof(a.text), "%s", text);
  return a;
}

// BEHAVIOR: PKGVER-005
static void test_the_hub_is_brought_in_step_one_change_at_a_time(void) {
  pkg_hub_state_t state;
  memset(&state, 0, sizeof(state));
  pkg_hub_plan_t plan;

  // Nothing wanted, nothing published: nothing to do.
  pkg_alert_t none = want_alert(false, 0, "");
  pkg_hub_plan(&none, &state, &plan);
  TEST_ASSERT_FALSE(plan.unpublish_old || plan.publish || plan.send_text);

  // An alert appears: publish it.
  pkg_alert_t low = want_alert(true, PKG_ALERT_LEVEL_LOW, "A");
  pkg_hub_plan(&low, &state, &plan);
  TEST_ASSERT_TRUE(plan.publish);
  TEST_ASSERT_FALSE(plan.unpublish_old || plan.send_text);
  pkg_hub_state_after(&plan, &low, &state);
  TEST_ASSERT_TRUE(state.declared);
  TEST_ASSERT_EQUAL_INT(PKG_ALERT_LEVEL_LOW, state.declared_level);

  // The same alert again: nothing to send.
  pkg_hub_plan(&low, &state, &plan);
  TEST_ASSERT_FALSE(plan.unpublish_old || plan.publish || plan.send_text);

  // Only the text changed: only the text is sent.
  pkg_alert_t newer = want_alert(true, PKG_ALERT_LEVEL_LOW, "B");
  pkg_hub_plan(&newer, &state, &plan);
  TEST_ASSERT_TRUE(plan.send_text);
  TEST_ASSERT_FALSE(plan.unpublish_old || plan.publish);
  pkg_hub_state_after(&plan, &newer, &state);
  TEST_ASSERT_EQUAL_STRING("B", state.sent_text);

  // The level changed: the old pair goes, the new pair is published, in one step.
  pkg_alert_t medium = want_alert(true, PKG_ALERT_LEVEL_MEDIUM, "C");
  pkg_hub_plan(&medium, &state, &plan);
  TEST_ASSERT_TRUE(plan.unpublish_old);
  TEST_ASSERT_EQUAL_INT(PKG_ALERT_LEVEL_LOW, plan.old_level);
  TEST_ASSERT_TRUE(plan.publish);
  pkg_hub_state_after(&plan, &medium, &state);
  TEST_ASSERT_EQUAL_INT(PKG_ALERT_LEVEL_MEDIUM, state.declared_level);

  // The alert is gone: it is only unpublished.
  pkg_hub_plan(&none, &state, &plan);
  TEST_ASSERT_TRUE(plan.unpublish_old);
  TEST_ASSERT_EQUAL_INT(PKG_ALERT_LEVEL_MEDIUM, plan.old_level);
  TEST_ASSERT_FALSE(plan.publish || plan.send_text);
  pkg_hub_state_after(&plan, &none, &state);
  TEST_ASSERT_FALSE(state.declared);

  // A new hub connection (nothing declared) with the alert still wanted: published again.
  memset(&state, 0, sizeof(state));
  pkg_hub_plan(&medium, &state, &plan);
  TEST_ASSERT_TRUE(plan.publish);
  TEST_ASSERT_FALSE(plan.unpublish_old);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_equal_versions_match_and_any_difference_is_a_mismatch);
  RUN_TEST(test_semver_is_strict_so_zero_point_x_has_no_major_mismatch);
  RUN_TEST(test_suffixes_and_a_leading_v_are_ignored);
  RUN_TEST(test_anything_that_is_not_x_y_z_does_not_parse);
  RUN_TEST(test_the_version_is_read_from_the_packages_body);
  RUN_TEST(test_a_whole_body_that_is_not_the_package_says_so);
  RUN_TEST(test_a_body_cut_off_inside_the_version_is_unknown_never_not_the_package);
  RUN_TEST(test_no_package_or_matching_versions_make_no_alert);
  RUN_TEST(test_a_minor_or_patch_difference_is_low_and_a_major_one_is_medium);
  RUN_TEST(test_the_alert_text_always_fits_the_alerts_table);
  RUN_TEST(test_the_alert_is_published_under_the_standard_alerts_topics);
  RUN_TEST(test_publish_and_unpublish_messages);
  RUN_TEST(test_value_messages_are_msgpack_arrays_of_id_time_type_value);
  RUN_TEST(test_a_value_is_never_stamped_zero_and_never_overruns);
  RUN_TEST(test_each_board_publishes_its_own_alert_id);
  RUN_TEST(test_the_hubs_clock_is_measured_from_one_ping_and_never_stamps_zero);
  RUN_TEST(test_the_time_ping_and_its_pong_are_nt4_messages);
  RUN_TEST(test_the_hub_is_brought_in_step_one_change_at_a_time);
  return UNITY_END();
}
