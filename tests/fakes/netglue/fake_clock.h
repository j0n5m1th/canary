#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The one 64-bit microsecond counter behind pico/time.h. Starts at 0 (fake_lwip_reset() zeroes it).
void fake_clock_advance_ms(uint32_t ms);
void fake_clock_set_us(uint64_t us);  // for wrap-around cases near 2^32 ms
uint64_t fake_clock_now_us(void);

#ifdef __cplusplus
}
#endif
