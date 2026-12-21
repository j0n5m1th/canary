#pragma once

// Test-only, C-compatible stand-in for the Pico SDK's pico/time.h, driven by fake_clock.h. Time
// moves only through fake_clock_advance_ms()/fake_clock_set_us(); reading it never advances it.
// Distinct from tests/fakes/pico/time.h (C++, creeps per call), which netglue targets never see.

#include <stdbool.h>
#include <stdint.h>

#include "fake_clock.h"

typedef uint64_t absolute_time_t;

static inline absolute_time_t get_absolute_time(void) {
  return fake_clock_now_us();
}
static inline absolute_time_t make_timeout_time_ms(uint32_t ms) {
  return fake_clock_now_us() + (uint64_t)ms * 1000u;
}
static inline int64_t absolute_time_diff_us(absolute_time_t from, absolute_time_t to) {
  return (int64_t)(to - from);
}
static inline uint32_t to_ms_since_boot(absolute_time_t t) {
  return (uint32_t)(t / 1000u);
}
static inline uint64_t to_us_since_boot(absolute_time_t t) {
  return t;
}
static inline uint32_t time_us_32(void) {
  return (uint32_t)fake_clock_now_us();
}
static inline uint64_t time_us_64(void) {
  return fake_clock_now_us();
}
