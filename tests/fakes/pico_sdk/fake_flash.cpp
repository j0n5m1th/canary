#include "fake_flash.h"

#include <cstring>

#include "hardware/flash.h"
#include "hardware/watchdog.h"
#include "pico/flash.h"

namespace {
uint8_t s_flash[FAKE_FLASH_BYTES];
uint8_t s_jedec_capacity = 0x18;
int s_fail_at = -1;
int s_ops = 0;
bool s_current_op_fails = false;
unsigned s_erases = 0;
unsigned s_programs = 0;
unsigned s_violations = 0;

bool begin_op() {
  s_current_op_fails = (s_fail_at >= 0 && s_ops == s_fail_at);
  ++s_ops;
  return !s_current_op_fails;
}
}  // namespace

fake_watchdog_hw_t fake_watchdog_registers = {};
bool fake_watchdog_caused_reboot = false;

extern "C" {

const uint8_t *fake_flash_base(void) {
  return s_flash;
}

void fake_flash_reset(void) {
  std::memset(s_flash, 0xFF, sizeof(s_flash));
  s_jedec_capacity = 0x18;
  s_fail_at = -1;
  s_ops = 0;
  s_current_op_fails = false;
  s_erases = s_programs = s_violations = 0;
  std::memset(&fake_watchdog_registers, 0, sizeof(fake_watchdog_registers));
  fake_watchdog_caused_reboot = false;
}

void fake_flash_set_jedec_capacity(uint8_t code) {
  s_jedec_capacity = code;
}
void fake_flash_fail_op_number(int n) {
  s_fail_at = n < 0 ? -1 : s_ops + n;
}
unsigned fake_flash_erase_count(void) {
  return s_erases;
}
unsigned fake_flash_program_count(void) {
  return s_programs;
}
unsigned fake_flash_rule_violations(void) {
  return s_violations;
}

void flash_range_erase(uint32_t offs, size_t count) {
  if (!begin_op()) {
    return;
  }
  if (offs % 4096u != 0 || count % 4096u != 0 || offs + count > FAKE_FLASH_BYTES) {
    ++s_violations;
    return;
  }
  std::memset(s_flash + offs, 0xFF, count);
  ++s_erases;
}

void flash_range_program(uint32_t offs, const uint8_t *data, size_t count) {
  if (!begin_op()) {
    return;
  }
  if (offs % 256u != 0 || count % 256u != 0 || offs + count > FAKE_FLASH_BYTES) {
    ++s_violations;
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    if ((s_flash[offs + i] & data[i]) != data[i]) {
      ++s_violations;  // a program can only clear bits
    }
    s_flash[offs + i] &= data[i];
  }
  ++s_programs;
}

void flash_do_cmd(const uint8_t *tx, uint8_t *rx, size_t count) {
  (void)tx;
  std::memset(rx, 0, count);
  if (count >= 4) {
    rx[3] = s_jedec_capacity;
  }
}

int flash_safe_execute(fake_flash_safe_fn func, void *param, uint32_t) {
  func(param);
  const bool failed = s_current_op_fails;
  s_current_op_fails = false;
  return failed ? -1 : PICO_OK;
}
}
