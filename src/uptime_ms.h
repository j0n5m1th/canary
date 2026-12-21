#pragma once

#include <stdint.h>

#include "pico/time.h"

// Milliseconds since boot, from the RP2350's 64-bit microsecond timer.
// The one definition shared by the network clients, log store and camera code.
static inline uint32_t uptime_ms(void) {
  return to_ms_since_boot(get_absolute_time());
}
