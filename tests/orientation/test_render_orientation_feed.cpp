// The NT4 side of the render orientation override: reading /Canary/RenderOrientation and
// telling the board when the resolved orientation changes. The string decode itself is
// test_render_orientation; this checks the plumbing around it, against the NT4 fake.
// BEHAVIOR: DISP-018 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "identity/device_identity.h"
#include "orientation/render_orientation_feed.h"

#include "board/board.h"
#include "nt4/networktables_ws.h"
#include "fake_networktables_ws.h"

extern "C" {
#include "unity.h"
}

// Stub for the feed's call into the board.
static int g_apply_count = 0;
static RenderOrientation g_last = RenderOrientation::kDynamic;

void canary_board_set_render_orientation(RenderOrientation orientation) {
  g_apply_count++;
  g_last = orientation;
}

static int as_int(RenderOrientation orientation) {
  return static_cast<int>(orientation);
}

static void set_value(const char *text) {
  fake_nt4_set_string(NT4_RENDER_ORIENTATION_TOPIC, text);
  render_orientation_feed_poll();
}

void setUp() {
  fake_nt4_clear_string(device_topic(DEVICE_TOPIC_RENDER_ORIENTATION));
  fake_nt4_set_status("Connected");
  fake_nt4_clear_string(NT4_RENDER_ORIENTATION_TOPIC);
  g_apply_count = 0;
  g_last = RenderOrientation::kDynamic;
  render_orientation_feed_reset_for_test();
}

void tearDown() {}

static void test_no_topic_published_leaves_the_board_alone(void) {
  render_orientation_feed_poll();
  TEST_ASSERT_EQUAL_INT(0, g_apply_count);
}

static void test_each_valid_value_is_applied(void) {
  set_value("portrait");
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kPortrait), as_int(g_last));
  set_value("landscape");
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kLandscape), as_int(g_last));
  set_value("portrait-flipped");
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kPortraitFlipped), as_int(g_last));
  set_value("landscape-flipped");
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kLandscapeFlipped), as_int(g_last));
  TEST_ASSERT_EQUAL_INT(4, g_apply_count);
}

static void test_dynamic_published_first_is_not_applied(void) {
  // It is already the board's state; there is nothing to tell it.
  set_value("dynamic");
  TEST_ASSERT_EQUAL_INT(0, g_apply_count);
}

static void test_polling_again_with_an_unchanged_value_does_not_reapply(void) {
  set_value("portrait");
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  render_orientation_feed_poll();
  render_orientation_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
}

static void test_rewriting_the_same_value_does_not_reapply(void) {
  set_value("portrait");
  set_value("portrait");
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
}

static void test_an_invalid_value_reverts_to_dynamic(void) {
  set_value("portrait");
  set_value("sideways");
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kDynamic), as_int(g_last));
}

static void test_an_empty_value_reverts_to_dynamic(void) {
  set_value("landscape");
  set_value("");
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kDynamic), as_int(g_last));
}

static void test_clearing_the_topic_reverts_to_dynamic(void) {
  set_value("landscape");
  fake_nt4_clear_string(NT4_RENDER_ORIENTATION_TOPIC);
  render_orientation_feed_poll();
  TEST_ASSERT_EQUAL_INT(2, g_apply_count);
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kDynamic), as_int(g_last));
}

static void test_the_override_survives_a_disconnect(void) {
  set_value("portrait");
  fake_nt4_set_status("Idle");
  render_orientation_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kPortrait), as_int(g_last));
}

static void test_a_value_already_present_at_boot_is_applied_on_the_first_poll(void) {
  fake_nt4_set_string(NT4_RENDER_ORIENTATION_TOPIC, "landscape-flipped");
  render_orientation_feed_poll();
  TEST_ASSERT_EQUAL_INT(1, g_apply_count);
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kLandscapeFlipped), as_int(g_last));
}

static void test_init_takes_the_common_topic_and_this_boards_prefix_once_each(void) {
  const size_t before = fake_nt4_subscription_count();
  render_orientation_feed_init();
  // The common topic and the board's own prefix (which it shares with the other consumers)...
  TEST_ASSERT_TRUE(fake_nt4_subscription_count() <= before + 2);
  // ...and it is refcounted by name, so a second holder adds no slot.
  const size_t after_first = fake_nt4_subscription_count();
  render_orientation_feed_init();
  TEST_ASSERT_EQUAL_UINT(after_first, fake_nt4_subscription_count());
}

// Several boards: this one's own orientation beats the common one, until it is cleared.
// BEHAVIOR: MULTI-003
static void test_this_boards_own_orientation_beats_the_common_one_until_cleared(void) {
  const char *own = device_topic(DEVICE_TOPIC_RENDER_ORIENTATION);
  set_value("portrait");
  render_orientation_feed_poll();
  fake_nt4_set_string(own, "landscape-flipped");
  render_orientation_feed_poll();
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kLandscapeFlipped), as_int(g_last));
  const int applied = g_apply_count;
  set_value("landscape");  // a later common write changes nothing
  render_orientation_feed_poll();
  TEST_ASSERT_EQUAL_INT(applied, g_apply_count);
  fake_nt4_set_string(own, "");
  render_orientation_feed_poll();
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kLandscape), as_int(g_last));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_no_topic_published_leaves_the_board_alone);
  RUN_TEST(test_each_valid_value_is_applied);
  RUN_TEST(test_dynamic_published_first_is_not_applied);
  RUN_TEST(test_polling_again_with_an_unchanged_value_does_not_reapply);
  RUN_TEST(test_rewriting_the_same_value_does_not_reapply);
  RUN_TEST(test_an_invalid_value_reverts_to_dynamic);
  RUN_TEST(test_an_empty_value_reverts_to_dynamic);
  RUN_TEST(test_clearing_the_topic_reverts_to_dynamic);
  RUN_TEST(test_the_override_survives_a_disconnect);
  RUN_TEST(test_a_value_already_present_at_boot_is_applied_on_the_first_poll);
  RUN_TEST(test_init_takes_the_common_topic_and_this_boards_prefix_once_each);
  RUN_TEST(test_this_boards_own_orientation_beats_the_common_one_until_cleared);
  return UNITY_END();
}
