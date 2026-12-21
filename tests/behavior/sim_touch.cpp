// The simulated FT3168 behind the real driver: see tests/fakes/touch/hardware/i2c.h. A register file
// holding one finger, answering exactly the transfers ft3168_touch.cpp makes.

#include "hardware/i2c.h"

#include <cstring>

#include "sim_touch.h"

i2c_inst_t g_fake_i2c1 = {};

namespace {

bool s_down = false;
int32_t s_x = 0;
int32_t s_y = 0;
uint8_t s_pending_reg = 0;
int s_fail_reads = 0;

uint8_t read_reg(uint8_t reg) {
  switch (reg) {
    case 0xA0:
      return 0x03;  // device id
    case 0x02:
      return s_down ? 1 : 0;  // finger count
    case 0x03:
      return static_cast<uint8_t>((s_x >> 8) & 0x0F);
    case 0x04:
      return static_cast<uint8_t>(s_x & 0xFF);
    case 0x05:
      return static_cast<uint8_t>((s_y >> 8) & 0x0F);
    case 0x06:
      return static_cast<uint8_t>(s_y & 0xFF);
    default:
      return 0;
  }
}

}  // namespace

namespace sim_touch {
void set_finger(bool down, int32_t x, int32_t y) {
  s_down = down;
  s_x = x;
  s_y = y;
}
void fail_next_reads(int count) {
  s_fail_reads = count;
}
}  // namespace sim_touch

int i2c_write_timeout_us(i2c_inst_t *, uint8_t, const uint8_t *src, size_t len, bool, uint) {
  if (len == 1) {
    s_pending_reg = src[0];  // a register address for the read that follows
  }
  return static_cast<int>(len);  // a two-byte register write (power mode) needs no model
}

int i2c_read_timeout_us(i2c_inst_t *, uint8_t, uint8_t *dst, size_t len, bool, uint) {
  if (s_fail_reads > 0) {
    --s_fail_reads;
    return -1;  // a NACK, as the real controller gives now and then
  }
  for (size_t i = 0; i < len; ++i) {
    dst[i] = read_reg(static_cast<uint8_t>(s_pending_reg + i));
  }
  return static_cast<int>(len);
}
