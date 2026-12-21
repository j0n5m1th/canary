// Correctness tests for camera/frame_exchange.h: the two-buffer handoff between core0 (the HTTP
// parser filling a frame) and core1 (the decoder). Header-only and driven single-threaded
// through a fake lock port: the lock is checked to be held across every transition and never
// across the wake, and the policies are pinned: the newest Ready frame wins, a superseded Ready
// frame counts as dropped, a Decoding buffer is never reused, and a close that gives up waiting
// strands the Decoding buffer.
//
// The cross-core timing itself (a real spin lock, __sev/__wfe) is hardware-only.

#include "camera/frame_exchange.h"

extern "C" {
#include "unity.h"
}

namespace {

struct FakePort {
  int depth = 0;
  int acquires = 0;
  int wakes = 0;
  int wakes_with_lock_held = 0;
  uint32_t acquire() {
    TEST_ASSERT_EQUAL_INT(0, depth);  // not re-entrant: a nested take would deadlock on hardware
    ++depth;
    ++acquires;
    return 7;
  }
  void release(uint32_t saved) {
    TEST_ASSERT_EQUAL_UINT32(7, saved);
    TEST_ASSERT_EQUAL_INT(1, depth);
    --depth;
  }
  void wake() {
    ++wakes;
    if (depth != 0) {
      ++wakes_with_lock_held;
    }
  }
};

using Exchange = FrameExchange<FakePort>;

uint8_t g_a[8];
uint8_t g_b[8];

// Opens a stream and claims the parser's first buffer, as camera_stream_open() does.
Exchange &opened(Exchange &ex) {
  ex.open(g_a, g_b);
  ex.claim_fill();
  return ex;
}

}  // namespace

void setUp() {}
void tearDown() {}

static void test_first_claim_takes_buffer_a(void) {
  Exchange ex;
  ex.open(g_a, g_b);
  TEST_ASSERT_NULL(ex.fill_buffer());
  TEST_ASSERT_EQUAL_PTR(g_a, ex.claim_fill());
  TEST_ASSERT_EQUAL_PTR(g_a, ex.fill_buffer());
}

static void test_claim_when_already_filling_returns_null(void) {
  Exchange ex;
  opened(ex);
  const int before = ex.port().acquires;
  TEST_ASSERT_NULL(ex.claim_fill());
  TEST_ASSERT_EQUAL_INT(before, ex.port().acquires);  // no lock taken on the fast path
  TEST_ASSERT_EQUAL_PTR(g_a, ex.fill_buffer());
}

static void test_hand_off_moves_parser_to_other_buffer_and_wakes_core1(void) {
  Exchange ex;
  opened(ex);
  const auto handoff = ex.hand_off(5);
  TEST_ASSERT_EQUAL_PTR(g_b, handoff.next_buffer);
  TEST_ASSERT_FALSE(handoff.dropped_older);
  TEST_ASSERT_EQUAL_INT(1, ex.port().wakes);
  TEST_ASSERT_EQUAL_INT(0, ex.port().wakes_with_lock_held);
  const auto frame = ex.take_newest();
  TEST_ASSERT_EQUAL_PTR(g_a, frame.buffer);
  TEST_ASSERT_EQUAL_size_t(5, frame.size);
}

static void test_nothing_ready_takes_nothing(void) {
  Exchange ex;
  opened(ex);
  TEST_ASSERT_NULL(ex.take_newest().buffer);  // a Filling buffer is not Ready
}

static void test_newest_wins_and_superseded_ready_frame_counts_as_dropped(void) {
  Exchange ex;
  opened(ex);
  TEST_ASSERT_FALSE(ex.hand_off(1).dropped_older);  // a -> Ready; parser on b
  const auto second = ex.hand_off(2);               // b -> Ready; a superseded, reused
  TEST_ASSERT_TRUE(second.dropped_older);
  TEST_ASSERT_EQUAL_PTR(g_a, second.next_buffer);
  const auto frame = ex.take_newest();
  TEST_ASSERT_EQUAL_PTR(g_b, frame.buffer);
  TEST_ASSERT_EQUAL_size_t(2, frame.size);
  TEST_ASSERT_NULL(ex.take_newest().buffer);  // the superseded one is gone, not queued
}

static void test_fill_while_decoding_leaves_the_decoding_buffer_alone(void) {
  Exchange ex;
  opened(ex);
  ex.hand_off(1);
  const auto frame = ex.take_newest();  // core1 is on a; parser fills b
  TEST_ASSERT_EQUAL_PTR(g_a, frame.buffer);
  TEST_ASSERT_EQUAL_PTR(g_b, ex.fill_buffer());
  const auto next = ex.hand_off(2);  // b Ready; a is Decoding, so not superseded, not reusable
  TEST_ASSERT_FALSE(next.dropped_older);
  TEST_ASSERT_NULL(next.next_buffer);
  TEST_ASSERT_NULL(ex.fill_buffer());
  TEST_ASSERT_TRUE(ex.any_decoding());
}

static void test_no_slot_available_until_core1_finishes(void) {
  Exchange ex;
  opened(ex);
  ex.hand_off(1);
  const auto frame = ex.take_newest();
  ex.hand_off(2);  // both buffers busy now
  TEST_ASSERT_NULL(ex.claim_fill());
  ex.finish(frame.slot);
  TEST_ASSERT_FALSE(ex.any_decoding());
  TEST_ASSERT_EQUAL_PTR(g_a, ex.claim_fill());  // the freed buffer goes back to the parser
  const auto newest = ex.take_newest();         // and b, handed off earlier, is still next up
  TEST_ASSERT_EQUAL_PTR(g_b, newest.buffer);
  TEST_ASSERT_EQUAL_size_t(2, newest.size);
}

static void test_ready_frame_is_taken_once(void) {
  Exchange ex;
  opened(ex);
  ex.hand_off(3);
  const auto frame = ex.take_newest();
  TEST_ASSERT_NOT_NULL(frame.buffer);
  TEST_ASSERT_NULL(ex.take_newest().buffer);
}

static void test_close_frees_idle_buffers_and_takes_them_back(void) {
  Exchange ex;
  opened(ex);
  ex.hand_off(1);  // a Ready, parser on b
  TEST_ASSERT_FALSE(ex.release_idle());
  TEST_ASSERT_NULL(ex.fill_buffer());
  TEST_ASSERT_NULL(ex.take_newest().buffer);  // the Ready frame is discarded with the stream
  TEST_ASSERT_NULL(ex.claim_fill());          // no buffer is left to claim
  TEST_ASSERT_FALSE(ex.any_decoding());
}

static void test_close_that_times_out_strands_the_decoding_buffer(void) {
  Exchange ex;
  opened(ex);
  ex.hand_off(1);
  const auto frame = ex.take_newest();  // core1 mid-decode
  TEST_ASSERT_TRUE(ex.release_idle());  // still decoding: the caller keeps retrying, then gives up
  TEST_ASSERT_TRUE(ex.release_idle());
  TEST_ASSERT_TRUE(ex.any_decoding());  // camera_stream_open() refuses to reuse buffers now
  TEST_ASSERT_NULL(ex.fill_buffer());
  ex.finish(frame.slot);  // core1 comes back eventually
  TEST_ASSERT_FALSE(ex.any_decoding());
  TEST_ASSERT_FALSE(ex.release_idle());
}

static void test_sequence_keeps_counting_across_a_reopen(void) {
  // open() does not reset the sequence, so newest-wins holds across the stream boundary.
  Exchange ex;
  opened(ex);
  ex.hand_off(1);
  ex.release_idle();
  opened(ex);
  ex.hand_off(2);
  ex.hand_off(3);
  TEST_ASSERT_EQUAL_size_t(3, ex.take_newest().size);
}

static void test_reopen_starts_both_buffers_free(void) {
  Exchange ex;
  opened(ex);
  ex.hand_off(1);
  ex.release_idle();
  uint8_t c[4];
  uint8_t d[4];
  ex.open(c, d);
  TEST_ASSERT_EQUAL_PTR(c, ex.claim_fill());
  TEST_ASSERT_NULL(ex.take_newest().buffer);
}

static void test_every_transition_holds_the_lock_and_wake_does_not(void) {
  Exchange ex;
  opened(ex);
  ex.hand_off(1);
  ex.hand_off(2);
  const auto frame = ex.take_newest();
  ex.finish(frame.slot);
  ex.any_decoding();
  ex.release_idle();
  TEST_ASSERT_EQUAL_INT(0, ex.port().depth);
  TEST_ASSERT_EQUAL_INT(2, ex.port().wakes);
  TEST_ASSERT_EQUAL_INT(0, ex.port().wakes_with_lock_held);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_first_claim_takes_buffer_a);
  RUN_TEST(test_claim_when_already_filling_returns_null);
  RUN_TEST(test_hand_off_moves_parser_to_other_buffer_and_wakes_core1);
  RUN_TEST(test_nothing_ready_takes_nothing);
  RUN_TEST(test_newest_wins_and_superseded_ready_frame_counts_as_dropped);
  RUN_TEST(test_fill_while_decoding_leaves_the_decoding_buffer_alone);
  RUN_TEST(test_no_slot_available_until_core1_finishes);
  RUN_TEST(test_ready_frame_is_taken_once);
  RUN_TEST(test_close_frees_idle_buffers_and_takes_them_back);
  RUN_TEST(test_close_that_times_out_strands_the_decoding_buffer);
  RUN_TEST(test_sequence_keeps_counting_across_a_reopen);
  RUN_TEST(test_reopen_starts_both_buffers_free);
  RUN_TEST(test_every_transition_holds_the_lock_and_wake_does_not);
  return UNITY_END();
}
