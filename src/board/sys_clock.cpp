#include "board/sys_clock.h"

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/structs/qmi.h"
#include "hardware/sync.h"
#include "hardware/vreg.h"

static void __no_inline_not_in_flash_func(set_flash_clock_divider)(uint32_t divider) {
  uint32_t timing = qmi_hw->m[0].timing;
  timing &= ~QMI_M0_TIMING_CLKDIV_BITS;
  timing |= divider << QMI_M0_TIMING_CLKDIV_LSB;
  qmi_hw->m[0].timing = timing;
  __dsb();
  __isb();
}

void apply_sys_clock_non_stock(void) {
  if (CANARY_SYS_CLK_KHZ > 150000) {
    vreg_set_voltage(CANARY_SYS_CLK_KHZ > 266000 ? VREG_VOLTAGE_1_30 : VREG_VOLTAGE_1_15);
    busy_wait_us(1000);
    // Flash clock at most ~75 MHz, what the boot ROM runs it at by default.
    set_flash_clock_divider((CANARY_SYS_CLK_KHZ + 75000 - 1) / 75000);
  }
  set_sys_clock_khz(CANARY_SYS_CLK_KHZ, true);
}
