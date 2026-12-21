// PageModalState: "a modal overlay (the selectable's picker) is open" and what it does to page
// navigation -- every gesture is ignored while one is open and for 450 ms after it closes. The
// src/main.cpp wiring is a two-line filter over this (manual check on hardware); everything it
// decides is here.
//
// BEHAVIOR: PAGE-028 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include <initializer_list>

#include "widgets/page_modal.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

namespace {
constexpr uint32_t kHoldoff = SelectableLimits::kNavigationHoldoffMs;
}

static void test_navigation_is_allowed_when_nothing_was_ever_open(void) {
  PageModalState modal;
  TEST_ASSERT_FALSE(modal.open());
  TEST_ASSERT_FALSE(modal.active());  // the main loop's cheap test: nothing to do
  TEST_ASSERT_FALSE(modal.suppress_navigation(0));
  TEST_ASSERT_FALSE(modal.suppress_navigation(123456));
  TEST_ASSERT_FALSE(modal.active());
}

static void test_navigation_is_suppressed_for_as_long_as_an_overlay_is_open(void) {
  PageModalState modal;
  modal.note_opened();
  TEST_ASSERT_TRUE(modal.open());
  TEST_ASSERT_TRUE(modal.active());
  // Seconds, minutes, an hour: still suppressed (the owner's idle close is what ends it).
  for (uint32_t t : {0u, 100u, 5000u, 29999u, 60000u, 3600000u}) {
    TEST_ASSERT_TRUE_MESSAGE(modal.suppress_navigation(t), "navigated while the picker was open");
  }
  TEST_ASSERT_TRUE(modal.active());
}

static void test_navigation_stays_suppressed_for_450_ms_after_it_closes(void) {
  PageModalState modal;
  modal.note_opened();
  TEST_ASSERT_TRUE(modal.suppress_navigation(1000));
  modal.note_closed();
  TEST_ASSERT_FALSE(modal.open());
  TEST_ASSERT_TRUE_MESSAGE(modal.suppress_navigation(2000), "hold-off must start at the close");
  TEST_ASSERT_TRUE(modal.suppress_navigation(2000 + kHoldoff - 1));
  TEST_ASSERT_TRUE(modal.active());
  TEST_ASSERT_FALSE_MESSAGE(modal.suppress_navigation(2000 + kHoldoff),
                            "hold-off must end at 450 ms");
  TEST_ASSERT_FALSE_MESSAGE(modal.active(),
                            "the main loop's flag must clear once the hold-off is over");
  TEST_ASSERT_FALSE(modal.suppress_navigation(2000 + kHoldoff + 10000));
}

static void test_the_holdoff_runs_from_the_check_that_saw_the_close(void) {
  PageModalState modal;
  modal.note_opened();
  TEST_ASSERT_TRUE(modal.suppress_navigation(0));
  modal.note_closed();
  // The close is first seen 700 ms later (a stalled loop): the hold-off counts from there.
  TEST_ASSERT_TRUE(modal.suppress_navigation(700));
  TEST_ASSERT_TRUE(modal.suppress_navigation(700 + kHoldoff - 1));
  TEST_ASSERT_FALSE(modal.suppress_navigation(700 + kHoldoff));
}

static void test_an_overlay_that_opens_and_closes_between_two_checks_still_owes_its_holdoff(void) {
  PageModalState modal;
  modal.note_opened();
  modal.note_closed();  // e.g. a page change destroyed it in the same loop pass
  TEST_ASSERT_TRUE(modal.active());
  TEST_ASSERT_TRUE_MESSAGE(modal.suppress_navigation(5000), "the open-and-close was never seen");
  TEST_ASSERT_TRUE(modal.suppress_navigation(5000 + kHoldoff - 1));
  TEST_ASSERT_FALSE(modal.suppress_navigation(5000 + kHoldoff));
}

static void test_reopening_during_the_holdoff_suppresses_again(void) {
  PageModalState modal;
  modal.note_opened();
  modal.suppress_navigation(0);
  modal.note_closed();
  TEST_ASSERT_TRUE(modal.suppress_navigation(100));
  modal.note_opened();  // a tap on the card right away
  TEST_ASSERT_TRUE(modal.suppress_navigation(300));
  TEST_ASSERT_TRUE(modal.suppress_navigation(100000));
  modal.note_closed();
  TEST_ASSERT_TRUE(modal.suppress_navigation(100001));
  TEST_ASSERT_TRUE(modal.suppress_navigation(100001 + kHoldoff - 1));
  TEST_ASSERT_FALSE(modal.suppress_navigation(100001 + kHoldoff));
}

static void test_a_close_with_nothing_open_is_ignored_and_never_goes_negative(void) {
  PageModalState modal;
  modal.note_closed();
  modal.note_closed();
  TEST_ASSERT_FALSE(modal.open());
  TEST_ASSERT_FALSE(modal.suppress_navigation(10));
  // ...and one real open is still seen as open afterwards (the count did not go below zero).
  modal.note_opened();
  TEST_ASSERT_TRUE(modal.open());
  TEST_ASSERT_TRUE(modal.suppress_navigation(20));
  modal.note_closed();
  TEST_ASSERT_FALSE(modal.open());
}

static void test_two_overlays_keep_navigation_suppressed_until_both_are_closed(void) {
  PageModalState modal;
  modal.note_opened();
  modal.note_opened();
  modal.note_closed();
  TEST_ASSERT_TRUE(modal.open());
  TEST_ASSERT_TRUE(modal.suppress_navigation(500));
  modal.note_closed();
  TEST_ASSERT_FALSE(modal.open());
  TEST_ASSERT_TRUE(modal.suppress_navigation(600));
  TEST_ASSERT_FALSE(modal.suppress_navigation(600 + kHoldoff));
}

static void test_the_holdoff_is_safe_across_the_millisecond_counter_wrap(void) {
  PageModalState modal;
  const uint32_t near_wrap = 0xFFFFFFFFu - 100;  // 100 ms before the 32-bit counter wraps
  modal.note_opened();
  TEST_ASSERT_TRUE(modal.suppress_navigation(near_wrap - 50));
  modal.note_closed();
  TEST_ASSERT_TRUE(modal.suppress_navigation(near_wrap));
  TEST_ASSERT_TRUE(modal.suppress_navigation(near_wrap + 200));  // wrapped to ~99
  TEST_ASSERT_TRUE(modal.suppress_navigation(near_wrap + kHoldoff - 1));
  TEST_ASSERT_FALSE(modal.suppress_navigation(near_wrap + kHoldoff));
  TEST_ASSERT_FALSE(modal.suppress_navigation(near_wrap + kHoldoff + 5));
}

static void test_the_active_flag_stays_up_while_open_and_the_holdoff_runs_and_clears_after(void) {
  PageModalState modal;
  modal.note_opened();
  TEST_ASSERT_TRUE(modal.active());
  modal.suppress_navigation(0);
  TEST_ASSERT_TRUE(modal.active());
  modal.note_closed();
  TEST_ASSERT_TRUE(modal.active());  // until the hold-off is confirmed over
  modal.suppress_navigation(10);
  TEST_ASSERT_TRUE(modal.active());
  modal.suppress_navigation(10 + kHoldoff);
  TEST_ASSERT_FALSE(modal.active());
}

static void test_reset_forgets_everything(void) {
  PageModalState modal;
  modal.note_opened();
  modal.suppress_navigation(0);
  modal.reset();
  TEST_ASSERT_FALSE(modal.open());
  TEST_ASSERT_FALSE(modal.active());
  TEST_ASSERT_FALSE(modal.suppress_navigation(1));
}

static void test_a_stale_open_close_cycle_cannot_revive_after_the_counter_runs_on(void) {
  // 25 days later the signed difference of a never-refreshed hold-off would flip; it is forgotten
  // as soon as a check sees it expired, so it cannot come back.
  PageModalState modal;
  modal.note_opened();
  modal.suppress_navigation(0);
  modal.note_closed();
  modal.suppress_navigation(10);
  TEST_ASSERT_FALSE(modal.suppress_navigation(10 + kHoldoff));
  TEST_ASSERT_FALSE(modal.suppress_navigation(10 + kHoldoff + 0x80000000u + 5));
}

// PageModalHold: one owner's balanced hold on the process-wide gate.
static void test_a_hold_counts_once_however_often_it_is_acquired_or_released() {
  page_modal_reset();
  PageModalHold hold;
  hold.acquire();
  hold.acquire();
  TEST_ASSERT_TRUE(page_modal_is_open());
  hold.release();
  TEST_ASSERT_FALSE_MESSAGE(page_modal_is_open(),
                            "a second acquire must not need a second release");
  hold.release();  // a double release must not go below the other owners' counts
  TEST_ASSERT_FALSE(page_modal_is_open());
}

static void test_a_release_cannot_close_another_owners_hold() {
  page_modal_reset();
  PageModalHold a;
  PageModalHold b;
  a.acquire();
  b.acquire();
  a.release();
  a.release();
  TEST_ASSERT_TRUE_MESSAGE(page_modal_is_open(), "b is still holding the gate");
  b.release();
  TEST_ASSERT_FALSE(page_modal_is_open());
}

static void test_a_destroyed_hold_releases_the_gate() {
  page_modal_reset();
  {
    PageModalHold hold;
    hold.acquire();
    TEST_ASSERT_TRUE(page_modal_is_open());
  }
  TEST_ASSERT_FALSE(page_modal_is_open());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_navigation_is_allowed_when_nothing_was_ever_open);
  RUN_TEST(test_navigation_is_suppressed_for_as_long_as_an_overlay_is_open);
  RUN_TEST(test_navigation_stays_suppressed_for_450_ms_after_it_closes);
  RUN_TEST(test_the_holdoff_runs_from_the_check_that_saw_the_close);
  RUN_TEST(test_an_overlay_that_opens_and_closes_between_two_checks_still_owes_its_holdoff);
  RUN_TEST(test_reopening_during_the_holdoff_suppresses_again);
  RUN_TEST(test_a_close_with_nothing_open_is_ignored_and_never_goes_negative);
  RUN_TEST(test_two_overlays_keep_navigation_suppressed_until_both_are_closed);
  RUN_TEST(test_the_holdoff_is_safe_across_the_millisecond_counter_wrap);
  RUN_TEST(test_the_active_flag_stays_up_while_open_and_the_holdoff_runs_and_clears_after);
  RUN_TEST(test_reset_forgets_everything);
  RUN_TEST(test_a_stale_open_close_cycle_cannot_revive_after_the_counter_runs_on);
  RUN_TEST(test_a_hold_counts_once_however_often_it_is_acquired_or_released);
  RUN_TEST(test_a_release_cannot_close_another_owners_hold);
  RUN_TEST(test_a_destroyed_hold_releases_the_gate);
  return UNITY_END();
}
