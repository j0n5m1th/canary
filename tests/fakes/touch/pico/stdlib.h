#pragma once

// Test-only stand-in for the Pico SDK's pico/stdlib.h (see touch/hardware/i2c.h): the one call the
// FT3168 driver makes. The simulated clock is hand-driven, so a "sleep" is a no-op.

#include <cstdint>

inline void sleep_ms(uint32_t) {}
