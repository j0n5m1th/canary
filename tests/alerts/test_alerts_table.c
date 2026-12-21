// BEHAVIOR: ALERT-002 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "alerts_table.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "alerts_protocol.h"
#include "unity.h"

void setUp(void) {
  alerts_table_reset();
}
void tearDown(void) {}

static void write_u64be(uint8_t *buf, uint64_t value) {
  for (int i = 7; i >= 0; --i) {
    buf[i] = (uint8_t)(value & 0xff);
    value >>= 8;
  }
}

static void apply_path(uint64_t index, const char *path) {
  alerts_table_apply(ALERTS_MSG_PATH, index, (const uint8_t *)path, strlen(path));
}

static void apply_text(uint64_t index, const char *text) {
  alerts_table_apply(ALERTS_MSG_TEXT, index, (const uint8_t *)text, strlen(text));
}

static void apply_active(uint64_t index, uint64_t value) {
  uint8_t payload[8];
  write_u64be(payload, value);
  alerts_table_apply(ALERTS_MSG_ACTIVE, index, payload, sizeof(payload));
}

static void test_starts_empty(void) {
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_count());
  alerts_entry_t entry;
  TEST_ASSERT_FALSE(alerts_table_get_at(0, &entry));
}

static void test_path_then_text_then_active_populates_one_entry(void) {
  apply_path(8, "Alerts/2/pigeon-alert");
  apply_text(8, "My Pigeon alert!");
  apply_active(8, 0x72fcc94bu);

  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("Alerts", entry.group);
  TEST_ASSERT_EQUAL_STRING("pigeon-alert", entry.id);
  TEST_ASSERT_EQUAL_INT(2, entry.level);
  TEST_ASSERT_EQUAL_STRING("My Pigeon alert!", entry.text);
  TEST_ASSERT_TRUE(entry.active);
  TEST_ASSERT_EQUAL_UINT64(0x72fcc94bu, entry.active_since);
}

static void test_active_value_zero_means_inactive(void) {
  apply_path(1, "Alerts/2/x");
  apply_active(1, 0);

  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_FALSE(entry.active);
  TEST_ASSERT_EQUAL_UINT64(0, entry.active_since);
}

static void test_messages_can_arrive_in_any_order(void) {
  // TEXT and ACTIVE before PATH -- defensive against out-of-order
  // delivery, even though every real capture sent PATH first.
  apply_active(3, 42);
  apply_text(3, "late text");
  apply_path(3, "Alerts/1/late-alert");

  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("Alerts", entry.group);
  TEST_ASSERT_EQUAL_STRING("late-alert", entry.id);
  TEST_ASSERT_EQUAL_INT(1, entry.level);
  TEST_ASSERT_EQUAL_STRING("late text", entry.text);
  TEST_ASSERT_TRUE(entry.active);
}

static void test_distinct_indices_get_distinct_entries(void) {
  apply_path(1, "Alerts/0/first");
  apply_path(2, "Alerts/1/second");

  TEST_ASSERT_EQUAL_size_t(2, alerts_table_count());
  alerts_entry_t a;
  alerts_entry_t b;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &a));
  TEST_ASSERT_TRUE(alerts_table_get_at(1, &b));
  TEST_ASSERT_EQUAL_STRING("first", a.id);
  TEST_ASSERT_EQUAL_STRING("second", b.id);
}

static void test_same_index_updates_the_same_entry_not_a_new_one(void) {
  apply_path(5, "Alerts/2/repeat");
  apply_active(5, 100);
  apply_active(5, 0);  // Toggled off -- same alert, same slot.

  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_FALSE(entry.active);
}

static void test_reset_clears_everything(void) {
  apply_path(1, "Alerts/0/a");
  apply_path(2, "Alerts/0/b");
  TEST_ASSERT_EQUAL_size_t(2, alerts_table_count());

  alerts_table_reset();

  TEST_ASSERT_EQUAL_size_t(0, alerts_table_count());
  alerts_entry_t entry;
  TEST_ASSERT_FALSE(alerts_table_get_at(0, &entry));
}

static void test_get_at_out_of_range_returns_false(void) {
  apply_path(1, "Alerts/0/only");
  alerts_entry_t entry;
  TEST_ASSERT_FALSE(alerts_table_get_at(1, &entry));
  TEST_ASSERT_FALSE(alerts_table_get_at(100, &entry));
}

static void test_table_full_silently_drops_further_alerts(void) {
  for (uint64_t i = 0; i < ALERTS_MAX_ENTRIES; ++i) {
    char path[32];
    snprintf(path, sizeof(path), "Alerts/0/n%llu", (unsigned long long)i);
    apply_path(i, path);
  }
  TEST_ASSERT_EQUAL_size_t(ALERTS_MAX_ENTRIES, alerts_table_count());

  // One more, past capacity -- must not crash, and must not grow the
  // reported count past the table's fixed size.
  apply_path(ALERTS_MAX_ENTRIES, "Alerts/0/overflow");
  TEST_ASSERT_EQUAL_size_t(ALERTS_MAX_ENTRIES, alerts_table_count());
}

static void test_active_message_with_short_payload_is_ignored(void) {
  apply_path(1, "Alerts/0/short-active");
  apply_active(1, 55);

  // A malformed (too-short) ACTIVE payload must be ignored rather than
  // read past its end or corrupt the entry's existing active state.
  alerts_table_apply(ALERTS_MSG_ACTIVE, 1, (const uint8_t *)"\x01\x02\x03", 3);

  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_TRUE(entry.active);
  TEST_ASSERT_EQUAL_UINT64(55, entry.active_since);
}

static void test_unrelated_message_type_is_ignored(void) {
  apply_path(1, "Alerts/0/x");
  // A console/log-line type (0x0c) applied against the same index --
  // alerts_table.c only understands PATH/TEXT/ACTIVE; anything else must
  // be a no-op, not corrupt or clear the existing entry.
  alerts_table_apply(0x0c, 1, (const uint8_t *)"ignored", 7);

  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("x", entry.id);
}

// Each connection delivers a complete snapshot, so an entry the newest
// snapshot never mentioned is gone on the robot and must not linger here
// as permanently-active.
static void test_end_snapshot_evicts_entries_the_snapshot_did_not_mention(void) {
  alerts_table_reset();

  alerts_table_begin_snapshot();
  alerts_table_apply(ALERTS_MSG_PATH, 1, (const uint8_t *)"Alerts/0/gone", 13);
  alerts_table_apply(ALERTS_MSG_PATH, 2, (const uint8_t *)"Alerts/0/stays", 14);
  alerts_table_end_snapshot();
  TEST_ASSERT_EQUAL_size_t(2, alerts_table_count());

  // Second snapshot mentions only index 2.
  alerts_table_begin_snapshot();
  alerts_table_apply(ALERTS_MSG_PATH, 2, (const uint8_t *)"Alerts/0/stays", 14);
  alerts_table_end_snapshot();

  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("stays", entry.id);
}

// The display must not blank while a new snapshot is arriving, so
// begin_snapshot() alone keeps everything -- eviction happens only at
// end_snapshot().
static void test_begin_snapshot_keeps_previous_entries_visible(void) {
  alerts_table_reset();
  alerts_table_begin_snapshot();
  alerts_table_apply(ALERTS_MSG_PATH, 1, (const uint8_t *)"Alerts/0/a", 10);
  alerts_table_end_snapshot();

  alerts_table_begin_snapshot();
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("a", entry.id);
}

// A snapshot that only re-sends an alert's ACTIVE state (no PATH) still
// counts as mentioning it -- otherwise a steady-state alert would be
// evicted the moment its declaration stopped being repeated.
static void test_active_only_message_keeps_an_entry_alive(void) {
  alerts_table_reset();
  const uint8_t active[8] = {0, 0, 0, 0, 0, 0, 0, 1};

  alerts_table_begin_snapshot();
  alerts_table_apply(ALERTS_MSG_PATH, 5, (const uint8_t *)"Alerts/1/keepme", 15);
  alerts_table_end_snapshot();

  alerts_table_begin_snapshot();
  alerts_table_apply(ALERTS_MSG_ACTIVE, 5, active, sizeof(active));
  alerts_table_end_snapshot();

  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("keepme", entry.id);  // PATH survived from the earlier snapshot.
  TEST_ASSERT_TRUE(entry.active);
}

// An interrupted connection never calls end_snapshot(), and must leave the
// previous snapshot intact rather than dropping live alerts.
static void test_abandoned_snapshot_does_not_evict(void) {
  alerts_table_reset();
  alerts_table_begin_snapshot();
  alerts_table_apply(ALERTS_MSG_PATH, 1, (const uint8_t *)"Alerts/0/a", 10);
  alerts_table_end_snapshot();

  alerts_table_begin_snapshot();  // Connection drops here; no end_snapshot().
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
}

// ---------------------------------------------------------------------
// Display selection (what the Alerts page actually shows)
// ---------------------------------------------------------------------

static void declare(uint64_t index, const char *path, bool active) {
  alerts_table_apply(ALERTS_MSG_PATH, index, (const uint8_t *)path, strlen(path));
  const uint8_t on[8] = {0, 0, 0, 0, 0, 0, 0, 1};
  const uint8_t off[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  alerts_table_apply(ALERTS_MSG_ACTIVE, index, active ? on : off, 8);
}

// Inactive alerts must not reach the page at all -- on a real robot most
// of the table is inactive vendor alerts, so this is the common case.
static void test_select_active_skips_inactive(void) {
  alerts_table_reset();
  declare(1, "Alerts/0/on", true);
  declare(2, "Alerts/0/off", false);

  alerts_entry_t shown[8];
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_select_active(shown, 8));
  TEST_ASSERT_EQUAL_STRING("on", shown[0].id);
}

// BEHAVIOR: PAGE-042
static void test_active_count_counts_only_active_entries(void) {
  alerts_table_reset();
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_active_count());
  declare(1, "Alerts/0/on-a", true);
  declare(2, "Alerts/1/off", false);
  declare(3, "Alerts/2/on-b", true);
  TEST_ASSERT_EQUAL_size_t(2, alerts_table_active_count());
  // An ACTIVE message with no PATH yet is still an alert.
  const uint8_t on[8] = {0, 0, 0, 0, 0, 0, 0, 1};
  alerts_table_apply(ALERTS_MSG_ACTIVE, 99, on, 8);
  TEST_ASSERT_EQUAL_size_t(3, alerts_table_active_count());
  alerts_table_reset();
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_active_count());
}

// Most severe first, regardless of the order they arrived in.
static void test_select_active_orders_by_severity(void) {
  alerts_table_reset();
  declare(1, "Alerts/2/low", true);
  declare(2, "Alerts/0/high", true);
  declare(3, "Alerts/1/medium", true);

  alerts_entry_t shown[8];
  TEST_ASSERT_EQUAL_size_t(3, alerts_table_select_active(shown, 8));
  TEST_ASSERT_EQUAL_STRING("high", shown[0].id);
  TEST_ASSERT_EQUAL_STRING("medium", shown[1].id);
  TEST_ASSERT_EQUAL_STRING("low", shown[2].id);
}

// An entry whose PATH hasn't arrived has level -1. It is still an active
// alert, so it shows -- just after everything that can be ranked.
static void test_select_active_puts_unknown_level_last(void) {
  alerts_table_reset();
  const uint8_t on[8] = {0, 0, 0, 0, 0, 0, 0, 1};
  alerts_table_apply(ALERTS_MSG_ACTIVE, 99, on, 8);  // ACTIVE with no PATH yet.
  declare(1, "Alerts/2/low", true);

  alerts_entry_t shown[8];
  TEST_ASSERT_EQUAL_size_t(2, alerts_table_select_active(shown, 8));
  TEST_ASSERT_EQUAL_STRING("low", shown[0].id);
  TEST_ASSERT_EQUAL_INT(-1, shown[1].level);
}

// More active alerts than rows: the cap must hold, and must keep the most
// severe rather than whichever happened to be stored first.
static void test_select_active_caps_at_max_keeping_most_severe(void) {
  alerts_table_reset();
  declare(1, "Alerts/2/low-a", true);
  declare(2, "Alerts/2/low-b", true);
  declare(3, "Alerts/0/high", true);

  alerts_entry_t shown[2];
  TEST_ASSERT_EQUAL_size_t(2, alerts_table_select_active(shown, 2));
  TEST_ASSERT_EQUAL_STRING("high", shown[0].id);
  TEST_ASSERT_EQUAL_INT(2, shown[1].level);
}

static void test_select_active_handles_empty_and_zero_max(void) {
  alerts_table_reset();
  alerts_entry_t shown[4];
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_select_active(shown, 4));

  declare(1, "Alerts/0/x", true);
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_select_active(shown, 0));
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_select_active(NULL, 4));
}

// The borrowing selector is what the Alerts page provider walks; it must
// agree with the copying one entry for entry -- same set, same order.
static void test_select_active_borrowed_matches_copy(void) {
  alerts_table_reset();
  declare(1, "Alerts/2/low", true);
  declare(2, "Alerts/0/high", true);
  declare(3, "Alerts/0/off", false);
  declare(4, "Alerts/1/medium", true);
  const uint8_t on[8] = {0, 0, 0, 0, 0, 0, 0, 1};
  alerts_table_apply(ALERTS_MSG_ACTIVE, 99, on, 8);  // ACTIVE, no PATH yet.

  alerts_entry_t copy[8];
  const alerts_entry_t *borrowed[8];
  size_t n_copy = alerts_table_select_active(copy, 8);
  size_t n_borrowed = alerts_table_select_active_borrowed(borrowed, 8);
  TEST_ASSERT_EQUAL_size_t(n_copy, n_borrowed);
  TEST_ASSERT_EQUAL_size_t(4, n_borrowed);  // The inactive one is in neither.

  for (size_t i = 0; i < n_borrowed; ++i) {
    TEST_ASSERT_NOT_NULL(borrowed[i]);
    TEST_ASSERT_EQUAL_STRING(copy[i].id, borrowed[i]->id);
    TEST_ASSERT_EQUAL_STRING(copy[i].group, borrowed[i]->group);
    TEST_ASSERT_EQUAL_STRING(copy[i].text, borrowed[i]->text);
    TEST_ASSERT_EQUAL_INT(copy[i].level, borrowed[i]->level);
    TEST_ASSERT_EQUAL_INT(copy[i].active, borrowed[i]->active);
    TEST_ASSERT_EQUAL_UINT64(copy[i].active_since, borrowed[i]->active_since);
    // Distinct slots, never a scratch buffer shared between rows.
    for (size_t j = 0; j < i; ++j) {
      TEST_ASSERT_TRUE(borrowed[i] != borrowed[j]);
    }
  }
}

static void test_select_active_borrowed_caps_and_handles_edges(void) {
  alerts_table_reset();
  const alerts_entry_t *borrowed[4];
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_select_active_borrowed(borrowed, 4));
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_select_active_borrowed(borrowed, 0));
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_select_active_borrowed(NULL, 4));

  declare(1, "Alerts/2/low-a", true);
  declare(2, "Alerts/2/low-b", true);
  declare(3, "Alerts/0/high", true);

  TEST_ASSERT_EQUAL_size_t(2, alerts_table_select_active_borrowed(borrowed, 2));
  TEST_ASSERT_EQUAL_STRING("high", borrowed[0]->id);
  TEST_ASSERT_EQUAL_INT(2, borrowed[1]->level);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_select_active_skips_inactive);
  RUN_TEST(test_select_active_orders_by_severity);
  RUN_TEST(test_select_active_puts_unknown_level_last);
  RUN_TEST(test_select_active_caps_at_max_keeping_most_severe);
  RUN_TEST(test_select_active_handles_empty_and_zero_max);
  RUN_TEST(test_select_active_borrowed_matches_copy);
  RUN_TEST(test_select_active_borrowed_caps_and_handles_edges);
  RUN_TEST(test_end_snapshot_evicts_entries_the_snapshot_did_not_mention);
  RUN_TEST(test_begin_snapshot_keeps_previous_entries_visible);
  RUN_TEST(test_active_only_message_keeps_an_entry_alive);
  RUN_TEST(test_abandoned_snapshot_does_not_evict);
  RUN_TEST(test_starts_empty);
  RUN_TEST(test_path_then_text_then_active_populates_one_entry);
  RUN_TEST(test_active_value_zero_means_inactive);
  RUN_TEST(test_messages_can_arrive_in_any_order);
  RUN_TEST(test_distinct_indices_get_distinct_entries);
  RUN_TEST(test_same_index_updates_the_same_entry_not_a_new_one);
  RUN_TEST(test_reset_clears_everything);
  RUN_TEST(test_active_count_counts_only_active_entries);
  RUN_TEST(test_get_at_out_of_range_returns_false);
  RUN_TEST(test_table_full_silently_drops_further_alerts);
  RUN_TEST(test_active_message_with_short_payload_is_ignored);
  RUN_TEST(test_unrelated_message_type_is_ignored);
  return UNITY_END();
}
