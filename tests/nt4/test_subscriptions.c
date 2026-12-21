// BEHAVIOR: SUB-001, PAGE-033 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "nt4_subscriptions.h"

#include <stdio.h>
#include <string.h>

#include "unity.h"

void setUp(void) {
  nt4_subscriptions_reset();
}
void tearDown(void) {}

static void test_add_rejects_invalid_topics(void) {
  TEST_ASSERT_FALSE(nt4_subscriptions_add(NULL));
  TEST_ASSERT_FALSE(nt4_subscriptions_add(""));

  char too_long[NT4_SUBSCRIPTION_NAME_MAX + 1];
  memset(too_long, 'a', sizeof(too_long) - 1);
  too_long[sizeof(too_long) - 1] = '\0';
  TEST_ASSERT_FALSE(nt4_subscriptions_add(too_long));

  TEST_ASSERT_EQUAL_size_t(0, nt4_subscriptions_count());
}

static void test_add_rejects_names_that_would_break_out_of_json(void) {
  TEST_ASSERT_FALSE(nt4_subscriptions_add("x\",\"/y"));
  TEST_ASSERT_FALSE(nt4_subscriptions_add("a\\b"));
  TEST_ASSERT_FALSE(nt4_subscriptions_add("a\nb"));
  TEST_ASSERT_FALSE(
      nt4_subscriptions_add("a\x1f"
                            "b"));
  TEST_ASSERT_FALSE(
      nt4_subscriptions_add("a\x7f"
                            "b"));
  TEST_ASSERT_FALSE(nt4_subscriptions_add("\"}},{\"method\":\"publish\""));
  TEST_ASSERT_EQUAL_size_t(0, nt4_subscriptions_count());
  TEST_ASSERT_FALSE(nt4_topic_name_is_safe(NULL));
  TEST_ASSERT_FALSE(nt4_topic_name_is_safe(""));
  TEST_ASSERT_FALSE(nt4_topic_name_is_safe("a\"b"));
}

static void test_add_accepts_normal_and_utf8_names(void) {
  TEST_ASSERT_TRUE(nt4_topic_name_is_safe("/SmartDashboard/Shooter RPM-1.0"));
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/Robot/Pages/"));
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/caf\xc3\xa9/\xe2\x82\xac"));
  TEST_ASSERT_EQUAL_size_t(2, nt4_subscriptions_count());
}

static void test_rejected_name_does_not_consume_a_slot_when_full(void) {
  char name[16];
  for (size_t i = 0; i < NT4_MAX_SUBSCRIPTIONS - 1; ++i) {
    snprintf(name, sizeof(name), "/t%zu", i);
    TEST_ASSERT_TRUE(nt4_subscriptions_add(name));
  }
  TEST_ASSERT_FALSE(nt4_subscriptions_add("/bad\"name"));
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_SUBSCRIPTIONS - 1, nt4_subscriptions_count());
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/good"));
}

static void test_add_deduplicates_by_exact_name(void) {
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/FMSInfo/IsRedAlliance"));
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/FMSInfo/IsRedAlliance"));
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count());
}

static void test_add_fails_once_full(void) {
  char name[16];
  for (size_t i = 0; i < NT4_MAX_SUBSCRIPTIONS; ++i) {
    snprintf(name, sizeof(name), "/t%zu", i);
    TEST_ASSERT_TRUE(nt4_subscriptions_add(name));
  }
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_SUBSCRIPTIONS, nt4_subscriptions_count());
  TEST_ASSERT_FALSE(nt4_subscriptions_add("/one-too-many"));
}

static void test_remove_absent_topic_returns_false(void) {
  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/not-subscribed"));
  TEST_ASSERT_FALSE(nt4_subscriptions_remove(NULL));
}

static void test_remove_present_topic_shrinks_count(void) {
  nt4_subscriptions_add("/a");
  nt4_subscriptions_add("/b");
  TEST_ASSERT_TRUE(nt4_subscriptions_remove("/a"));
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count());
  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/a"));

  char out[256];
  const size_t len = nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out));
  TEST_ASSERT_GREATER_THAN(0, len);
  TEST_ASSERT_NOT_NULL(strstr(out, "\"topics\":[\"/b\"]"));
}

static void test_remove_frees_slot_for_full_set(void) {
  char name[16];
  for (size_t i = 0; i < NT4_MAX_SUBSCRIPTIONS; ++i) {
    snprintf(name, sizeof(name), "/t%zu", i);
    nt4_subscriptions_add(name);
  }
  TEST_ASSERT_FALSE(nt4_subscriptions_add("/one-too-many"));

  TEST_ASSERT_TRUE(nt4_subscriptions_remove("/t0"));
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/replacement"));
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_SUBSCRIPTIONS, nt4_subscriptions_count());
}

// Refcounted: a second holder of the same topic must not be unsubscribed
// when the first lets go.
static void test_shared_topic_survives_until_last_reference_removed(void) {
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/DriveState/Pose"));
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/DriveState/Pose"));
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count());

  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/DriveState/Pose"));  // set unchanged
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count());
  TEST_ASSERT_TRUE(nt4_subscriptions_remove("/DriveState/Pose"));  // last one
  TEST_ASSERT_EQUAL_size_t(0, nt4_subscriptions_count());
  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/DriveState/Pose"));
}

// A new reference to an existing name takes no slot, even when full.
static void test_existing_topic_can_gain_reference_when_full(void) {
  char name[16];
  for (size_t i = 0; i < NT4_MAX_SUBSCRIPTIONS; ++i) {
    snprintf(name, sizeof(name), "/t%zu", i);
    TEST_ASSERT_TRUE(nt4_subscriptions_add(name));
  }
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/t3"));
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_SUBSCRIPTIONS, nt4_subscriptions_count());
}

// remove() swaps the last entry into the freed slot -- its refcount must
// move with it.
static void test_refcount_follows_entry_moved_by_remove(void) {
  nt4_subscriptions_add("/a");
  nt4_subscriptions_add("/b");
  nt4_subscriptions_add("/b");                       // /b: 2 references, stored last
  TEST_ASSERT_TRUE(nt4_subscriptions_remove("/a"));  // /b moves into slot 0
  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/b"));
  TEST_ASSERT_TRUE(nt4_subscriptions_remove("/b"));
  TEST_ASSERT_EQUAL_size_t(0, nt4_subscriptions_count());
}

static void test_build_payload_empty_returns_zero(void) {
  char out[256];
  TEST_ASSERT_EQUAL_size_t(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out)));
}

static void test_build_payload_single_topic_shape(void) {
  nt4_subscriptions_add("/FMSInfo/IsRedAlliance");
  char out[256];
  const size_t len = nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out));
  TEST_ASSERT_GREATER_THAN(0, len);
  TEST_ASSERT_EQUAL_size_t(strlen(out), len);
  TEST_ASSERT_EQUAL_STRING(
      "[{\"method\":\"subscribe\",\"params\":{\"topics\":[\"/FMSInfo/IsRedAlliance\"],"
      "\"subuid\":2,\"options\":{\"prefix\":true,\"periodic\":0.033}}}]",
      out);
}

static void test_build_payload_multiple_topics_comma_separated(void) {
  nt4_subscriptions_add("/a");
  nt4_subscriptions_add("/b");
  nt4_subscriptions_add("/c");
  char out[256];
  const size_t len = nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out));
  TEST_ASSERT_GREATER_THAN(0, len);
  TEST_ASSERT_NOT_NULL(strstr(out, "\"topics\":[\"/a\",\"/b\",\"/c\"]"));
}

static void test_build_payload_buffer_too_small_returns_zero(void) {
  nt4_subscriptions_add("/FMSInfo/IsRedAlliance");
  char out[8];
  TEST_ASSERT_EQUAL_size_t(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out)));
}

// A selectable takes one prefix subscription: its base path plus "/". The trailing slash is just part of
// the name: deduplicated and refcounted by exact name, distinct from the bare base, and quoted as is.
static void test_a_trailing_slash_prefix_name_is_refcounted_like_any_other(void) {
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/Tunables/Auto Selectable/"));
  TEST_ASSERT_TRUE(
      nt4_subscriptions_add("/Tunables/Auto Selectable/"));  // a second selectable on the same base
  TEST_ASSERT_TRUE(
      nt4_subscriptions_add("/Tunables/Auto Selectable"));  // the bare name is a different name
  TEST_ASSERT_EQUAL_size_t(2, nt4_subscriptions_count());
  TEST_ASSERT_FALSE(
      nt4_subscriptions_remove("/Tunables/Auto Selectable/"));  // another holder remains
  TEST_ASSERT_TRUE(nt4_subscriptions_remove("/Tunables/Auto Selectable/"));
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count());
  TEST_ASSERT_FALSE(
      nt4_subscriptions_remove("/Tunables/Auto Selectable/"));  // nothing left to release
  char out[256];
  TEST_ASSERT_GREATER_THAN(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out)));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"topics\":[\"/Tunables/Auto Selectable\"]"));
  nt4_subscriptions_reset();
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/Tunables/Auto Selectable/"));
  TEST_ASSERT_GREATER_THAN(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out)));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"topics\":[\"/Tunables/Auto Selectable/\"]"));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"prefix\":true"));  // every subscription is a prefix match
}

// "<base>/" for the longest base a selectable accepts (48 characters) fits a subscription name, and four
// selectables next to the three permanent subscriptions fit the set and the payload buffer. The permanent
// subscriptions are now: the shared /Canary/ prefix (covers BootselMode, ActivePage, and CustomPages),
// the camera discovery prefix, and the ControlWord.
static void test_four_selectables_and_the_permanent_three_fit_the_set(void) {
  const char *permanent[] = {"/Canary/", "/CameraPublisher", "/DriverStation/ControlWord"};
  for (size_t i = 0; i < 3; ++i) {
    TEST_ASSERT_TRUE(nt4_subscriptions_add(permanent[i]));
  }
  char base[NT4_SUBSCRIPTION_NAME_MAX];
  for (int i = 0; i < 4; ++i) {
    memset(base, 'a' + i, 48);
    base[0] = '/';
    base[48] = '/';
    base[49] = '\0';
    TEST_ASSERT_TRUE(nt4_subscriptions_add(base));
  }
  TEST_ASSERT_EQUAL_size_t(7, nt4_subscriptions_count());
  char out[NT4_SUBSCRIBE_PAYLOAD_MAX];
  TEST_ASSERT_GREATER_THAN(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out)));
}

// The shared /Canary/ prefix subscription is refcounted: three call sites subscribe to it and one
// slot is used. After all three unsubscribe, the slot is freed.
static void test_canary_prefix_refcounted_across_three_subscribers(void) {
  const size_t before = nt4_subscriptions_count();

  // Three independent subscribers all subscribe to the same prefix
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/Canary/"));
  TEST_ASSERT_EQUAL_size_t(before + 1, nt4_subscriptions_count());

  TEST_ASSERT_TRUE(nt4_subscriptions_add("/Canary/"));
  TEST_ASSERT_EQUAL_size_t(before + 1, nt4_subscriptions_count());  // still one slot

  TEST_ASSERT_TRUE(nt4_subscriptions_add("/Canary/"));
  TEST_ASSERT_EQUAL_size_t(before + 1, nt4_subscriptions_count());  // still one slot

  // The payload contains the quoted prefix
  char out[256];
  TEST_ASSERT_GREATER_THAN(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out)));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"/Canary/\""));

  // All three must unsubscribe before the slot is freed
  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/Canary/"));  // first removal: refcount decrements
  TEST_ASSERT_EQUAL_size_t(before + 1, nt4_subscriptions_count());

  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/Canary/"));  // second removal: refcount decrements
  TEST_ASSERT_EQUAL_size_t(before + 1, nt4_subscriptions_count());

  TEST_ASSERT_TRUE(nt4_subscriptions_remove("/Canary/"));  // third removal: last one, slot freed
  TEST_ASSERT_EQUAL_size_t(before, nt4_subscriptions_count());
}

// The permanent names and the page's names go out as two subscriptions, so a
// page change re-sends only the page's (re-sending a subscription makes the
// server re-send every value it matches).
// BEHAVIOR: SUB-005
static void test_permanent_and_page_names_are_separate_subscriptions(void) {
  nt4_subscriptions_reset();
  TEST_ASSERT_TRUE(nt4_subscriptions_add_permanent("/Canary/"));
  TEST_ASSERT_TRUE(nt4_subscriptions_add("/Page/A"));
  char out[256];
  TEST_ASSERT_GREATER_THAN(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PERMANENT, out, sizeof(out)));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"topics\":[\"/Canary/\"]"));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"subuid\":1"));
  TEST_ASSERT_GREATER_THAN(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out)));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"topics\":[\"/Page/A\"]"));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"subuid\":2"));
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count_class(NT4_SUBSCRIPTION_PERMANENT));
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count_class(NT4_SUBSCRIPTION_PAGE));
  TEST_ASSERT_TRUE(nt4_subscriptions_contains("/Page/A"));
  TEST_ASSERT_FALSE(nt4_subscriptions_contains("/Page/B"));
}

// Only the class whose names changed is dirty: a page change never re-sends
// the permanent subscription.
// BEHAVIOR: SUB-005
static void test_only_the_class_that_changed_is_dirty(void) {
  nt4_subscriptions_reset();
  nt4_subscriptions_add_permanent("/Canary/");
  TEST_ASSERT_TRUE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PERMANENT));
  TEST_ASSERT_FALSE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PAGE));
  nt4_subscriptions_mark_clean(NT4_SUBSCRIPTION_PERMANENT);

  nt4_subscriptions_add("/Page/A");  // a page builds
  nt4_subscriptions_add("/Page/A");  // a second holder: no change on the wire
  TEST_ASSERT_TRUE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PAGE));
  TEST_ASSERT_FALSE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PERMANENT));
  nt4_subscriptions_mark_clean(NT4_SUBSCRIPTION_PAGE);
  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/Page/A"));
  TEST_ASSERT_FALSE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PAGE));
  TEST_ASSERT_TRUE(nt4_subscriptions_remove("/Page/A"));  // the page comes down
  TEST_ASSERT_TRUE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PAGE));
  TEST_ASSERT_FALSE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PERMANENT));
  char out[64];
  TEST_ASSERT_EQUAL_size_t(
      0, nt4_subscriptions_build_payload(NT4_SUBSCRIPTION_PAGE, out, sizeof(out)));

  nt4_subscriptions_mark_all_dirty();  // a new connection sends both
  TEST_ASSERT_TRUE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PERMANENT));
  TEST_ASSERT_TRUE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PAGE));
}

// A name a page holds that a permanent holder then asks for moves to the
// permanent subscription (both change) and stays there while the page lets go.
// BEHAVIOR: SUB-005
static void test_a_shared_name_moves_to_the_permanent_subscription(void) {
  nt4_subscriptions_reset();
  nt4_subscriptions_add("/DriverStation/ControlWord");  // an FMS card first
  nt4_subscriptions_mark_clean(NT4_SUBSCRIPTION_PAGE);
  nt4_subscriptions_add_permanent("/DriverStation/ControlWord");  // the screen policy
  TEST_ASSERT_TRUE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PERMANENT));
  TEST_ASSERT_TRUE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PAGE));
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count_class(NT4_SUBSCRIPTION_PERMANENT));
  TEST_ASSERT_EQUAL_size_t(0, nt4_subscriptions_count_class(NT4_SUBSCRIPTION_PAGE));
  nt4_subscriptions_mark_clean(NT4_SUBSCRIPTION_PERMANENT);
  nt4_subscriptions_mark_clean(NT4_SUBSCRIPTION_PAGE);
  TEST_ASSERT_FALSE(nt4_subscriptions_remove("/DriverStation/ControlWord"));  // the card goes
  TEST_ASSERT_FALSE(nt4_subscriptions_dirty(NT4_SUBSCRIPTION_PERMANENT));
  TEST_ASSERT_EQUAL_size_t(1, nt4_subscriptions_count_class(NT4_SUBSCRIPTION_PERMANENT));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_add_rejects_invalid_topics);
  RUN_TEST(test_add_rejects_names_that_would_break_out_of_json);
  RUN_TEST(test_add_accepts_normal_and_utf8_names);
  RUN_TEST(test_rejected_name_does_not_consume_a_slot_when_full);
  RUN_TEST(test_add_deduplicates_by_exact_name);
  RUN_TEST(test_add_fails_once_full);
  RUN_TEST(test_remove_absent_topic_returns_false);
  RUN_TEST(test_remove_present_topic_shrinks_count);
  RUN_TEST(test_remove_frees_slot_for_full_set);
  RUN_TEST(test_shared_topic_survives_until_last_reference_removed);
  RUN_TEST(test_existing_topic_can_gain_reference_when_full);
  RUN_TEST(test_refcount_follows_entry_moved_by_remove);
  RUN_TEST(test_build_payload_empty_returns_zero);
  RUN_TEST(test_build_payload_single_topic_shape);
  RUN_TEST(test_build_payload_multiple_topics_comma_separated);
  RUN_TEST(test_build_payload_buffer_too_small_returns_zero);
  RUN_TEST(test_a_trailing_slash_prefix_name_is_refcounted_like_any_other);
  RUN_TEST(test_four_selectables_and_the_permanent_three_fit_the_set);
  RUN_TEST(test_canary_prefix_refcounted_across_three_subscribers);
  RUN_TEST(test_permanent_and_page_names_are_separate_subscriptions);
  RUN_TEST(test_only_the_class_that_changed_is_dirty);
  RUN_TEST(test_a_shared_name_moves_to_the_permanent_subscription);
  return UNITY_END();
}
