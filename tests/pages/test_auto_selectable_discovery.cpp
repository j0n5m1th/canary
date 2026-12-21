// Tests for finding the autonomous-routine selectable (auto_selectable/auto_selectable_match.h, the
// pure rules, and auto_selectable/auto_selectable_discovery.cpp, the runtime search) for the
// Pre-Match page.
//
// The runtime part links the REAL discovery module against the REAL nt4_topics.c
// table and the real subscription set via tests/pages/fake_nt4_topic_table.cpp (only the
// transport is faked), so what is announced and subscribed behaves as on the board.
//
// BEHAVIOR: PAGE-041 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "auto_selectable/auto_selectable_discovery.h"
#include "auto_selectable/auto_selectable_match.h"

#include <cstdio>
#include <cstring>

#include "nt4/networktables_ws.h"
#include "nt4_subscriptions.h"
#include "nt4_topics.h"

extern "C" {
#include "unity.h"
unsigned long long bench_name_at_calls(void);
bool fake_is_subscribed(const char *topic);
}

namespace {

uint32_t s_next_id = 1;

void announce_string(const char *name, const char *value) {
  nt4_topics_announce(s_next_id, name, "string");
  if (value != nullptr) {
    TEST_ASSERT_TRUE(nt4_topics_set_string(s_next_id, value, std::strlen(value)));
  }
  ++s_next_id;
}

bool searching() {
  return fake_is_subscribed(auto_selectable::kSearchPrefix);
}

}  // namespace

void setUp(void) {
  nt4_topics_reset();
  nt4_subscriptions_reset();
  auto_selectable_discovery_reset();
  s_next_id = 1;
}

void tearDown(void) {}

// --- the pure rules --------------------------------------------------------------

static void test_matching_ignores_case_and_requires_the_auto_word(void) {
  TEST_ASSERT_TRUE(auto_selectable::base_names_an_auto_selectable("/Tunables/Auto Selectable"));
  TEST_ASSERT_TRUE(auto_selectable::base_names_an_auto_selectable("/Tunables/autoSelectable"));
  TEST_ASSERT_TRUE(auto_selectable::base_names_an_auto_selectable("/Tunables/Pick AUTONOMOUS"));
  TEST_ASSERT_TRUE(auto_selectable::base_names_an_auto_selectable("/Tunables/Drive/MyAuto"));
  TEST_ASSERT_FALSE(auto_selectable::base_names_an_auto_selectable("/Tunables/Alliance"));
  // Only what follows the prefix is searched.
  TEST_ASSERT_FALSE(auto_selectable::base_names_an_auto_selectable("/Tunables/"));
  TEST_ASSERT_FALSE(auto_selectable::base_names_an_auto_selectable(nullptr));
}

static void test_type_topic_base_extracts_the_base_path(void) {
  char base[auto_selectable::kBaseMax + 1];
  TEST_ASSERT_TRUE(
      auto_selectable::type_topic_base("/Tunables/Auto Selectable/.type", base, sizeof(base)));
  TEST_ASSERT_EQUAL_STRING("/Tunables/Auto Selectable", base);
  TEST_ASSERT_TRUE(auto_selectable::type_topic_base("/Tunables/a/b/.type", base, sizeof(base)));
  TEST_ASSERT_EQUAL_STRING("/Tunables/a/b", base);

  TEST_ASSERT_FALSE(
      auto_selectable::type_topic_base("/Tunables/Auto Selectable/options", base, sizeof(base)));
  TEST_ASSERT_FALSE(
      auto_selectable::type_topic_base("/Other/Auto Selectable/.type", base, sizeof(base)));
  TEST_ASSERT_FALSE(auto_selectable::type_topic_base("/Tunables//.type", base, sizeof(base)));
  TEST_ASSERT_FALSE(auto_selectable::type_topic_base("/Tunables/.type", base, sizeof(base)));
  TEST_ASSERT_FALSE(auto_selectable::type_topic_base(nullptr, base, sizeof(base)));
}

static void test_a_base_nt4selectable_cannot_drive_is_skipped(void) {
  // 48 characters is the longest base ("/selected/value" must still fit a 63-byte name).
  char forty_eight[64];
  std::strcpy(forty_eight, "/Tunables/auto");
  while (std::strlen(forty_eight) < auto_selectable::kBaseMax) {
    std::strcat(forty_eight, "x");
  }
  char topic[80];
  std::snprintf(topic, sizeof(topic), "%s/.type", forty_eight);
  char base[auto_selectable::kBaseMax + 8];
  TEST_ASSERT_TRUE(auto_selectable::type_topic_base(topic, base, sizeof(base)));
  std::snprintf(topic, sizeof(topic), "%sx/.type", forty_eight);
  TEST_ASSERT_FALSE(auto_selectable::type_topic_base(topic, base, sizeof(base)));
}

static void test_only_selectable_counts_as_the_type(void) {
  TEST_ASSERT_TRUE(auto_selectable::type_value_is_selectable("Selectable"));
  TEST_ASSERT_FALSE(auto_selectable::type_value_is_selectable("selectable"));
  TEST_ASSERT_FALSE(auto_selectable::type_value_is_selectable("Command"));
  TEST_ASSERT_FALSE(auto_selectable::type_value_is_selectable(""));
  TEST_ASSERT_FALSE(auto_selectable::type_value_is_selectable(nullptr));
}

// --- the search ------------------------------------------------------------------

static void test_a_matching_selectable_is_found_and_the_search_released(void) {
  announce_string("/Tunables/Auto Selectable/.type", "Selectable");
  announce_string("/Tunables/Auto Selectable/active", "Two Piece");

  TEST_ASSERT_NULL(auto_selectable_base());
  auto_selectable_discovery_poll(0);
  TEST_ASSERT_EQUAL_STRING("/Tunables/Auto Selectable", auto_selectable_base());
  TEST_ASSERT_FALSE_MESSAGE(searching(), "the search subscription is released once found");
}

static void test_finding_one_bumps_the_generation_once(void) {
  const uint32_t before = auto_selectable_generation();
  announce_string("/Tunables/Auto Selectable/.type", "Selectable");
  auto_selectable_discovery_poll(0);
  TEST_ASSERT_EQUAL_UINT32(before + 1, auto_selectable_generation());
  auto_selectable_discovery_poll(10000);
  auto_selectable_discovery_poll(20000);
  TEST_ASSERT_EQUAL_UINT32(before + 1, auto_selectable_generation());
}

static void test_name_without_auto_or_wrong_type_is_not_a_match(void) {
  announce_string("/Tunables/Alliance/.type", "Selectable");   // not an auto selectable
  announce_string("/Tunables/Auto Command/.type", "Command");  // wrong type
  announce_string("/Tunables/Auto Value/.type", "Number");     // wrong type
  auto_selectable_discovery_poll(0);
  TEST_ASSERT_NULL(auto_selectable_base());
  TEST_ASSERT_TRUE(searching());
}

static void test_the_search_holds_one_prefix_subscription_only_while_wanted(void) {
  TEST_ASSERT_FALSE(searching());
  auto_selectable_discovery_poll(0);
  TEST_ASSERT_TRUE(searching());
  auto_selectable_discovery_poll(100);  // not a second reference
  auto_selectable_discovery_release();  // the page was left
  TEST_ASSERT_FALSE_MESSAGE(searching(), "one release balances the one grant");
  auto_selectable_discovery_release();
  TEST_ASSERT_FALSE(searching());
}

static void test_it_rescans_every_five_seconds_while_nothing_is_found(void) {
  announce_string("/Tunables/Alliance/.type", "Selectable");
  auto_selectable_discovery_poll(0);  // arrives: scans at once
  unsigned long long calls = bench_name_at_calls();

  auto_selectable_discovery_poll(500);
  TEST_ASSERT_EQUAL_UINT64_MESSAGE(calls, bench_name_at_calls(), "no scan 500 ms in");
  auto_selectable_discovery_poll(1000);  // one second after the table last gained topics
  TEST_ASSERT_TRUE(bench_name_at_calls() > calls);
  calls = bench_name_at_calls();

  // The table is unchanged now: the next scan is five seconds on.
  auto_selectable_discovery_poll(3000);
  auto_selectable_discovery_poll(5999);
  TEST_ASSERT_EQUAL_UINT64_MESSAGE(calls, bench_name_at_calls(), "quiet between rescans");
  auto_selectable_discovery_poll(6000);
  TEST_ASSERT_TRUE(bench_name_at_calls() > calls);
}

static void test_a_selectable_that_appears_later_is_found_at_the_next_scan(void) {
  auto_selectable_discovery_poll(0);
  TEST_ASSERT_NULL(auto_selectable_base());

  announce_string("/Tunables/Auto Selectable/.type", "Selectable");
  auto_selectable_discovery_poll(1000);
  auto_selectable_discovery_poll(6000);
  TEST_ASSERT_EQUAL_STRING("/Tunables/Auto Selectable", auto_selectable_base());
}

static void test_a_type_value_that_trails_its_announce_is_picked_up(void) {
  nt4_topics_announce(s_next_id, "/Tunables/Auto Selectable/.type", "string");  // no value yet
  const uint32_t id = s_next_id++;
  auto_selectable_discovery_poll(0);
  TEST_ASSERT_NULL(auto_selectable_base());

  TEST_ASSERT_TRUE(nt4_topics_set_string(id, "Selectable", std::strlen("Selectable")));
  auto_selectable_discovery_poll(1000);  // the quick rescan after a new topic
  TEST_ASSERT_EQUAL_STRING("/Tunables/Auto Selectable", auto_selectable_base());
}

static void test_the_first_match_is_kept_for_the_session(void) {
  announce_string("/Tunables/Auto Selectable/.type", "Selectable");
  auto_selectable_discovery_poll(0);
  announce_string("/Tunables/Auto Two/.type", "Selectable");
  auto_selectable_discovery_poll(60000);
  TEST_ASSERT_EQUAL_STRING("/Tunables/Auto Selectable", auto_selectable_base());

  // Leaving and coming back to the page neither searches nor forgets.
  auto_selectable_discovery_release();
  auto_selectable_discovery_poll(62000);
  TEST_ASSERT_FALSE(searching());
  TEST_ASSERT_EQUAL_STRING("/Tunables/Auto Selectable", auto_selectable_base());
}

static void test_the_status_card_says_nothing_was_found(void) {
  char text[32];
  TEST_ASSERT_TRUE(auto_selectable_provide_status(text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("None found", text);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_matching_ignores_case_and_requires_the_auto_word);
  RUN_TEST(test_type_topic_base_extracts_the_base_path);
  RUN_TEST(test_a_base_nt4selectable_cannot_drive_is_skipped);
  RUN_TEST(test_only_selectable_counts_as_the_type);
  RUN_TEST(test_a_matching_selectable_is_found_and_the_search_released);
  RUN_TEST(test_finding_one_bumps_the_generation_once);
  RUN_TEST(test_name_without_auto_or_wrong_type_is_not_a_match);
  RUN_TEST(test_the_search_holds_one_prefix_subscription_only_while_wanted);
  RUN_TEST(test_it_rescans_every_five_seconds_while_nothing_is_found);
  RUN_TEST(test_a_selectable_that_appears_later_is_found_at_the_next_scan);
  RUN_TEST(test_a_type_value_that_trails_its_announce_is_picked_up);
  RUN_TEST(test_the_first_match_is_kept_for_the_session);
  RUN_TEST(test_the_status_card_says_nothing_was_found);
  return UNITY_END();
}
