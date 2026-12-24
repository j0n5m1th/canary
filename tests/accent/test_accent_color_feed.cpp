// The NT4 side of the accent color feature: subscribing to /Canary/AccentColor
// and turning its value (or its absence) into a color for the theme. The decode
// itself is test_accent_color (in tests/widgets/); this checks the plumbing around
// it, against the NT4 fake.
// BEHAVIOR: PAGE-037 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "accent/accent_color_feed.h"

#include "identity/device_identity.h"

#include <cstring>

#include "nt4/networktables_ws.h"
#include "fake_networktables_ws.h"
#include "widgets/accent_color.h"

extern "C" {
#include "unity.h"
}

// Stub for the feed's call to accent_color_apply().
static int g_apply_count = 0;
static uint32_t g_last_rgb = 0;

void accent_color_apply(uint32_t rgb) {
  g_apply_count++;
  g_last_rgb = rgb;
}

void setUp() {
  fake_nt4_set_status("Connected");
  fake_nt4_clear_string(NT4_ACCENT_COLOR_TOPIC);
  fake_nt4_clear_string(device_topic(DEVICE_TOPIC_ACCENT_COLOR));
  g_apply_count = 0;
  g_last_rgb = 0;
  accent_color_feed_reset_for_test();
}

void tearDown() {}

static void test_no_topic_published_stays_default(void) {
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(0, g_apply_count);
}

static void test_a_valid_hex_color_is_applied(void) {
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#ff0000");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  TEST_ASSERT_EQUAL_HEX32(0xff0000, g_last_rgb);
}

static void test_polling_again_with_unchanged_value_does_not_reapply(void) {
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#ff0000");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
}

static void test_a_value_change_is_applied(void) {
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#ff0000");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#00ff00");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
  TEST_ASSERT_EQUAL_HEX32(0x00ff00, g_last_rgb);
}

static void test_hex_without_hash_is_valid(void) {
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "00ff00");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  TEST_ASSERT_EQUAL_HEX32(0x00ff00, g_last_rgb);
}

static void test_an_invalid_value_reverts_to_default(void) {
  // Set a non-default value first
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#ff0000");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  // Now set an invalid value (should resolve to default)
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "banana");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, g_last_rgb);
}

static void test_clearing_the_topic_reverts_to_default(void) {
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#ff6600");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  fake_nt4_clear_string(NT4_ACCENT_COLOR_TOPIC);
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, g_last_rgb);
}

static void test_a_default_color_when_already_default_does_not_reapply(void) {
  // Set a non-default value first
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#ff0000");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  // Now set it to the default color (uppercase)
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#66BF0D");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
  // Poll again with the same (default) value
  accent_color_feed_poll();
  // Should not reapply if already at default.
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
}

static void test_an_empty_string_reverts_to_default(void) {
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#ff0000");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
  TEST_ASSERT_EQUAL_HEX32(accent_color::kDefaultBase, g_last_rgb);
}

// Several boards: this one's own color beats the common one, until it is cleared.
// BEHAVIOR: MULTI-003
static void test_this_boards_own_color_beats_the_common_one_until_cleared(void) {
  const char *own = device_topic(DEVICE_TOPIC_ACCENT_COLOR);
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#ff0000");
  accent_color_feed_poll();
  fake_nt4_set_string(own, "#0000ff");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_HEX32(0x0000ff, g_last_rgb);
  const int applied = g_apply_count;
  fake_nt4_set_string(NT4_ACCENT_COLOR_TOPIC, "#00ff00");  // a later common write changes nothing
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_INT(applied, g_apply_count);
  fake_nt4_set_string(own, "");
  accent_color_feed_poll();
  TEST_ASSERT_EQUAL_HEX32(0x00ff00, g_last_rgb);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_no_topic_published_stays_default);
  RUN_TEST(test_a_valid_hex_color_is_applied);
  RUN_TEST(test_polling_again_with_unchanged_value_does_not_reapply);
  RUN_TEST(test_a_value_change_is_applied);
  RUN_TEST(test_hex_without_hash_is_valid);
  RUN_TEST(test_an_invalid_value_reverts_to_default);
  RUN_TEST(test_clearing_the_topic_reverts_to_default);
  RUN_TEST(test_a_default_color_when_already_default_does_not_reapply);
  RUN_TEST(test_an_empty_string_reverts_to_default);
  RUN_TEST(test_this_boards_own_color_beats_the_common_one_until_cleared);
  return UNITY_END();
}
