#pragma once

// Test-only stand-in for the Pico SDK's flash, XIP, watchdog and flash_safe_execute surface, just
// enough to compile src/log_store/log_store.cpp for a HOST test (tests/log_store/test_log_store.cpp).
// The "flash" is a RAM array that obeys real NOR rules: an erase sets a 4 KiB sector to 0xFF, a
// program may only clear bits (it ANDs), and offsets and lengths must be aligned. A violation is
// counted, so a test can assert the store never breaks them. Deliberately not a general SDK shim.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FAKE_FLASH_BYTES (16u * 1024u * 1024u)

const uint8_t *fake_flash_base(void);
void fake_flash_reset(void);  // all 0xFF, counters zero, JEDEC capacity code 0x18 (16 MiB)

void fake_flash_set_jedec_capacity(uint8_t code);
// Make the Nth (0-based) erase or program from now on fail (-1: never): the SDK calls cannot
// report failure themselves, so the fake skips the operation and reports it through
// flash_safe_execute()'s return value.
void fake_flash_fail_op_number(int n);

unsigned fake_flash_erase_count(void);
unsigned fake_flash_program_count(void);
unsigned fake_flash_rule_violations(void);  // misaligned op, or a program that tried to set a bit

#ifdef __cplusplus
}
#endif
