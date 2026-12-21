// BEHAVIOR: NT4-CONN-004 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "nt4_clock_sync.h"

#include "unity.h"

void setUp(void) {
  nt4_clock_sync_reset();
}
void tearDown(void) {}

static void test_unsynced_falls_back_to_local_time(void) {
  TEST_ASSERT_EQUAL_UINT64(1000, nt4_clock_sync_to_server_time(1000));
  TEST_ASSERT_EQUAL_UINT64(0, nt4_clock_sync_to_server_time(0));
}

// A single measurement: client sent local time 1000, server echoed back
// server time 5000, client received the pong at local time 1200 -- so
// RTT = 1200 - 1000 = 200, server time "now" estimate = 5000 + 200/2 =
// 5100, offset = 5100 - 1200 = 3900. Every future local_time_us should
// come out 3900 higher once converted.
static void test_single_measurement_computes_offset(void) {
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1200);

  TEST_ASSERT_EQUAL_UINT64(3900 + 2000, nt4_clock_sync_to_server_time(2000));
  TEST_ASSERT_EQUAL_UINT64(3900 + 0, nt4_clock_sync_to_server_time(0));
}

// A second, WORSE (larger) RTT measurement must not replace an already-
// tracked better one -- per the NT4.1 spec, only an improved RTT updates
// the estimate.
static void test_worse_rtt_does_not_replace_better_measurement(void) {
  // First: RTT = 100 (1100 - 1000), offset = 5000 + 50 - 1100 = 3950.
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1100);
  // Second: RTT = 1000 (2000 - 1000), much worse -- should be ignored.
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(9000, 1000, 2000);

  TEST_ASSERT_EQUAL_UINT64(3950 + 10, nt4_clock_sync_to_server_time(10));
}

// A subsequent BETTER (smaller) RTT measurement does replace the
// previous estimate.
static void test_better_rtt_replaces_previous_measurement(void) {
  // First: RTT = 1000, offset = 5000 + 500 - 2000 = 3500.
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 2000);
  // Second: RTT = 50 (1050 - 1000), better -- should replace it.
  // offset = 9000 + 25 - 1050 = 7975.
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(9000, 1000, 1050);

  TEST_ASSERT_EQUAL_UINT64(7975 + 5, nt4_clock_sync_to_server_time(5));
}

// A negative echoed local time is malformed (this client never sends
// one) -- ignored rather than corrupting the tracked offset.
static void test_negative_echoed_time_ignored(void) {
  nt4_clock_sync_on_pong(5000, -1, 1000);
  TEST_ASSERT_EQUAL_UINT64(42, nt4_clock_sync_to_server_time(42));  // still unsynced
}

// An echoed local time greater than "now" is impossible for a real
// round trip (the client can't receive a reply to a message it hasn't
// sent yet, from its own clock's perspective) -- also ignored.
static void test_echoed_time_after_now_ignored(void) {
  nt4_clock_sync_note_ping_sent(2000);
  nt4_clock_sync_on_pong(5000, 2000, 1000);
  TEST_ASSERT_EQUAL_UINT64(42, nt4_clock_sync_to_server_time(42));  // still unsynced
}

// reset() drops any tracked offset, falling back to unsynced local time
// again -- e.g. across a reconnect, where a previous connection's
// measurement is no longer meaningful.
static void test_reset_clears_tracked_offset(void) {
  // RTT = 200, offset = 5000 + 100 - 1200 = 3900 (see
  // test_single_measurement_computes_offset for the same math).
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1200);
  TEST_ASSERT_EQUAL_UINT64(5900, nt4_clock_sync_to_server_time(2000));

  nt4_clock_sync_reset();
  TEST_ASSERT_EQUAL_UINT64(2000, nt4_clock_sync_to_server_time(2000));
}

// A write that must win "largest timestamp wins" (a command button tap)
// waits for this: false until a pong produced an offset, false again after reset.
static void test_has_offset_tracks_whether_a_measurement_completed(void) {
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1200);
  TEST_ASSERT_TRUE(nt4_clock_sync_has_offset());
  nt4_clock_sync_reset();
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
}

// An id=-1 record answering no ping this client sent (a forged "pong") is ignored, so it cannot
// pin or set the estimate.
static void test_unsolicited_pong_ignored(void) {
  nt4_clock_sync_on_pong(5000, 1000, 1200);
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
  TEST_ASSERT_EQUAL_UINT64(42, nt4_clock_sync_to_server_time(42));
}

// A forged near-zero-RTT pong (echoing a local time right at "now") is not accepted because no
// ping carried that time, and so the honest pongs afterwards still converge.
static void test_forged_near_zero_rtt_pong_does_not_pin_estimate(void) {
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(999999, 5000, 5000);  // forged: RTT 0, never pinged.
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());

  nt4_clock_sync_on_pong(5000, 1000, 1200);  // honest: RTT 200, offset 3900.
  TEST_ASSERT_TRUE(nt4_clock_sync_has_offset());
  TEST_ASSERT_EQUAL_UINT64(3900 + 10, nt4_clock_sync_to_server_time(10));
}

// A pong is consumed by the ping it answers: replaying it does nothing.
static void test_replayed_pong_ignored(void) {
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1200);  // offset 3900.
  nt4_clock_sync_on_pong(9000, 1000, 1001);  // replay with a "better" RTT.
  TEST_ASSERT_EQUAL_UINT64(3900 + 10, nt4_clock_sync_to_server_time(10));
}

// Honest pings answered in sequence converge on the best RTT.
static void test_honest_pongs_converge(void) {
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_note_ping_sent(4000);
  nt4_clock_sync_on_pong(5000, 1000, 1400);  // RTT 400, offset 5200 - 1400 = 3800.
  nt4_clock_sync_on_pong(8010, 4000, 4020);  // RTT 20, offset 8020 - 4020 = 4000.
  TEST_ASSERT_EQUAL_UINT64(4000 + 1, nt4_clock_sync_to_server_time(1));
}

// An implausibly long RTT is rejected.
static void test_implausible_rtt_rejected(void) {
  const uint64_t now = 100000000ull;
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, now);  // RTT ~100 s.
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
}

// Server or local times that would overflow int64 math are rejected.
static void test_overflow_inputs_rejected(void) {
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(UINT64_MAX, 1000, 1200);
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
  nt4_clock_sync_on_pong((uint64_t)INT64_MAX, 1000, 1200);
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
  nt4_clock_sync_on_pong(5000, 1000, UINT64_MAX);
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
  nt4_clock_sync_on_pong(5000, INT64_MAX, UINT64_MAX);
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
}

// The best-RTT sample ages out: after a minute a larger-RTT sample re-converges the estimate
// (e.g. after a real route change), but within a minute it is still rejected.
static void test_best_rtt_ages_out(void) {
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1100);  // RTT 100, offset 3950.
  nt4_clock_sync_note_ping_sent(2000000);
  nt4_clock_sync_on_pong(9000000, 2000000, 2000500);  // worse, still fresh: ignored.
  TEST_ASSERT_EQUAL_UINT64(3950 + 10, nt4_clock_sync_to_server_time(10));

  const uint64_t later = 61000000ull;
  nt4_clock_sync_note_ping_sent(later);
  nt4_clock_sync_on_pong(70000000ull, later, later + 500);  // RTT 500, stale best: taken.
  TEST_ASSERT_EQUAL_UINT64(70000000ull + 250 - (later + 500) + 10,
                           nt4_clock_sync_to_server_time(10));
}

// Unanswered pings are bounded: the oldest is forgotten once more than the cap are outstanding.
static void test_outstanding_pings_are_bounded(void) {
  for (uint64_t t = 1; t <= NT4_CLOCK_SYNC_MAX_PENDING_PINGS + 1; ++t) {
    nt4_clock_sync_note_ping_sent(t * 1000);
  }
  nt4_clock_sync_on_pong(5000, 1000, 1200);  // the oldest was evicted.
  TEST_ASSERT_FALSE(nt4_clock_sync_has_offset());
  nt4_clock_sync_on_pong(5000, 2000, 2200);
  TEST_ASSERT_TRUE(nt4_clock_sync_has_offset());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_unsynced_falls_back_to_local_time);
  RUN_TEST(test_single_measurement_computes_offset);
  RUN_TEST(test_worse_rtt_does_not_replace_better_measurement);
  RUN_TEST(test_better_rtt_replaces_previous_measurement);
  RUN_TEST(test_negative_echoed_time_ignored);
  RUN_TEST(test_echoed_time_after_now_ignored);
  RUN_TEST(test_reset_clears_tracked_offset);
  RUN_TEST(test_has_offset_tracks_whether_a_measurement_completed);
  RUN_TEST(test_unsolicited_pong_ignored);
  RUN_TEST(test_forged_near_zero_rtt_pong_does_not_pin_estimate);
  RUN_TEST(test_replayed_pong_ignored);
  RUN_TEST(test_honest_pongs_converge);
  RUN_TEST(test_implausible_rtt_rejected);
  RUN_TEST(test_overflow_inputs_rejected);
  RUN_TEST(test_best_rtt_ages_out);
  RUN_TEST(test_outstanding_pings_are_bounded);
  return UNITY_END();
}
