// BEHAVIOR: ALERT-004 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "alerts_hub.h"

#include <stdio.h>
#include <string.h>

#include "alerts_table.h"
#include "unity.h"

void setUp(void) {
  alerts_table_reset();
  alerts_hub_reset();
}
void tearDown(void) {}

static void check_parse(const char *name, const char *group, int level, const char *id,
                        alerts_hub_leaf_t leaf) {
  char got_group[ALERTS_STR_MAX];
  char got_id[ALERTS_STR_MAX];
  int got_level = -1;
  alerts_hub_leaf_t got_leaf;
  TEST_ASSERT_TRUE_MESSAGE(alerts_hub_parse_name(name, got_group, sizeof(got_group), &got_level,
                                                 got_id, sizeof(got_id), &got_leaf),
                           name);
  TEST_ASSERT_EQUAL_STRING(group, got_group);
  TEST_ASSERT_EQUAL_INT(level, got_level);
  TEST_ASSERT_EQUAL_STRING(id, got_id);
  TEST_ASSERT_EQUAL_INT(leaf, got_leaf);
}

static bool parses(const char *name) {
  char group[ALERTS_STR_MAX];
  char id[ALERTS_STR_MAX];
  int level;
  alerts_hub_leaf_t leaf;
  return alerts_hub_parse_name(name, group, sizeof(group), &level, id, sizeof(id), &leaf);
}

static void test_the_robots_and_vendors_alert_topics_parse(void) {
  check_parse("/Netcomm/Alerts/Alerts/2/alert-1/active", "Alerts", 2, "alert-1",
              ALERTS_HUB_LEAF_ACTIVE);
  check_parse("/Netcomm/Alerts/Alerts/0/alert-3/text", "Alerts", 0, "alert-3",
              ALERTS_HUB_LEAF_TEXT);
  // A vendor alert: a group with a space, an id with spaces, quotes and parentheses (as announced).
  check_parse("/Netcomm/Alerts/Phoenix 6/0/Pigeon 2 0 (\"can_s2\") FirmVersCheck/active",
              "Phoenix 6", 0, "Pigeon 2 0 (\"can_s2\") FirmVersCheck", ALERTS_HUB_LEAF_ACTIVE);
  check_parse("/Netcomm/Alerts/Phoenix 6/1/Signal Logger Low Storage/text", "Phoenix 6", 1,
              "Signal Logger Low Storage", ALERTS_HUB_LEAF_TEXT);
}

static void test_an_id_may_contain_slashes_and_the_prefix_slash_is_optional(void) {
  check_parse("/Netcomm/Alerts/Drive/1/left/front/active", "Drive", 1, "left/front",
              ALERTS_HUB_LEAF_ACTIVE);
  check_parse("Netcomm/Alerts/Drive/1/x/text", "Drive", 1, "x", ALERTS_HUB_LEAF_TEXT);
}

static void test_names_that_are_not_alert_topics_do_not_parse(void) {
  TEST_ASSERT_FALSE(parses("/sys/cpu"));
  TEST_ASSERT_FALSE(parses("/Netcomm/Status/HasUserCode"));
  TEST_ASSERT_FALSE(parses("/Netcomm/Alerts/"));
  TEST_ASSERT_FALSE(parses("/Netcomm/Alerts/Alerts/2/alert-1"));          // no leaf
  TEST_ASSERT_FALSE(parses("/Netcomm/Alerts/Alerts/2/alert-1/enabled"));  // an unknown leaf
  TEST_ASSERT_FALSE(
      parses("/Netcomm/Alerts/Alerts/high/alert-1/active"));       // a level must be digits
  TEST_ASSERT_FALSE(parses("/Netcomm/Alerts/Alerts/2//active"));   // no id
  TEST_ASSERT_FALSE(parses("/Netcomm/Alerts//2/alert-1/active"));  // no group
  TEST_ASSERT_FALSE(parses("/Netcomm/Alerts/Alerts/2/active"));    // no id at all
}

static void test_long_ids_and_groups_are_truncated_not_overrun(void) {
  char name[400] = "/Netcomm/Alerts/";
  for (int i = 0; i < 100; ++i) {
    strcat(name, "g");
  }
  strcat(name, "/1/");
  for (int i = 0; i < 100; ++i) {
    strcat(name, "i");
  }
  strcat(name, "/active");
  char group[ALERTS_STR_MAX];
  char id[ALERTS_STR_MAX];
  int level;
  alerts_hub_leaf_t leaf;
  TEST_ASSERT_TRUE(
      alerts_hub_parse_name(name, group, sizeof(group), &level, id, sizeof(id), &leaf));
  TEST_ASSERT_EQUAL_size_t(ALERTS_STR_MAX - 1, strlen(group));
  TEST_ASSERT_EQUAL_size_t(ALERTS_STR_MAX - 1, strlen(id));
}

static void test_an_announced_alert_gets_its_text_and_state_from_its_two_topics(void) {
  TEST_ASSERT_TRUE(alerts_hub_announce(10, "/Netcomm/Alerts/Alerts/2/alert-1/text"));
  TEST_ASSERT_TRUE(alerts_hub_announce(11, "/Netcomm/Alerts/Alerts/2/alert-1/active"));
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());  // one alert, two topics
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_active_count());

  alerts_hub_set_text(10, "Alert 1!", 8);
  alerts_hub_set_active(11, 184307746);

  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("Alerts", entry.group);
  TEST_ASSERT_EQUAL_STRING("alert-1", entry.id);
  TEST_ASSERT_EQUAL_STRING("Alert 1!", entry.text);
  TEST_ASSERT_EQUAL_INT(2, entry.level);
  TEST_ASSERT_TRUE(entry.active);
  TEST_ASSERT_EQUAL_UINT64(184307746u, entry.active_since);
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_active_count());

  alerts_hub_set_active(11, 0);
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_active_count());
}

static void test_an_unrelated_topic_is_not_taken(void) {
  TEST_ASSERT_FALSE(alerts_hub_announce(5, "/sys/cpu"));
  TEST_ASSERT_FALSE(alerts_hub_has_id(5));
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_count());
}

static void test_a_value_of_the_wrong_kind_for_the_topic_is_ignored(void) {
  alerts_hub_announce(10, "/Netcomm/Alerts/Alerts/2/alert-1/text");
  alerts_hub_announce(11, "/Netcomm/Alerts/Alerts/2/alert-1/active");
  alerts_hub_set_active(10, 99);       // an int for the text topic
  alerts_hub_set_text(11, "nope", 4);  // a string for the active topic
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_FALSE(entry.active);
  TEST_ASSERT_EQUAL_STRING("", entry.text);
  // A negative value is not an active-since time.
  alerts_hub_set_active(11, -5);
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_FALSE(entry.active);
}

static void test_values_for_ids_that_were_never_announced_are_ignored(void) {
  alerts_hub_set_active(77, 5);
  alerts_hub_set_text(77, "x", 1);
  TEST_ASSERT_FALSE(alerts_hub_has_id(77));
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_count());
}

static void test_unannouncing_a_topic_removes_the_whole_alert(void) {
  alerts_hub_announce(10, "/Netcomm/Alerts/Alerts/2/alert-1/text");
  alerts_hub_announce(11, "/Netcomm/Alerts/Alerts/2/alert-1/active");
  alerts_hub_announce(12, "/Netcomm/Alerts/Alerts/1/alert-2/active");
  alerts_hub_set_active(11, 5);
  alerts_hub_set_active(12, 6);
  TEST_ASSERT_EQUAL_size_t(2, alerts_table_active_count());

  alerts_hub_unannounce(11);
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  TEST_ASSERT_FALSE(alerts_hub_has_id(10));  // its text topic went with it
  TEST_ASSERT_FALSE(alerts_hub_has_id(11));
  TEST_ASSERT_TRUE(alerts_hub_has_id(12));

  alerts_hub_unannounce(999);  // not an alert topic: nothing happens
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
}

// BEHAVIOR: ALERT-006
static void test_forgetting_a_slot_stops_its_topics_from_touching_whatever_the_slot_holds_next(
    void) {
  // The caller removes an entry itself (this board's own package alert) and the slot is reused by another
  // alert. The hub's later un-announce of the old topics must not delete the new alert.
  alerts_hub_announce(10, "/Netcomm/Alerts/Canary/2/mine/active");
  alerts_hub_announce(11, "/Netcomm/Alerts/Canary/2/mine/text");
  alerts_table_remove_at(0);
  alerts_hub_forget_slot(0);
  TEST_ASSERT_FALSE(alerts_hub_has_id(10));
  TEST_ASSERT_FALSE(alerts_hub_has_id(11));

  alerts_hub_announce(20, "/Netcomm/Alerts/Alerts/1/other/active");  // takes the freed slot 0
  alerts_hub_set_active(20, 7);
  alerts_hub_unannounce(10);  // the old topic: forgotten, so nothing happens
  alerts_hub_set_active(10, 5);
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_active_count());
  TEST_ASSERT_TRUE(alerts_hub_has_id(20));
}

static void test_a_new_subscription_reuses_the_same_entries_and_may_renumber_the_topics(void) {
  alerts_hub_announce(10, "/Netcomm/Alerts/Alerts/2/alert-1/active");
  alerts_hub_set_active(10, 7);

  // The hub connection dropped and came back: the topic ids are new, the table survived.
  alerts_hub_reset();
  TEST_ASSERT_FALSE(alerts_hub_has_id(10));
  TEST_ASSERT_EQUAL_size_t(1,
                           alerts_table_active_count());  // still shown until the snapshot is taken

  alerts_table_begin_snapshot();
  alerts_hub_announce(500, "/Netcomm/Alerts/Alerts/2/alert-1/active");
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());  // the same entry, not a second one
  alerts_hub_set_active(500, 9);
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_UINT64(9u, entry.active_since);
}

static void test_the_snapshot_drops_an_alert_the_hub_no_longer_has(void) {
  alerts_hub_announce(10, "/Netcomm/Alerts/Alerts/2/alert-1/active");
  alerts_hub_announce(11, "/Netcomm/Alerts/Alerts/2/alert-2/active");
  alerts_hub_set_active(10, 1);
  alerts_hub_set_active(11, 1);

  alerts_hub_reset();
  alerts_table_begin_snapshot();
  alerts_hub_announce(20, "/Netcomm/Alerts/Alerts/2/alert-1/active");  // alert-2 is gone
  alerts_hub_set_active(20, 1);
  alerts_table_end_snapshot();

  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("alert-1", entry.id);
}

static void test_an_interrupted_snapshot_that_never_ends_keeps_what_was_known(void) {
  alerts_hub_announce(10, "/Netcomm/Alerts/Alerts/2/alert-1/active");
  alerts_hub_set_active(10, 1);
  alerts_hub_reset();
  alerts_table_begin_snapshot();  // the connection drops before end_snapshot() is called
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_active_count());
}

static void test_a_full_table_drops_further_alerts_without_corrupting_the_rest(void) {
  char name[64];
  for (int i = 0; i < ALERTS_MAX_ENTRIES + 4; ++i) {
    snprintf(name, sizeof(name), "/Netcomm/Alerts/G/0/a%d/active", i);
    TEST_ASSERT_TRUE(alerts_hub_announce((uint32_t)(100 + i), name));
  }
  TEST_ASSERT_EQUAL_size_t(ALERTS_MAX_ENTRIES, alerts_table_count());
  alerts_hub_set_active(100, 3);
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_active_count());
  // A topic that was dropped when the table was full has no id to decode against.
  TEST_ASSERT_FALSE(alerts_hub_has_id((uint32_t)(100 + ALERTS_MAX_ENTRIES)));
}

static void test_a_long_alert_text_is_truncated_not_overrun(void) {
  // One real Phoenix alert's text is 101 characters; the table keeps ALERTS_STR_MAX - 1 of them.
  char text[102];
  memset(text, 'x', 101);
  text[101] = '\0';
  alerts_hub_announce(10, "/Netcomm/Alerts/Phoenix 6/1/Freq Configs/text");
  alerts_hub_set_text(10, text, 101);
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_size_t(ALERTS_STR_MAX - 1, strlen(entry.text));
  TEST_ASSERT_EQUAL_CHAR('x', entry.text[ALERTS_STR_MAX - 2]);
}

static void test_active_alerts_are_listed_most_severe_first(void) {
  alerts_hub_announce(1, "/Netcomm/Alerts/G/2/low/active");
  alerts_hub_announce(2, "/Netcomm/Alerts/G/0/high/active");
  alerts_hub_announce(3, "/Netcomm/Alerts/G/1/medium/active");
  alerts_hub_set_active(1, 1);
  alerts_hub_set_active(2, 1);
  alerts_hub_set_active(3, 1);
  alerts_entry_t shown[4];
  TEST_ASSERT_EQUAL_size_t(3, alerts_table_select_active(shown, 4));
  TEST_ASSERT_EQUAL_STRING("high", shown[0].id);
  TEST_ASSERT_EQUAL_STRING("medium", shown[1].id);
  TEST_ASSERT_EQUAL_STRING("low", shown[2].id);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_robots_and_vendors_alert_topics_parse);
  RUN_TEST(test_an_id_may_contain_slashes_and_the_prefix_slash_is_optional);
  RUN_TEST(test_names_that_are_not_alert_topics_do_not_parse);
  RUN_TEST(test_long_ids_and_groups_are_truncated_not_overrun);
  RUN_TEST(test_an_announced_alert_gets_its_text_and_state_from_its_two_topics);
  RUN_TEST(test_an_unrelated_topic_is_not_taken);
  RUN_TEST(test_a_value_of_the_wrong_kind_for_the_topic_is_ignored);
  RUN_TEST(test_values_for_ids_that_were_never_announced_are_ignored);
  RUN_TEST(test_unannouncing_a_topic_removes_the_whole_alert);
  RUN_TEST(test_forgetting_a_slot_stops_its_topics_from_touching_whatever_the_slot_holds_next);
  RUN_TEST(test_a_new_subscription_reuses_the_same_entries_and_may_renumber_the_topics);
  RUN_TEST(test_the_snapshot_drops_an_alert_the_hub_no_longer_has);
  RUN_TEST(test_an_interrupted_snapshot_that_never_ends_keeps_what_was_known);
  RUN_TEST(test_a_full_table_drops_further_alerts_without_corrupting_the_rest);
  RUN_TEST(test_a_long_alert_text_is_truncated_not_overrun);
  RUN_TEST(test_active_alerts_are_listed_most_severe_first);
  return UNITY_END();
}
