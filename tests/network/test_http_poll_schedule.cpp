// src/network/http_poll_schedule.h: the wanted-until / next-at deadlines the on-demand HTTP poll
// clients keep. A widget's ask keeps polling alive for a grace period; one request is scheduled at
// a time, and an elapsed deadline is folded into "due now" so a stale one cannot age into the
// future when the uint32 millisecond clock wraps. The claim half alone (network::Wanted) is tested in
// test_wanted.cpp; this is the Schedule HttpPoller keeps per client.

#include <cstdint>
#include <cstdio>

#include "network/http_poll_schedule.h"

extern "C" {
#include "unity.h"
}

using http_poll_schedule::Schedule;

namespace {

// The grace period a client passes to want() (10 s for the status clients).
constexpr uint32_t kWantedFor = 10000;
// Half the uint32 millisecond range, ~24.8 days: a deadline further off than this compares with the
// wrong sign, which is the window these folds are valid for.
constexpr uint32_t kHalfRange = 0x80000000u;
// A want() this far before the clock wraps, so its own deadline lands past zero.
constexpr uint32_t kNearWrap = 0xFFFFFFFFu - 1000u;
// A page that is up asks every main-loop pass; the loop below stands in for that at 30 ms a pass.
constexpr uint32_t kWidgetPollMs = 30;
// Coarser than any real pass but far finer than a grace period, so the idle-clock loops stay short.
constexpr uint32_t kHourMs = 3600000;

// Polls every step_ms from `from` for `total_ms`, re-asking each pass as a widget with its page up
// does (ask). Every pass must answer `expect_due`. Returns the time of the last poll.
uint32_t run_polls(Schedule *s, uint32_t from, uint32_t total_ms, uint32_t step_ms, bool ask,
                   bool expect_due) {
  uint32_t last = from;
  for (uint32_t now = from; now < from + total_ms; now += step_ms) {
    if (ask) {
      s->want(now, kWantedFor);
    }
    char msg[48];
    snprintf(msg, sizeof msg, "poll at %u ms", (unsigned)now);
    if (expect_due) {
      TEST_ASSERT_TRUE_MESSAGE(s->expire_and_due(now), msg);
    } else {
      TEST_ASSERT_FALSE_MESSAGE(s->expire_and_due(now), msg);
    }
    last = now;
  }
  return last;
}

}  // namespace

void setUp() {}
void tearDown() {}

static void test_nothing_is_due_until_a_widget_asks(void) {
  Schedule s;
  TEST_ASSERT_FALSE(s.wanted());
  TEST_ASSERT_FALSE(s.expire_and_due(0));
  // Time alone never starts a request: this is the case a Radio page nobody opens leaves forever.
  TEST_ASSERT_FALSE(s.expire_and_due(1000000));
  TEST_ASSERT_FALSE(s.expire_and_due(kHalfRange + 12345u));
  TEST_ASSERT_FALSE(s.wanted());
}

static void test_a_want_is_due_at_once_and_while_it_lasts(void) {
  Schedule s;
  s.want(1000, kWantedFor);
  TEST_ASSERT_TRUE(s.wanted());
  TEST_ASSERT_TRUE(s.expire_and_due(1000));
  // A pass that starts no request (no link, an exchange running) leaves it due for the next one.
  TEST_ASSERT_TRUE(s.expire_and_due(1000));
  TEST_ASSERT_TRUE(s.expire_and_due(1000 + kWantedFor - 1));
}

// The fold is >= : the last instant it is still wanted is the one before the deadline.
static void test_the_wanted_deadline_expires_at_the_exact_millisecond(void) {
  Schedule s;
  s.want(1000, kWantedFor);
  TEST_ASSERT_TRUE(s.expire_and_due(1000 + kWantedFor - 1));
  TEST_ASSERT_FALSE(s.expire_and_due(1000 + kWantedFor));
  TEST_ASSERT_FALSE(s.wanted());
  // Expired means expired: a later pass agrees, and only a new want() brings it back.
  TEST_ASSERT_FALSE(s.expire_and_due(1000 + kWantedFor + 50000));
  s.want(1000 + kWantedFor + 50000, kWantedFor);
  TEST_ASSERT_TRUE(s.expire_and_due(1000 + kWantedFor + 50000));
}

static void test_each_ask_extends_the_wanted_deadline(void) {
  Schedule s;
  // A page that is up asks every pass, so 4 s of reading keeps 4 s more of polling alive.
  const uint32_t last_ask =
      run_polls(&s, 0, 4 * kWantedFor, kWidgetPollMs, /*ask=*/true, /*expect_due=*/true);
  TEST_ASSERT_TRUE(s.wanted());
  TEST_ASSERT_TRUE(s.expire_and_due(last_ask + kWantedFor - 1));
  TEST_ASSERT_FALSE(s.expire_and_due(last_ask + kWantedFor));
  TEST_ASSERT_FALSE(s.wanted());
}

// The 25-idle-days case radio_client.cpp has a netglue test for: with the main loop polling all
// along, a wanted-until nobody refreshed cannot flip back to "wanted" past 2^31 ms.
static void test_the_polling_stops_when_the_widget_stops_asking(void) {
  Schedule s;
  s.want(0, kWantedFor);
  TEST_ASSERT_TRUE(s.expire_and_due(0));
  run_polls(&s, kHourMs, 25u * 24u * 3600u * 1000u, kHourMs, /*ask=*/false, /*expect_due=*/false);
  TEST_ASSERT_FALSE(s.wanted());
  TEST_ASSERT_FALSE(s.expire_and_due(0));  // and it stays that way after the clock wraps back to 0
}

static void test_a_scheduled_next_at_holds_the_request_back_until_it_elapses(void) {
  Schedule s;
  s.want(0, 10 * kWantedFor);
  s.set_next_at(2000);
  TEST_ASSERT_FALSE(s.due());
  TEST_ASSERT_FALSE(s.expire_and_due(1999));
  TEST_ASSERT_TRUE(s.expire_and_due(2000));
  TEST_ASSERT_TRUE(s.due());
}

static void test_an_elapsed_next_at_fires_once_and_clears_itself(void) {
  Schedule s;
  s.want(0, 10 * kWantedFor);
  s.set_next_at(2000);
  TEST_ASSERT_TRUE(s.expire_and_due(2500));  // late: folded into "due now"
  TEST_ASSERT_TRUE(s.due());                 // the deadline is gone, not left standing in the past
  // Still due (nothing else was scheduled) rather than firing a second time as a deadline ...
  TEST_ASSERT_TRUE(s.expire_and_due(3000));
  // ... and the next exchange is late from when the client scheduled it, not from the last one.
  s.set_next_at(3500);
  TEST_ASSERT_FALSE(s.expire_and_due(3499));
  TEST_ASSERT_TRUE(s.expire_and_due(3500));
}

// Why an elapsed deadline is folded to 0 instead of left as it was: once the clock has gone past
// it by half the range, the signed difference flips and the stale deadline reads as a future one.
static void test_a_folded_next_at_cannot_age_into_the_future_across_the_wrap(void) {
  Schedule s;
  s.want(0, kWantedFor);
  s.set_next_at(2000);
  TEST_ASSERT_TRUE(s.expire_and_due(2500));           // folded here, once
  const uint32_t later = 2500u + kHalfRange + 1000u;  // 25 idle days on, clock past 2000 again
  s.want(later, kWantedFor);                          // a widget is reading the page again
  TEST_ASSERT_TRUE(s.expire_and_due(later));
  // The same poll of a schedule whose deadline was never folded: held back by a deadline 2^31 old.
  Schedule stale;
  stale.want(later, kWantedFor);
  stale.set_next_at(2000);
  TEST_ASSERT_FALSE(stale.expire_and_due(later));
}

static void test_the_wanted_deadline_survives_the_clock_wrapping(void) {
  Schedule s;
  s.want(kNearWrap, kWantedFor);
  const uint32_t deadline = kNearWrap + kWantedFor;  // a few thousand ms past zero
  static_assert(kNearWrap + kWantedFor < kNearWrap, "the deadline really does wrap");
  TEST_ASSERT_TRUE(s.expire_and_due(kNearWrap));
  TEST_ASSERT_TRUE(s.wanted());
  // 2 s after the wrap: still wanted, then let go at the exact wrapped deadline.
  TEST_ASSERT_TRUE(s.expire_and_due(1000));
  TEST_ASSERT_TRUE(s.expire_and_due(deadline - 1));
  TEST_ASSERT_FALSE(s.expire_and_due(deadline));
  TEST_ASSERT_FALSE(s.wanted());
}

static void test_a_scheduled_next_at_survives_the_clock_wrapping(void) {
  Schedule s;
  s.want(kNearWrap, 60000);  // wanted until 58999, i.e. well past the wrap
  const uint32_t next_at = kNearWrap + 3000;
  s.set_next_at(next_at);
  static_assert(kNearWrap + 3000 < kNearWrap, "the time really does wrap");
  TEST_ASSERT_FALSE(s.expire_and_due(kNearWrap + 2999));  // 1 ms short, already counting past zero
  TEST_ASSERT_FALSE(s.expire_and_due(next_at - 1));
  TEST_ASSERT_TRUE(s.expire_and_due(next_at));
  TEST_ASSERT_TRUE(s.due());
}

static void test_a_cleared_next_at_asks_straight_away(void) {
  Schedule s;
  s.want(0, kWantedFor);
  s.set_next_at(30000);
  TEST_ASSERT_FALSE(s.expire_and_due(1000));
  s.clear_next_at();  // the link came down: nothing is scheduled any more
  TEST_ASSERT_TRUE(s.due());
  TEST_ASSERT_TRUE(s.expire_and_due(1000));
}

static void test_reset_drops_the_want_and_the_schedule_together(void) {
  Schedule s;
  s.want(0, kWantedFor);
  s.set_next_at(30000);
  TEST_ASSERT_FALSE(s.expire_and_due(1000));  // held back by next_at alone
  s.reset();
  TEST_ASSERT_FALSE(s.wanted());
  TEST_ASSERT_FALSE(s.expire_and_due(1000));
  // next_at went too: a fresh ask is due at once, not at the 30 s mark the aborted exchange left.
  s.want(1000, kWantedFor);
  TEST_ASSERT_TRUE(s.expire_and_due(1000));
}

// init() drops the wanted claim too, not just ignores it: a deadline that had not expired when the
// client was reset must not be revived by the clock wrapping past it.
static void test_a_reset_leaves_no_wanted_deadline_to_be_revived(void) {
  Schedule s;
  s.want(kNearWrap, kWantedFor);
  s.set_next_at(40000);
  s.reset();
  TEST_ASSERT_FALSE(s.wanted());
  TEST_ASSERT_FALSE(s.expire_and_due(1000));
  s.want(1000, kWantedFor);
  TEST_ASSERT_TRUE(s.expire_and_due(1000));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_due_until_a_widget_asks);
  RUN_TEST(test_a_want_is_due_at_once_and_while_it_lasts);
  RUN_TEST(test_the_wanted_deadline_expires_at_the_exact_millisecond);
  RUN_TEST(test_each_ask_extends_the_wanted_deadline);
  RUN_TEST(test_the_polling_stops_when_the_widget_stops_asking);
  RUN_TEST(test_a_scheduled_next_at_holds_the_request_back_until_it_elapses);
  RUN_TEST(test_an_elapsed_next_at_fires_once_and_clears_itself);
  RUN_TEST(test_a_folded_next_at_cannot_age_into_the_future_across_the_wrap);
  RUN_TEST(test_the_wanted_deadline_survives_the_clock_wrapping);
  RUN_TEST(test_a_scheduled_next_at_survives_the_clock_wrapping);
  RUN_TEST(test_a_cleared_next_at_asks_straight_away);
  RUN_TEST(test_reset_drops_the_want_and_the_schedule_together);
  RUN_TEST(test_a_reset_leaves_no_wanted_deadline_to_be_revived);
  return UNITY_END();
}
