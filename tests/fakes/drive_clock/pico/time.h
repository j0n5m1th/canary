#pragma once

// Test-only stand-in for the Pico SDK's pico/time.h with a HAND-DRIVEN clock,
// for test_scripted_drive (tests/drive/): unlike tests/fakes/pico/time.h, whose
// clock creeps forward 1 ms per call, time here moves only when the test sets
// g_drive_clock_us, so every poll-rate limiter (src/poll_rate_limiter.h,
// the swerve/field redraw limits) sees exactly the scripted time. Found before
// tests/fakes/pico/time.h only because that target lists this directory first.
//
// Same two-function surface as the other fake: it is all the code under test uses.

#include <cstdint>

using absolute_time_t = uint64_t;

// Defined by tests/fakes/fake_nt4_real_table.cpp.
extern uint64_t g_drive_clock_us;

inline absolute_time_t get_absolute_time() {
  return g_drive_clock_us;
}

inline uint32_t to_ms_since_boot(absolute_time_t t) {
  return static_cast<uint32_t>(t / 1000);
}
