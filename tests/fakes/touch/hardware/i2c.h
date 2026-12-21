#pragma once

// Test-only stand-in for the Pico SDK's hardware/i2c.h, for tests/behavior/: just enough surface
// for the REAL src/drivers/amoled164/ft3168_touch.cpp to run on the host. The register file behind
// it is a simulated FT3168 (tests/behavior/sim_touch.h): a finger count and one finger's X/Y.
// Never linked into the firmware.

#include <cstddef>
#include <cstdint>

using uint = unsigned int;

struct i2c_inst_t {
  int unused;
};
extern i2c_inst_t g_fake_i2c1;
#define i2c1 (&g_fake_i2c1)

constexpr int PICO_ERROR_TIMEOUT = -3;

// The simulated controller; defined by tests/behavior/sim_touch.cpp.
int i2c_write_timeout_us(i2c_inst_t *i2c, uint8_t addr, const uint8_t *src, size_t len, bool nostop,
                         uint timeout_us);
int i2c_read_timeout_us(i2c_inst_t *i2c, uint8_t addr, uint8_t *dst, size_t len, bool nostop,
                        uint timeout_us);
