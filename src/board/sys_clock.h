#pragma once

// CANARY_SYS_CLK_KHZ (CMakeLists.txt) overclocks clk_sys from the stock
// 150 MHz. It's set first thing in main(), before anything computes a divider
// from clk_sys or clk_peri (UART, I2C, the display's PIO), so those all come
// up at the new rate on their own. Two things can't: the core voltage has to
// go up before the clock does, and the flash interface divider (which the
// boot ROM set for 150 MHz, giving a 75 MHz flash clock) has to go up with it
// -- from RAM, since flash can't be read while its timing changes.
#ifndef CANARY_SYS_CLK_KHZ
#define CANARY_SYS_CLK_KHZ 150000
#endif

// Changes clk_sys to a non-stock CANARY_SYS_CLK_KHZ. Flash-resident, so only called when needed.
void apply_sys_clock_non_stock(void);

// Applies CANARY_SYS_CLK_KHZ (a no-op at the stock 150 MHz). Call before any peripheral init.
// Inline so the stock build does not pay a call (and an SRAM veneer) for nothing.
static inline void apply_sys_clock(void) {
  if (CANARY_SYS_CLK_KHZ != 150000) {
    apply_sys_clock_non_stock();
  }
}
