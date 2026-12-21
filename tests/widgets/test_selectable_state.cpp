#include "selectable_state.h"

#include <cstdio>
#include <initializer_list>
#include <cstring>
#include <string>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void load(SelectableState &s, std::initializer_list<const char *> options) {
  s.begin_options();
  for (const char *o : options) {
    s.add_option(o);
  }
  s.end_options();
}

static SelectableState live(std::initializer_list<const char *> options = {"Left", "Center",
                                                                           "Right"}) {
  SelectableState s;
  s.on_link(true, true, true);
  load(s, options);
  return s;
}

// ---------------------------------------------------------------------------
// The option list model: 16 x 31 limits
// ---------------------------------------------------------------------------

// BEHAVIOR: PAGE-026
static void test_options_keep_the_robot_order_without_sorting(void) {
  SelectableOptions o;
  TEST_ASSERT_TRUE(o.add("Zebra"));
  TEST_ASSERT_TRUE(o.add("Apple"));
  TEST_ASSERT_TRUE(o.add("Mango"));
  TEST_ASSERT_EQUAL_UINT32(3, o.count());
  TEST_ASSERT_EQUAL_STRING("Zebra", o.at(0));
  TEST_ASSERT_EQUAL_STRING("Apple", o.at(1));
  TEST_ASSERT_EQUAL_STRING("Mango", o.at(2));
  TEST_ASSERT_NULL(o.at(3));
  TEST_ASSERT_FALSE(o.truncated());
}

// BEHAVIOR: PAGE-026
static void test_at_most_16_options_are_kept_and_the_rest_ignored(void) {
  SelectableOptions o;
  for (int i = 0; i < 16; ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "opt%d", i);
    TEST_ASSERT_TRUE(o.add(name));
  }
  TEST_ASSERT_FALSE(o.truncated());
  TEST_ASSERT_FALSE(o.add("opt16"));
  TEST_ASSERT_TRUE(o.truncated());
  TEST_ASSERT_EQUAL_UINT32(16, o.count());
  TEST_ASSERT_EQUAL_STRING("opt15", o.at(15));
  TEST_ASSERT_NULL(o.at(16));
}

// BEHAVIOR: PAGE-026
static void test_an_option_of_31_bytes_fits_and_32_is_skipped_never_shortened(void) {
  const std::string exact(31, 'a');
  const std::string over(32, 'b');
  SelectableOptions o;
  TEST_ASSERT_TRUE(o.add(exact.c_str()));
  TEST_ASSERT_FALSE(o.add(over.c_str()));
  TEST_ASSERT_TRUE(o.truncated());
  TEST_ASSERT_EQUAL_UINT32(1, o.count());
  TEST_ASSERT_EQUAL_STRING(exact.c_str(), o.at(0));
  // No shortened copy of the long one can be matched or selected.
  TEST_ASSERT_EQUAL_INT(-1, o.index_of(std::string(31, 'b').c_str()));
  TEST_ASSERT_EQUAL_INT(-1, o.index_of(over.c_str()));
}

// BEHAVIOR: PAGE-026
static void test_a_null_option_is_rejected_and_an_empty_one_allowed(void) {
  SelectableOptions o;
  TEST_ASSERT_FALSE(o.add(nullptr));
  TEST_ASSERT_TRUE(o.truncated());
  o.clear();
  TEST_ASSERT_FALSE(o.truncated());
  TEST_ASSERT_TRUE(o.add(""));
  TEST_ASSERT_EQUAL_UINT32(1, o.count());
}

// BEHAVIOR: PAGE-026
static void test_a_refused_option_marks_the_state_s_list_truncated_until_the_next_list(void) {
  SelectableState s;
  s.begin_options();
  s.add_option("a");
  s.add_option(std::string(40, 'x').c_str());
  s.end_options();
  TEST_ASSERT_TRUE(s.options().truncated());
  TEST_ASSERT_EQUAL_UINT32(1, s.options().count());
  load(s, {"a", "b"});
  TEST_ASSERT_FALSE(s.options().truncated());
}

static void test_index_of_is_exact_and_case_sensitive(void) {
  SelectableOptions o;
  o.add("Left");
  o.add("left");
  TEST_ASSERT_EQUAL_INT(0, o.index_of("Left"));
  TEST_ASSERT_EQUAL_INT(1, o.index_of("left"));
  TEST_ASSERT_EQUAL_INT(-1, o.index_of("LEFT"));
  TEST_ASSERT_EQUAL_INT(-1, o.index_of("Lef"));
  TEST_ASSERT_EQUAL_INT(-1, o.index_of(nullptr));
}

static void test_equals_compares_content_and_the_truncated_flag(void) {
  SelectableOptions a, b;
  a.add("x");
  b.add("x");
  TEST_ASSERT_TRUE(a.equals(b));
  b.add("y");
  TEST_ASSERT_FALSE(a.equals(b));
  a.add("z");
  TEST_ASSERT_FALSE(a.equals(b));
  SelectableOptions c, d;
  c.add("x");
  d.add("x");
  d.add(std::string(40, 'y').c_str());  // refused: d is flagged truncated, c is not
  TEST_ASSERT_FALSE(c.equals(d));
}

// ---------------------------------------------------------------------------
// The card state machine
// ---------------------------------------------------------------------------

// BEHAVIOR: PAGE-025
static void test_card_without_options_is_no_data_and_not_tappable(void) {
  SelectableState s;
  s.on_link(true, true, true);
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kNoData, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("--", c.text);
  TEST_ASSERT_FALSE(c.tappable);
  TEST_ASSERT_FALSE(s.can_open());
}

// BEHAVIOR: PAGE-025
static void test_an_empty_option_list_says_no_options_and_is_not_tappable(void) {
  SelectableState s;
  s.on_link(true, true, true);
  load(s, {});
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kEmptyOptions, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("no options", c.text);
  TEST_ASSERT_FALSE(c.tappable);
  TEST_ASSERT_FALSE(s.can_open());
}

// BEHAVIOR: PAGE-025
static void test_options_with_no_value_and_no_default_show_dashes_but_are_tappable(void) {
  SelectableState s = live();
  s.on_value("");
  s.on_default("");
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kNoSelection, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("--", c.text);
  TEST_ASSERT_TRUE(c.tappable);
  TEST_ASSERT_FALSE(c.default_marker);
  TEST_ASSERT_TRUE(s.can_open());
  TEST_ASSERT_EQUAL_INT(-1, s.highlight_index());
}

// BEHAVIOR: PAGE-025
static void test_the_robots_default_shows_with_a_marker_when_nothing_is_chosen(void) {
  SelectableState s = live();
  s.on_value("");
  s.on_default("Center");
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kDefault, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Center", c.text);
  TEST_ASSERT_TRUE(c.default_marker);
  TEST_ASSERT_TRUE(c.tappable);
  TEST_ASSERT_EQUAL_INT(1, s.highlight_index());
  TEST_ASSERT_EQUAL_INT(1, s.default_index());
}

// BEHAVIOR: PAGE-025
static void test_a_value_in_options_is_confirmed_and_wins_over_the_default(void) {
  SelectableState s = live();
  s.on_default("Center");
  s.on_value("Right");
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Right", c.text);
  TEST_ASSERT_FALSE(c.default_marker);
  TEST_ASSERT_EQUAL_INT(2, s.highlight_index());
  TEST_ASSERT_EQUAL_INT(1, s.default_index());
}

// BEHAVIOR: PAGE-025
static void test_a_value_not_in_options_is_shown_as_is_and_the_default_is_not_used(void) {
  SelectableState s = live();
  s.on_default("Center");
  s.on_value("Somewhere Else");
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kNotInOptions, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Somewhere Else", c.text);
  TEST_ASSERT_TRUE(c.tappable);
  // The default is still the picker's highlight fallback: nothing in the
  // options equals the value, so only the default row can be marked.
  TEST_ASSERT_EQUAL_INT(1, s.highlight_index());
}

// BEHAVIOR: PAGE-025
static void test_a_default_that_is_not_an_option_is_shown_without_a_row(void) {
  SelectableState s = live();
  s.on_default("Ghost");
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kDefault, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Ghost", c.text);
  TEST_ASSERT_EQUAL_INT(-1, s.default_index());
  TEST_ASSERT_EQUAL_INT(-1, s.highlight_index());
}

// BEHAVIOR: PAGE-025
static void test_a_very_long_value_is_cut_for_display_and_never_matches_an_option(void) {
  SelectableState s = live();
  const std::string huge(120, 'x');
  s.on_value(huge.c_str());
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kNotInOptions, (int)c.state);
  TEST_ASSERT_EQUAL_UINT32(SelectableLimits::kTextBufBytes - 1, std::strlen(c.text));
}

// BEHAVIOR: PAGE-025
static void test_disconnected_dims_and_keeps_the_last_value_readable(void) {
  SelectableState s = live();
  s.on_value("Right");
  s.on_link(false, true, true);
  SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kDisconnected, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Right", c.text);
  TEST_ASSERT_TRUE(c.dimmed);
  TEST_ASSERT_FALSE(c.tappable);
  TEST_ASSERT_FALSE(s.can_open());

  // Nothing known: dashes.
  SelectableState empty;
  empty.on_link(false, false, false);
  c = empty.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kDisconnected, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("--", c.text);

  // A default is shown (without its marker) when no value is known.
  SelectableState d = live();
  d.on_default("Center");
  d.on_link(false, true, true);
  c = d.card();
  TEST_ASSERT_EQUAL_STRING("Center", c.text);
  TEST_ASSERT_FALSE(c.default_marker);
}

// BEHAVIOR: PAGE-025
static void test_connected_but_clock_not_synced_or_no_publisher_dims_and_blocks_taps(void) {
  SelectableState s = live();
  s.on_value("Left");
  s.on_link(true, false, true);
  SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)c.state);
  TEST_ASSERT_TRUE(c.dimmed);
  TEST_ASSERT_FALSE(c.tappable);
  TEST_ASSERT_FALSE(s.tap_allowed());
  TEST_ASSERT_NULL(s.select_text(0));

  s.on_link(true, true, false);
  c = s.card();
  TEST_ASSERT_TRUE(c.dimmed);
  TEST_ASSERT_FALSE(c.tappable);
  TEST_ASSERT_NULL(s.select_text(0));

  s.on_link(true, true, true);
  c = s.card();
  TEST_ASSERT_FALSE(c.dimmed);
  TEST_ASSERT_TRUE(c.tappable);
  TEST_ASSERT_EQUAL_STRING("Left", s.select_text(0));
}

// BEHAVIOR: PAGE-025
static void test_the_tap_guard_needs_all_three_conditions(void) {
  for (int bits = 0; bits < 8; ++bits) {
    SelectableState s;
    s.on_link((bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0);
    load(s, {"a"});
    TEST_ASSERT_EQUAL(bits == 7, s.tap_allowed());
    TEST_ASSERT_EQUAL(bits == 7, s.can_open());
  }
}

// ---------------------------------------------------------------------------
// What a row tap publishes, and unconfirmed -> confirmed
// ---------------------------------------------------------------------------

// BEHAVIOR: PAGE-025
static void test_a_row_tap_publishes_the_exact_original_string(void) {
  const std::string longest(31, 'q');
  SelectableState s = live({"Plain", "with space", "UPPER", "Café", longest.c_str()});
  TEST_ASSERT_EQUAL_STRING("Plain", s.select_text(0));
  TEST_ASSERT_EQUAL_STRING("with space", s.select_text(1));
  TEST_ASSERT_EQUAL_STRING("Café", s.select_text(3));
  TEST_ASSERT_EQUAL_STRING(longest.c_str(), s.select_text(4));
  TEST_ASSERT_NULL(s.select_text(5));
  TEST_ASSERT_NULL(s.select_text(99));
}

// BEHAVIOR: PAGE-025
static void test_after_sending_the_card_is_unconfirmed_until_the_robot_replies(void) {
  SelectableState s = live();
  s.on_value("Left");
  s.on_sent(2);
  SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kUnconfirmed, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Right", c.text);
  TEST_ASSERT_TRUE(s.unconfirmed());
  TEST_ASSERT_EQUAL_INT(2, s.highlight_index());  // the picker shows what we sent

  // The robot confirms: value == what we sent -> confirmed, same text.
  s.on_value("Right");
  c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Right", c.text);
  TEST_ASSERT_FALSE(s.unconfirmed());
}

// BEHAVIOR: PAGE-025
static void test_a_different_robot_value_always_wins_over_the_unconfirmed_choice(void) {
  SelectableState s = live();
  s.on_value("Left");
  s.on_sent(2);
  s.on_value("Center");  // someone else chose, or the robot overrode it
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Center", c.text);
  TEST_ASSERT_FALSE(s.unconfirmed());
}

// BEHAVIOR: PAGE-025
static void test_any_value_delivery_clears_unconfirmed_even_an_equal_old_value(void) {
  SelectableState s = live();
  s.on_value("Left");
  s.on_sent(2);
  s.on_value("Left");  // the robot republished its current value (generation moved)
  TEST_ASSERT_FALSE(s.unconfirmed());
  TEST_ASSERT_EQUAL_STRING("Left", s.card().text);
}

// BEHAVIOR: PAGE-025
static void test_sending_the_value_already_selected_stays_confirmed(void) {
  SelectableState s = live();
  s.on_value("Center");
  s.on_sent(1);  // no echo will ever come for this one
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)c.state);
  TEST_ASSERT_FALSE(s.unconfirmed());
}

// BEHAVIOR: PAGE-025
static void test_sending_the_default_while_no_value_is_set_is_unconfirmed(void) {
  // A robot whose value is '' does echo a write of its default.
  SelectableState s = live();
  s.on_default("Center");
  s.on_value("");
  s.on_sent(1);
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kUnconfirmed, (int)s.card().state);
}

// BEHAVIOR: PAGE-025
static void test_a_robot_restart_clears_the_value_back_to_the_default(void) {
  SelectableState s = live();
  s.on_default("Center");
  s.on_value("Right");
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)s.card().state);
  s.on_value("");  // robot restarted: selected/value back to ''
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kDefault, (int)s.card().state);
  TEST_ASSERT_EQUAL_STRING("Center", s.card().text);
  s.clear_value();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kDefault, (int)s.card().state);
}

// BEHAVIOR: PAGE-025
static void test_there_is_no_timeout_the_unconfirmed_state_persists(void) {
  // The state object has no clock: nothing but a robot value, a disconnect or
  // a new option list can end it (product decision 4).
  SelectableState s = live();
  s.on_sent(0);
  for (int i = 0; i < 1000; ++i) {
    TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kUnconfirmed, (int)s.card().state);
  }
}

// BEHAVIOR: PAGE-025
static void test_disconnecting_forgets_an_unconfirmed_choice(void) {
  SelectableState s = live();
  s.on_value("Left");
  s.on_sent(2);
  s.on_link(false, true, true);
  s.on_link(true, true, true);
  const SelectableCard c = s.card();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)c.state);
  TEST_ASSERT_EQUAL_STRING("Left", c.text);
}

// BEHAVIOR: PAGE-025
static void test_a_new_option_list_without_the_unconfirmed_choice_forgets_it(void) {
  SelectableState s = live();
  s.on_sent(2);  // "Right"
  load(s, {"Left", "Center", "Right", "Extra"});
  TEST_ASSERT_TRUE(s.unconfirmed());  // still on offer: kept
  load(s, {"Left", "Center"});
  TEST_ASSERT_FALSE(s.unconfirmed());
}

// BEHAVIOR: PAGE-025
static void test_options_that_become_unknown_or_empty_reset_the_card(void) {
  SelectableState s = live();
  s.on_value("Left");
  s.invalidate_options();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kNoData, (int)s.card().state);
  load(s, {});
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kEmptyOptions, (int)s.card().state);
  load(s, {"Left", "Right"});
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)s.card().state);
}

static void test_on_sent_with_a_bad_index_changes_nothing(void) {
  SelectableState s = live();
  s.on_sent(7);
  TEST_ASSERT_FALSE(s.unconfirmed());
}

// BEHAVIOR: PAGE-026
static void test_16_options_of_31_bytes_round_trip_through_the_state(void) {
  SelectableState s;
  s.on_link(true, true, true);
  s.begin_options();
  std::string names[16];
  for (int i = 0; i < 16; ++i) {
    names[i] = std::string(30, char('a' + i)) + char('0' + (i % 10));
    TEST_ASSERT_EQUAL_UINT32(31, names[i].size());
    TEST_ASSERT_TRUE(s.add_option(names[i].c_str()));
  }
  s.end_options();
  for (int i = 0; i < 16; ++i) {
    TEST_ASSERT_EQUAL_STRING(names[i].c_str(), s.select_text((size_t)i));
  }
  s.on_value(names[15].c_str());
  TEST_ASSERT_EQUAL_INT(15, s.highlight_index());
}

// ---------------------------------------------------------------------------
// The picker lifecycle
// ---------------------------------------------------------------------------

// BEHAVIOR: PAGE-027
static void test_the_picker_opens_only_when_allowed_and_only_once(void) {
  SelectablePicker p;
  TEST_ASSERT_FALSE(p.request_open(100, false));
  TEST_ASSERT_FALSE(p.is_open());
  TEST_ASSERT_TRUE(p.request_open(100, true));
  TEST_ASSERT_TRUE(p.is_open());
  TEST_ASSERT_FALSE(p.request_open(150, true));  // second tap of a double tap: no restart
}

// BEHAVIOR: PAGE-027
static void test_row_taps_are_ignored_during_the_300_ms_settle_guard(void) {
  SelectablePicker p;
  p.request_open(1000, true);
  TEST_ASSERT_FALSE(p.row_tap_allowed(1000));
  TEST_ASSERT_FALSE(p.row_tap_allowed(1299));
  TEST_ASSERT_TRUE(p.row_tap_allowed(1300));
  TEST_ASSERT_FALSE(p.begin_select(1100));  // a double tap's second tap
  TEST_ASSERT_TRUE(p.is_open());
  TEST_ASSERT_FALSE(p.flashing());
  TEST_ASSERT_TRUE(p.begin_select(1300));
}

// BEHAVIOR: PAGE-027
static void test_a_chosen_row_flashes_120_ms_then_closes_with_selected(void) {
  SelectablePicker p;
  p.request_open(0, true);
  TEST_ASSERT_TRUE(p.begin_select(500));
  TEST_ASSERT_TRUE(p.flashing());
  TEST_ASSERT_FALSE(p.row_tap_allowed(510));  // no second pick while flashing
  TEST_ASSERT_FALSE(p.begin_select(510));
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kNone, (int)p.tick(619, true, 3));
  TEST_ASSERT_TRUE(p.is_open());
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kSelected, (int)p.tick(620, true, 3));
  TEST_ASSERT_FALSE(p.is_open());
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kNone, (int)p.tick(700, true, 3));
}

// BEHAVIOR: PAGE-027
static void test_the_picker_auto_closes_after_30_seconds_without_touch(void) {
  TEST_ASSERT_EQUAL_UINT32(30000, SelectableLimits::kIdleCloseMs);
  SelectablePicker p;
  p.request_open(1000, true);
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kNone, (int)p.tick(30999, true, 3));
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kIdle, (int)p.tick(31000, true, 3));
  TEST_ASSERT_FALSE(p.is_open());
}

// BEHAVIOR: PAGE-027
static void test_a_touch_restarts_the_idle_timer(void) {
  SelectablePicker p;
  p.request_open(0, true);
  p.touch(25000);  // e.g. a drag in the list
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kNone, (int)p.tick(54999, true, 3));
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kIdle, (int)p.tick(55000, true, 3));
}

// BEHAVIOR: PAGE-027
static void test_a_touch_on_a_closed_picker_does_nothing(void) {
  SelectablePicker p;
  p.touch(5);
  TEST_ASSERT_TRUE(p.request_open(100000, true));
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kNone, (int)p.tick(100001, true, 3));
}

// BEHAVIOR: PAGE-027
static void test_losing_the_connection_or_the_options_closes_it(void) {
  SelectablePicker p;
  p.request_open(0, true);
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kDisconnected, (int)p.tick(10, false, 3));
  TEST_ASSERT_FALSE(p.is_open());

  p.request_open(20, true);
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kNoOptions, (int)p.tick(30, true, 0));
  TEST_ASSERT_FALSE(p.is_open());

  // Disconnected wins when both hold.
  p.request_open(40, true);
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kDisconnected, (int)p.tick(50, false, 0));
}

// BEHAVIOR: PAGE-027
static void test_close_is_idempotent_and_clears_a_flash(void) {
  SelectablePicker p;
  p.request_open(0, true);
  p.begin_select(400);
  p.close();
  p.close();
  TEST_ASSERT_FALSE(p.is_open());
  TEST_ASSERT_FALSE(p.flashing());
  TEST_ASSERT_TRUE(p.request_open(500, true));  // re-open starts clean
  TEST_ASSERT_FALSE(p.flashing());
  TEST_ASSERT_FALSE(p.row_tap_allowed(600));  // settle runs again
}

// BEHAVIOR: PAGE-027
static void test_every_timer_survives_the_millisecond_counter_wrapping(void) {
  const uint32_t t0 = 0xFFFFFF00u;  // 256 ms before the wrap
  SelectablePicker p;
  p.request_open(t0, true);
  TEST_ASSERT_FALSE(p.row_tap_allowed(t0 + 299));  // wrapped to small values
  TEST_ASSERT_TRUE(p.row_tap_allowed(t0 + 300));
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kNone, (int)p.tick(t0 + 29999, true, 3));
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kIdle, (int)p.tick(t0 + 30000, true, 3));

  p.request_open(t0, true);
  TEST_ASSERT_TRUE(p.begin_select(t0 + 300));
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kNone, (int)p.tick(t0 + 419, true, 3));
  TEST_ASSERT_EQUAL_INT((int)SelectableCloseReason::kSelected, (int)p.tick(t0 + 420, true, 3));
}

// ---------------------------------------------------------------------------
// Navigation is suppressed while the picker is open
// ---------------------------------------------------------------------------

// BEHAVIOR: PAGE-028
static void test_navigation_is_suppressed_while_open_and_briefly_after_closing(void) {
  SelectableNavigationGate g;
  TEST_ASSERT_FALSE(g.navigation_suppressed(0));
  g.update(false, 10);
  TEST_ASSERT_FALSE(g.navigation_suppressed(10));

  g.update(true, 1000);
  TEST_ASSERT_TRUE(g.navigation_suppressed(1000));
  TEST_ASSERT_TRUE(g.navigation_suppressed(500000));  // as long as it is open

  g.update(false, 2000);  // closed
  TEST_ASSERT_TRUE(g.navigation_suppressed(2000));
  TEST_ASSERT_TRUE(g.navigation_suppressed(2449));
  TEST_ASSERT_FALSE(g.navigation_suppressed(2450));
}

// BEHAVIOR: PAGE-028
static void test_the_holdoff_survives_the_counter_wrapping_and_does_not_come_back(void) {
  SelectableNavigationGate g;
  const uint32_t t = 0xFFFFFFF0u;
  g.update(true, t - 5);
  g.update(false, t);
  TEST_ASSERT_TRUE(g.navigation_suppressed(t + 100));  // wrapped past zero
  TEST_ASSERT_FALSE(g.navigation_suppressed(t + 450));
  g.update(false, t + 450);                                     // expiry observed and forgotten
  TEST_ASSERT_FALSE(g.navigation_suppressed(t + 0x80000000u));  // 24 days later
}

// BEHAVIOR: PAGE-028
static void test_reopening_during_the_holdoff_suppresses_again(void) {
  SelectableNavigationGate g;
  g.update(true, 0);
  g.update(false, 100);
  g.update(true, 200);
  TEST_ASSERT_TRUE(g.navigation_suppressed(5000));
  g.update(false, 6000);
  TEST_ASSERT_TRUE(g.navigation_suppressed(6100));
  TEST_ASSERT_FALSE(g.navigation_suppressed(6450));
}

// ---------------------------------------------------------------------------
// The button group's rules: at most 4 options, "too many options" beyond that
// ---------------------------------------------------------------------------

// BEHAVIOR: PAGE-034
static void test_a_list_of_one_to_four_options_fits_the_button_group_and_five_does_not(void) {
  TEST_ASSERT_EQUAL_UINT32(4, SelectableLimits::kMaxButtonGroupOptions);
  SelectableState s = live({"A"});
  TEST_ASSERT_TRUE(s.fits_button_group());
  TEST_ASSERT_TRUE(live({"A", "B"}).fits_button_group());
  TEST_ASSERT_TRUE(live({"A", "B", "C"}).fits_button_group());
  TEST_ASSERT_TRUE(live({"A", "B", "C", "D"}).fits_button_group());
  TEST_ASSERT_FALSE(live({"A", "B", "C", "D", "E"}).fits_button_group());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ButtonGroupContent::kButtons),
                        static_cast<int>(live({"A", "B", "C", "D"}).button_group_content()));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ButtonGroupContent::kTooMany),
                        static_cast<int>(live({"A", "B", "C", "D", "E"}).button_group_content()));
}

// BEHAVIOR: PAGE-034
static void test_an_unknown_or_empty_list_is_no_data_or_no_options_not_buttons(void) {
  SelectableState s;
  s.on_link(true, true, true);
  TEST_ASSERT_FALSE(s.fits_button_group());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ButtonGroupContent::kNoData),
                        static_cast<int>(s.button_group_content()));
  load(s, {});
  TEST_ASSERT_FALSE(s.fits_button_group());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ButtonGroupContent::kNoOptions),
                        static_cast<int>(s.button_group_content()));
  load(s, {"A", "B"});
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ButtonGroupContent::kButtons),
                        static_cast<int>(s.button_group_content()));
  s.invalidate_options();
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ButtonGroupContent::kNoData),
                        static_cast<int>(s.button_group_content()));
}

// BEHAVIOR: PAGE-034
static void test_too_many_options_stay_too_many_whatever_the_link_does(void) {
  SelectableState s = live({"A", "B", "C", "D", "E", "F"});
  s.on_link(false, false, true);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ButtonGroupContent::kTooMany),
                        static_cast<int>(s.button_group_content()));
  TEST_ASSERT_TRUE(s.card().dimmed);
}

// BEHAVIOR: PAGE-036
static void test_a_button_tap_publishes_the_exact_string_and_never_for_a_too_long_list(void) {
  SelectableState s = live({"Left", "Center", "Right"});
  TEST_ASSERT_EQUAL_STRING("Center", s.button_select_text(1));
  TEST_ASSERT_NULL(s.button_select_text(3));

  SelectableState many = live({"A", "B", "C", "D", "E"});
  TEST_ASSERT_NOT_NULL(many.select_text(0));     // the selectable could select it ...
  TEST_ASSERT_NULL(many.button_select_text(0));  // ... the group has no buttons for it
  TEST_ASSERT_NULL(many.button_select_text(4));
}

// BEHAVIOR: PAGE-036
static void test_a_button_tap_obeys_the_same_tap_guard_as_the_selectable(void) {
  SelectableState s;
  load(s, {"A", "B"});
  TEST_ASSERT_NULL(s.button_select_text(0));  // never connected
  s.on_link(true, false, true);
  TEST_ASSERT_NULL(s.button_select_text(0));  // clock not synced
  s.on_link(true, true, false);
  TEST_ASSERT_NULL(s.button_select_text(0));  // no publisher
  s.on_link(true, true, true);
  TEST_ASSERT_EQUAL_STRING("A", s.button_select_text(0));
}

// BEHAVIOR: PAGE-036
static void test_a_button_selection_goes_unconfirmed_and_the_robots_value_wins(void) {
  SelectableState s = live({"A", "B", "C"});
  s.on_default("A");
  TEST_ASSERT_EQUAL_INT(0, s.selection_index());  // nothing chosen: the default is the selection
  TEST_ASSERT_EQUAL_INT(0, s.default_index());
  s.on_sent(2);
  TEST_ASSERT_TRUE(s.unconfirmed());
  TEST_ASSERT_EQUAL_INT(2, s.selection_index());
  s.on_value("B");  // the robot says otherwise
  TEST_ASSERT_FALSE(s.unconfirmed());
  TEST_ASSERT_EQUAL_INT(1, s.selection_index());
  s.on_value("not an option");  // not in options: nothing selected ...
  TEST_ASSERT_EQUAL_INT(-1, s.selection_index());
  TEST_ASSERT_EQUAL_INT(0, s.default_index());  // ... and the default stays marked
  s.clear_value();                              // no value at all: the default is the selection
  TEST_ASSERT_EQUAL_INT(0, s.selection_index());
}

// BEHAVIOR: PAGE-034
static void test_too_many_text_counts_the_options_and_marks_a_cut_list(void) {
  char text[kSelectableTooManyTextBytes];
  selectable_format_too_many(text, sizeof(text), 5, false);
  TEST_ASSERT_EQUAL_STRING("Too many options (5)", text);
  selectable_format_too_many(text, sizeof(text), 16, true);
  TEST_ASSERT_EQUAL_STRING("Too many options (16+)", text);
  selectable_format_too_many(text, sizeof(text), 0, false);
  TEST_ASSERT_EQUAL_STRING("Too many options (0)", text);
}

// BEHAVIOR: PAGE-034
static void test_too_many_text_is_cut_to_fit_and_always_terminated(void) {
  char text[8];
  selectable_format_too_many(text, sizeof(text), 12, true);
  TEST_ASSERT_EQUAL_UINT32(7, std::strlen(text));
  TEST_ASSERT_EQUAL_STRING("Too man", text);
  char one[1] = {'x'};
  selectable_format_too_many(one, 1, 5, false);
  TEST_ASSERT_EQUAL_CHAR('\0', one[0]);
  selectable_format_too_many(nullptr, 5, 5, false);  // must not crash
  char zero[4] = {'x', 'y', 'z', 'w'};
  selectable_format_too_many(zero, 0, 5, false);
  TEST_ASSERT_EQUAL_CHAR('x', zero[0]);  // untouched
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_options_keep_the_robot_order_without_sorting);
  RUN_TEST(test_at_most_16_options_are_kept_and_the_rest_ignored);
  RUN_TEST(test_an_option_of_31_bytes_fits_and_32_is_skipped_never_shortened);
  RUN_TEST(test_a_null_option_is_rejected_and_an_empty_one_allowed);
  RUN_TEST(test_a_refused_option_marks_the_state_s_list_truncated_until_the_next_list);
  RUN_TEST(test_index_of_is_exact_and_case_sensitive);
  RUN_TEST(test_equals_compares_content_and_the_truncated_flag);
  RUN_TEST(test_card_without_options_is_no_data_and_not_tappable);
  RUN_TEST(test_an_empty_option_list_says_no_options_and_is_not_tappable);
  RUN_TEST(test_options_with_no_value_and_no_default_show_dashes_but_are_tappable);
  RUN_TEST(test_the_robots_default_shows_with_a_marker_when_nothing_is_chosen);
  RUN_TEST(test_a_value_in_options_is_confirmed_and_wins_over_the_default);
  RUN_TEST(test_a_value_not_in_options_is_shown_as_is_and_the_default_is_not_used);
  RUN_TEST(test_a_default_that_is_not_an_option_is_shown_without_a_row);
  RUN_TEST(test_a_very_long_value_is_cut_for_display_and_never_matches_an_option);
  RUN_TEST(test_disconnected_dims_and_keeps_the_last_value_readable);
  RUN_TEST(test_connected_but_clock_not_synced_or_no_publisher_dims_and_blocks_taps);
  RUN_TEST(test_the_tap_guard_needs_all_three_conditions);
  RUN_TEST(test_a_row_tap_publishes_the_exact_original_string);
  RUN_TEST(test_after_sending_the_card_is_unconfirmed_until_the_robot_replies);
  RUN_TEST(test_a_different_robot_value_always_wins_over_the_unconfirmed_choice);
  RUN_TEST(test_any_value_delivery_clears_unconfirmed_even_an_equal_old_value);
  RUN_TEST(test_sending_the_value_already_selected_stays_confirmed);
  RUN_TEST(test_sending_the_default_while_no_value_is_set_is_unconfirmed);
  RUN_TEST(test_a_robot_restart_clears_the_value_back_to_the_default);
  RUN_TEST(test_there_is_no_timeout_the_unconfirmed_state_persists);
  RUN_TEST(test_disconnecting_forgets_an_unconfirmed_choice);
  RUN_TEST(test_a_new_option_list_without_the_unconfirmed_choice_forgets_it);
  RUN_TEST(test_options_that_become_unknown_or_empty_reset_the_card);
  RUN_TEST(test_on_sent_with_a_bad_index_changes_nothing);
  RUN_TEST(test_16_options_of_31_bytes_round_trip_through_the_state);
  RUN_TEST(test_the_picker_opens_only_when_allowed_and_only_once);
  RUN_TEST(test_row_taps_are_ignored_during_the_300_ms_settle_guard);
  RUN_TEST(test_a_chosen_row_flashes_120_ms_then_closes_with_selected);
  RUN_TEST(test_the_picker_auto_closes_after_30_seconds_without_touch);
  RUN_TEST(test_a_touch_restarts_the_idle_timer);
  RUN_TEST(test_a_touch_on_a_closed_picker_does_nothing);
  RUN_TEST(test_losing_the_connection_or_the_options_closes_it);
  RUN_TEST(test_close_is_idempotent_and_clears_a_flash);
  RUN_TEST(test_every_timer_survives_the_millisecond_counter_wrapping);
  RUN_TEST(test_navigation_is_suppressed_while_open_and_briefly_after_closing);
  RUN_TEST(test_the_holdoff_survives_the_counter_wrapping_and_does_not_come_back);
  RUN_TEST(test_reopening_during_the_holdoff_suppresses_again);
  RUN_TEST(test_a_list_of_one_to_four_options_fits_the_button_group_and_five_does_not);
  RUN_TEST(test_an_unknown_or_empty_list_is_no_data_or_no_options_not_buttons);
  RUN_TEST(test_too_many_options_stay_too_many_whatever_the_link_does);
  RUN_TEST(test_a_button_tap_publishes_the_exact_string_and_never_for_a_too_long_list);
  RUN_TEST(test_a_button_tap_obeys_the_same_tap_guard_as_the_selectable);
  RUN_TEST(test_a_button_selection_goes_unconfirmed_and_the_robots_value_wins);
  RUN_TEST(test_too_many_text_counts_the_options_and_marks_a_cut_list);
  RUN_TEST(test_too_many_text_is_cut_to_fit_and_always_terminated);
  return UNITY_END();
}
