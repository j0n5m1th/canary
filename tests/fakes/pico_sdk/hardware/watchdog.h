#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  uint32_t scratch[8];
} fake_watchdog_hw_t;

extern fake_watchdog_hw_t fake_watchdog_registers;
#define watchdog_hw (&fake_watchdog_registers)

// Set by a test to simulate "the previous boot ended in a watchdog reset".
extern bool fake_watchdog_caused_reboot;
static inline bool watchdog_caused_reboot(void) {
  return fake_watchdog_caused_reboot;
}
