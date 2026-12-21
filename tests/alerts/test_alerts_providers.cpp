// The adapters between the alerts table and the two alerts widgets
// (src/alerts/alerts_providers.cpp): the widget-facing row/count contract.
// The widgets' own behavior is tests/widgets/'s; this pins what the page
// wiring hands them -- and test_lv_alerts_list.cpp pins what the widget does
// with it, so together they cover the seam the widgets can no longer see.

#include "alerts_providers.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "alerts_protocol.h"
#include "alerts_table.h"
#include "unity.h"

void setUp(void) {
  alerts_table_reset();
}
void tearDown(void) {}

static void declare(uint64_t index, const char *path, const char *text, bool active) {
  alerts_table_apply(ALERTS_MSG_PATH, index, (const uint8_t *)path, strlen(path));
  alerts_table_apply(ALERTS_MSG_TEXT, index, (const uint8_t *)text, strlen(text));
  const uint8_t on[8] = {0, 0, 0, 0, 0, 0, 0, 1};
  const uint8_t off[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  alerts_table_apply(ALERTS_MSG_ACTIVE, index, active ? on : off, 8);
}

// Active-only, most severe first -- the ordering rule stays single-sourced in
// alerts_table.c; the provider must neither reorder nor re-rank.
static void test_rows_active_only_and_most_severe_first(void) {
  declare(1, "Alerts/2/low", "low text", true);
  declare(2, "Alerts/0/high", "high text", true);
  declare(3, "Alerts/0/off", "never shown", false);
  declare(4, "Alerts/1/medium", "medium text", true);
  const uint8_t on[8] = {0, 0, 0, 0, 0, 0, 0, 1};
  alerts_table_apply(ALERTS_MSG_ACTIVE, 99, on, 8);  // ACTIVE, no PATH yet: level -1.

  LVAlertsListRow rows[8];
  TEST_ASSERT_EQUAL_size_t(4, alerts_provide_list_rows(rows, 8));
  TEST_ASSERT_EQUAL_STRING("high", rows[0].id);
  TEST_ASSERT_EQUAL_STRING("medium", rows[1].id);
  TEST_ASSERT_EQUAL_STRING("low", rows[2].id);
  TEST_ASSERT_EQUAL_STRING("", rows[3].id);  // The PATH-less entry.
  TEST_ASSERT_EQUAL_INT((int)LVAlertsListLevel::kHigh, (int)rows[0].level);
  TEST_ASSERT_EQUAL_INT((int)LVAlertsListLevel::kMedium, (int)rows[1].level);
  TEST_ASSERT_EQUAL_INT((int)LVAlertsListLevel::kLow, (int)rows[2].level);
  TEST_ASSERT_EQUAL_INT((int)LVAlertsListLevel::kUnknown, (int)rows[3].level);
  TEST_ASSERT_EQUAL_STRING("high text", rows[0].text);
  TEST_ASSERT_EQUAL_STRING("medium text", rows[1].text);
  TEST_ASSERT_EQUAL_STRING("low text", rows[2].text);
}

// The table keeps the path's level as an unvalidated int; only the three
// named values rank, anything else arrives as the widget's kUnknown.
static void test_unrecognized_levels_map_to_unknown(void) {
  declare(1, "Alerts/7/weird", "someday", true);
  declare(2, "Alerts/3/next", "too", true);

  LVAlertsListRow rows[4];
  TEST_ASSERT_EQUAL_size_t(2, alerts_provide_list_rows(rows, 4));
  TEST_ASSERT_EQUAL_INT((int)LVAlertsListLevel::kUnknown, (int)rows[0].level);
  TEST_ASSERT_EQUAL_INT((int)LVAlertsListLevel::kUnknown, (int)rows[1].level);
}

// A bigger buffer than active alerts is fine, a smaller one caps, keeping the
// most severe -- and a max past the table's own size can't overrun the
// provider's scratch (alerts_table_select_active_borrowed caps at the table).
static void test_max_caps_keeping_most_severe(void) {
  declare(1, "Alerts/2/low-a", "a", true);
  declare(2, "Alerts/2/low-b", "b", true);
  declare(3, "Alerts/0/high", "h", true);

  LVAlertsListRow rows[ALERTS_MAX_ENTRIES * 2];
  TEST_ASSERT_EQUAL_size_t(3, alerts_provide_list_rows(rows, ALERTS_MAX_ENTRIES * 2));
  TEST_ASSERT_EQUAL_STRING("high", rows[0].id);

  TEST_ASSERT_EQUAL_size_t(2, alerts_provide_list_rows(rows, 2));
  TEST_ASSERT_EQUAL_STRING("high", rows[0].id);
  TEST_ASSERT_EQUAL_INT((int)LVAlertsListLevel::kLow, (int)rows[1].level);
}

static void test_rows_empty_and_degenerate_arguments(void) {
  LVAlertsListRow rows[4];
  TEST_ASSERT_EQUAL_size_t(0, alerts_provide_list_rows(rows, 4));

  declare(1, "Alerts/0/x", "x", true);
  TEST_ASSERT_EQUAL_size_t(0, alerts_provide_list_rows(rows, 0));
  TEST_ASSERT_EQUAL_size_t(0, alerts_provide_list_rows(nullptr, 4));
}

// The Pre-Match page's count card: exactly what the badge must show.
static void test_active_count_follows_the_table(void) {
  TEST_ASSERT_EQUAL_size_t(0, alerts_provide_active_count());
  declare(1, "Alerts/0/on-a", "a", true);
  declare(2, "Alerts/1/off", "b", false);
  declare(3, "Alerts/2/on-b", "c", true);
  TEST_ASSERT_EQUAL_size_t(2, alerts_provide_active_count());

  declare(2, "Alerts/1/off", "b", true);  // Same index, now active.
  TEST_ASSERT_EQUAL_size_t(3, alerts_provide_active_count());

  alerts_table_reset();
  TEST_ASSERT_EQUAL_size_t(0, alerts_provide_active_count());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_rows_active_only_and_most_severe_first);
  RUN_TEST(test_unrecognized_levels_map_to_unknown);
  RUN_TEST(test_max_caps_keeping_most_severe);
  RUN_TEST(test_rows_empty_and_degenerate_arguments);
  RUN_TEST(test_active_count_follows_the_table);
  return UNITY_END();
}
