// Tests for the swerve library detection (swerve/swerve_source.cpp) that the Swerve and Field pages
// read their topics through.
//
// Links the REAL module against the REAL nt4_topics.c table and subscription set via
// tests/pages/fake_nt4_topic_table.cpp (only the transport is faked).
//
// BEHAVIOR: PAGE-055 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "swerve/swerve_source.h"

#include <cstring>

#include "nt4/networktables_ws.h"
#include "nt4_subscriptions.h"
#include "nt4_topics.h"

extern "C" {
#include "unity.h"
bool fake_is_subscribed(const char *topic);
}

namespace {

constexpr const char *kCtreStates = "/DriveState/ModuleStates";
constexpr const char *kYagslStates = "/Mechanisms/swerve/states/current";
constexpr const char *kAdvantageKitStates = "/AdvantageKit/RealOutputs/SwerveStates/Measured";

uint32_t s_next_id = 1;

uint32_t announce(const char *name) {
  const uint32_t id = s_next_id++;
  nt4_topics_announce(id, name, "struct:SwerveModuleVelocity[]");
  return id;
}

void publish(uint32_t id) {
  const uint8_t value[64] = {};
  TEST_ASSERT_TRUE(nt4_topics_set_raw(id, value, sizeof(value)));
}

}  // namespace

void setUp(void) {
  swerve_source_connection_lost();  // before the set is cleared: it gives back what it holds
  nt4_topics_reset();
  nt4_subscriptions_reset();
  s_next_id = 1;
}

void tearDown(void) {}

static void test_roles_resolve_to_ctre_until_a_library_is_found(void) {
  TEST_ASSERT_EQUAL_STRING("/DriveState/Pose", swerve_source_resolve("@swerve/pose"));
  TEST_ASSERT_EQUAL_STRING("/DriveState/Speeds", swerve_source_resolve("@swerve/speeds"));
  TEST_ASSERT_EQUAL_STRING(kCtreStates, swerve_source_resolve("@swerve/module_states"));
  TEST_ASSERT_EQUAL_STRING("/DriveState/Pose", swerve_source_pose_topic());
}

static void test_a_literal_topic_and_an_unknown_role_are_left_alone(void) {
  TEST_ASSERT_EQUAL_STRING("/Robot/Pose", swerve_source_resolve("/Robot/Pose"));
  TEST_ASSERT_EQUAL_STRING("@swerve/nope", swerve_source_resolve("@swerve/nope"));
  TEST_ASSERT_NULL(swerve_source_resolve(nullptr));
  TEST_ASSERT_TRUE(swerve_source_topic_is_role("@swerve/pose"));
  TEST_ASSERT_FALSE(swerve_source_topic_is_role("/DriveState/Pose"));
  TEST_ASSERT_FALSE(swerve_source_topic_is_role(nullptr));
}

static void test_the_search_holds_every_librarys_topic_until_released(void) {
  swerve_source_begin_search();
  TEST_ASSERT_TRUE(fake_is_subscribed(kCtreStates));
  TEST_ASSERT_TRUE(fake_is_subscribed(kYagslStates));
  TEST_ASSERT_TRUE(fake_is_subscribed(kAdvantageKitStates));

  swerve_source_release();
  TEST_ASSERT_FALSE(fake_is_subscribed(kCtreStates));
  TEST_ASSERT_FALSE(fake_is_subscribed(kYagslStates));
  TEST_ASSERT_FALSE(fake_is_subscribed(kAdvantageKitStates));
}

static void test_yagsl_is_detected_and_the_page_rebuilt(void) {
  const uint32_t yagsl = announce(kYagslStates);
  const uint32_t seen = swerve_source_generation();
  swerve_source_begin_search();
  publish(yagsl);
  TEST_ASSERT_FALSE(swerve_source_page_poll(seen, 10));   // seen, settling
  TEST_ASSERT_FALSE(swerve_source_page_poll(seen, 300));  // still settling
  TEST_ASSERT_TRUE(swerve_source_page_poll(seen, 600));   // chosen: the page is stale

  TEST_ASSERT_EQUAL_STRING("/Mechanisms/swerve/pose", swerve_source_resolve("@swerve/pose"));
  TEST_ASSERT_EQUAL_STRING("/Mechanisms/swerve/pose", swerve_source_pose_topic());
  TEST_ASSERT_EQUAL_STRING("/Mechanisms/swerve/chassis/current",
                           swerve_source_resolve("@swerve/speeds"));
  TEST_ASSERT_EQUAL_STRING(kYagslStates, swerve_source_resolve("@swerve/module_states"));
  TEST_ASSERT_FALSE(fake_is_subscribed(kYagslStates));  // the search is over

  // The rebuilt page, on the new generation, has nothing more to do.
  const uint32_t rebuilt = swerve_source_generation();
  TEST_ASSERT_NOT_EQUAL(seen, rebuilt);
  TEST_ASSERT_FALSE(swerve_source_page_poll(rebuilt, 700));
  TEST_ASSERT_FALSE(fake_is_subscribed(kAdvantageKitStates));
}

static void test_advantagekit_is_detected(void) {
  const uint32_t advantagekit = announce(kAdvantageKitStates);
  const uint32_t seen = swerve_source_generation();
  swerve_source_begin_search();
  publish(advantagekit);
  swerve_source_page_poll(seen, 10);
  TEST_ASSERT_TRUE(swerve_source_page_poll(seen, 600));
  TEST_ASSERT_EQUAL_STRING("/AdvantageKit/RealOutputs/Odometry/Robot",
                           swerve_source_resolve("@swerve/pose"));
}

static void test_ctre_needs_no_rebuild(void) {
  const uint32_t ctre = announce(kCtreStates);
  const uint32_t seen = swerve_source_generation();
  swerve_source_begin_search();
  publish(ctre);
  swerve_source_page_poll(seen, 10);
  TEST_ASSERT_FALSE(swerve_source_page_poll(seen, 600));
  TEST_ASSERT_EQUAL_UINT32(seen, swerve_source_generation());
  TEST_ASSERT_FALSE(fake_is_subscribed(kYagslStates));  // found: the search is released
}

static void test_ctre_wins_over_a_library_that_published_first(void) {
  const uint32_t ctre = announce(kCtreStates);
  const uint32_t advantagekit = announce(kAdvantageKitStates);
  const uint32_t seen = swerve_source_generation();
  swerve_source_begin_search();
  publish(advantagekit);
  swerve_source_page_poll(seen, 10);
  publish(ctre);  // arrives while settling
  TEST_ASSERT_FALSE(swerve_source_page_poll(seen, 600));
  TEST_ASSERT_EQUAL_STRING("/DriveState/Pose", swerve_source_pose_topic());
}

static void test_a_value_left_from_an_earlier_program_does_not_count(void) {
  const uint32_t yagsl = announce(kYagslStates);
  publish(yagsl);  // stored before this search began
  const uint32_t seen = swerve_source_generation();
  swerve_source_begin_search();
  swerve_source_page_poll(seen, 10);
  TEST_ASSERT_FALSE(swerve_source_page_poll(seen, 5000));
  TEST_ASSERT_EQUAL_STRING("/DriveState/Pose", swerve_source_pose_topic());
  TEST_ASSERT_TRUE(fake_is_subscribed(kYagslStates));  // still looking
}

static void test_a_topic_that_loses_its_value_is_not_a_detection(void) {
  const uint32_t yagsl = announce(kYagslStates);
  publish(yagsl);  // left from an earlier program
  const uint32_t seen = swerve_source_generation();
  swerve_source_begin_search();
  TEST_ASSERT_TRUE(nt4_topics_unannounce(yagsl, kYagslStates));  // its generation drops to 0
  TEST_ASSERT_FALSE(swerve_source_page_poll(seen, 10));
  TEST_ASSERT_FALSE(swerve_source_page_poll(seen, 5000));
  TEST_ASSERT_EQUAL_STRING("/DriveState/Pose", swerve_source_pose_topic());
}

static void test_a_value_stored_before_the_first_poll_still_counts(void) {
  // The page's own subscription can fetch CTRE's value before the page manager's next poll: the
  // search began at mount, so it is fresh and CTRE wins over AdvantageKit.
  const uint32_t ctre = announce(kCtreStates);
  const uint32_t advantagekit = announce(kAdvantageKitStates);
  const uint32_t seen = swerve_source_generation();
  swerve_source_begin_search();
  publish(ctre);
  publish(advantagekit);
  swerve_source_page_poll(seen, 0);
  TEST_ASSERT_FALSE(swerve_source_page_poll(seen, 600));
  TEST_ASSERT_EQUAL_STRING("/DriveState/Pose", swerve_source_pose_topic());
  TEST_ASSERT_EQUAL_UINT32(seen, swerve_source_generation());
}

static void test_the_choice_is_forgotten_when_the_connection_drops(void) {
  const uint32_t yagsl = announce(kYagslStates);
  const uint32_t seen = swerve_source_generation();
  swerve_source_begin_search();
  publish(yagsl);
  swerve_source_page_poll(seen, 10);
  TEST_ASSERT_TRUE(swerve_source_page_poll(seen, 600));

  swerve_source_connection_lost();
  TEST_ASSERT_EQUAL_STRING("/DriveState/Pose", swerve_source_pose_topic());
  TEST_ASSERT_EQUAL_STRING(kCtreStates, swerve_source_resolve("@swerve/module_states"));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_roles_resolve_to_ctre_until_a_library_is_found);
  RUN_TEST(test_a_literal_topic_and_an_unknown_role_are_left_alone);
  RUN_TEST(test_the_search_holds_every_librarys_topic_until_released);
  RUN_TEST(test_yagsl_is_detected_and_the_page_rebuilt);
  RUN_TEST(test_advantagekit_is_detected);
  RUN_TEST(test_ctre_needs_no_rebuild);
  RUN_TEST(test_ctre_wins_over_a_library_that_published_first);
  RUN_TEST(test_a_value_left_from_an_earlier_program_does_not_count);
  RUN_TEST(test_a_topic_that_loses_its_value_is_not_a_detection);
  RUN_TEST(test_a_value_stored_before_the_first_poll_still_counts);
  RUN_TEST(test_the_choice_is_forgotten_when_the_connection_drops);
  return UNITY_END();
}
