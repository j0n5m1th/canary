#pragma once

// Test-only stand-in for the Pico SDK's pico/time.h -- exists so
// src/pages/page_manager.cpp and the widget classes it drags in
// (src/nt4_widgets/*.cpp, src/widgets/lv_polled_key_value.cpp) can be
// compiled and linked for a HOST test without the real arm-none-eabi Pico
// SDK. Every one of those files only ever calls get_absolute_time() and
// to_ms_since_boot() (confirmed by grep across src/nt4_widgets, src/widgets,
// and page_manager.cpp) -- never sleep_ms()/sleep_us()/alarms/timers -- so
// that's the entire surface reproduced here, deliberately not a general
// Pico SDK shim.
//
// This header is found instead of the real one only because this test
// target's include path lists tests/fakes/ before any real Pico SDK path
// (which isn't on the include path for a host build at all) -- see
// tests/CMakeLists.txt's test_page_activation_memory target.
//
// NOT used by any device/firmware build -- CMakeLists.txt (the firmware's
// own, root-level build) never sees this directory.

#include <cstdint>

using absolute_time_t = uint64_t;

// A monotonically increasing fake clock, advancing a fixed, arbitrary
// step per call rather than reading a real wall clock -- deterministic
// across runs/machines, and more than fast enough for the poll-rate-limit
// checks (see src/poll_rate_limiter.h) that are the only thing
// anything under test actually uses this for.
inline uint64_t &fake_time_us() {
  static uint64_t fake_us = 0;
  return fake_us;
}

inline absolute_time_t get_absolute_time() {
  fake_time_us() += 1000;  // +1ms per call
  return fake_time_us();
}

// For tests that need a specific amount of time to have passed (a hold timer).
inline void fake_advance_time_ms(uint32_t ms) {
  fake_time_us() += static_cast<uint64_t>(ms) * 1000;
}

inline uint32_t to_ms_since_boot(absolute_time_t t) {
  return static_cast<uint32_t>(t / 1000);
}
