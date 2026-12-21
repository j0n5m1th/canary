// BEHAVIOR: DISP-023 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include "drivers/amoled164/co5300_pixel_ops.h"

extern "C" {
#include "unity.h"
}

void setUp(void) {}
void tearDown(void) {}

namespace {

using co5300::StripBufferPair;

void test_first_flush_has_no_transfer_in_flight(void) {
  StripBufferPair buffers;
  TEST_ASSERT_EQUAL_INT(StripBufferPair::kNone, buffers.in_flight());
  TEST_ASSERT_EQUAL_INT(0, buffers.copy_target());
}

void test_buffers_alternate_per_started_transfer(void) {
  StripBufferPair buffers;
  for (int strip = 0; strip < 7; ++strip) {
    TEST_ASSERT_EQUAL_INT(strip % 2, buffers.copy_target());
    buffers.started();
    TEST_ASSERT_EQUAL_INT(strip % 2, buffers.in_flight());
    buffers.finished();
  }
}

// The flush discipline: copy into copy_target() while the previous transfer may still be running,
// then wait for it (finished()) before starting this one. The copy target is never in flight.
void test_copy_target_is_never_the_buffer_in_flight(void) {
  StripBufferPair buffers;
  for (int strip = 0; strip < 20; ++strip) {
    TEST_ASSERT_TRUE(buffers.copy_target() != buffers.in_flight());
    if (strip % 3 != 0) {
      buffers.finished();  // the previous transfer drained before this flush started it
    } else if (buffers.in_flight() != StripBufferPair::kNone) {
      buffers.finished();  // the wait in flush(): the bus lock, or an abort on timeout
    }
    buffers.started();
  }
}

// A transfer that never completes and is aborted (the bus-lock timeout) frees its buffer
// without disturbing the alternation.
void test_abort_clears_the_buffer_in_flight_and_keeps_alternating(void) {
  StripBufferPair buffers;
  buffers.started();   // buffer 0 in flight
  buffers.finished();  // aborted
  TEST_ASSERT_EQUAL_INT(StripBufferPair::kNone, buffers.in_flight());
  TEST_ASSERT_EQUAL_INT(1, buffers.copy_target());
  buffers.started();
  TEST_ASSERT_EQUAL_INT(1, buffers.in_flight());
  TEST_ASSERT_EQUAL_INT(0, buffers.copy_target());
}

}  // namespace

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_first_flush_has_no_transfer_in_flight);
  RUN_TEST(test_buffers_alternate_per_started_transfer);
  RUN_TEST(test_copy_target_is_never_the_buffer_in_flight);
  RUN_TEST(test_abort_clears_the_buffer_in_flight_and_keeps_alternating);
  return UNITY_END();
}
