#pragma once

#include <stdint.h>

// The boot sequence, split in two so main() reads as an init list and a loop. Both run once, from
// flash: this unit is not in ld/default_text_excludes.incl, which would put cold code in SRAM.
// `debug_log_clock` and `lvgl_tick` are the clock callbacks to register; they stay in the
// SRAM-resident main.cpp because they run on every log line and every LVGL tick.

// Clocks, boot trace, the saved-logs store, USB, lwIP, the DHCP and DNS servers and the NT4
// client's first server address: everything up to the board and the display.
void boot_network(uint32_t (*debug_log_clock)(), uint32_t (*lvgl_tick)());

// The board, LVGL, the page system and every polled client, up to the point the loop can run --
// including the cross-module registrations the loop needs (the log_fetch camera-busy probe into
// the page manager), so main() holds only its own diagnostics after this returns.
void boot_ui_and_clients(uint32_t (*lvgl_tick)());
