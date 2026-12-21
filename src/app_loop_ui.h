#pragma once

#include <cstdint>

// The order-critical slice of one main-loop iteration, shared by src/main.cpp and the behavior
// sim (tests/behavior/sim_board.cpp) so that order is single-sourced code, not a hand-copied
// list: the sim drives this exact function, and tests/scripts/test_sim_loop_order.py enforces
// the wiring.
//
// The slice runs from page-loader polling through rendering: the page loader and camera
// discovery, the bootsel trigger, the accent and render-orientation feeds, the board gesture
// into the gesture router, the System menu, the diagnostics exit, the page manager, the
// display-power feed, and LVGL last.
//
// `now_ms` is the caller's uptime_ms() reading: the one value replaces src/main.cpp's repeated
// uptime_ms() reads for the timestamped polls (they were a same-ms-granularity detail).
// Returns the uptime_ms() taken immediately BEFORE lv_timer_handler(), which src/main.cpp needs
// for its stall attribution (lvgl_ms).
uint32_t app_loop_ui_step(uint32_t now_ms);
