#include "uptime_ms.h"
#include "pico/stdlib.h"

#include "app_loop_ui.h"
#include "nt4/networktables_ws.h"
#include "boot_sequence.h"
#include "boot_trace.h"

// This file's number in a release image's boot-trace codes (see boot_trace.h).
#define BOOT_TRACE_FILE_ID 3
#include "debug_log.h"
#include "debug_log_udp.h"
#include "diagnostics/pc_sample.h"
#include "network/usb_netif.h"
#include "diagnostics/loop_profile.h"
#include "systemcore_clients/systemcore_clients.h"

// A main-loop iteration at or above this many ms gets a trace line (a stall starves nt4_poll()).
// 50 ms is ~1.5x LV_DEF_REFR_PERIOD (33 ms). Compile-time, not an NT4 topic: not worth a slot.
#ifndef MAIN_LOOP_STALL_THRESHOLD_MS
#define MAIN_LOOP_STALL_THRESHOLD_MS 50
#endif

int64_t alarm_callback(alarm_id_t /*id*/, void * /*user_data*/) {
  return 0;
}

static uint32_t lvgl_tick() {
  return uptime_ms();
}

// Registered with debug_log_set_clock() by boot_network(); needs no lwIP/tusb, so it is live
// before the USB/network stack comes up.
static uint32_t debug_log_clock() {
  return uptime_ms();
}

int main() {
#if CANARY_STACK_WATERMARK
  uintptr_t current_sp = 0;
  __asm volatile("mrs %0, msp" : "=r"(current_sp));
  loop_stats_seed_main_stack(current_sp);
#endif
  boot_network(debug_log_clock, lvgl_tick);
  boot_ui_and_clients(lvgl_tick);

  boot_trace_mark("main loop entered");
  boot_trace_main_loop_started();

#if CANARY_UDP_LOG
  uint32_t next_boot_trace_dump_ms = 0;
  size_t boot_trace_dump_index = 0;
#endif

  // Loop-rate diagnostic: iterations/sec, reported once a second over the UDP trace log. Just an
  // increment per iteration, no timer reads, so it does not distort what it measures.
  uint32_t loop_stat_window_start_ms = uptime_ms();
  uint32_t loop_stat_iters = 0;
  loop_stats_begin();
  pc_sample_init();

  while (true) {
    pc_sample_poll();
    const uint32_t iter_start_ms = uptime_ms();
#if CANARY_LOOP_PROFILE
    g_loop_prof_t = time_us_32();
#endif

#if CANARY_UDP_LOG
    // Early-boot timeline replay (boot_trace.h): re-emitted every 30 s, so a listener that shows
    // up late still gets the history. One line per pass, only while the UDP queue is idle, or the
    // burst overruns it and most lines are dropped.
    if (boot_trace_dump_index < boot_trace_line_count() && debug_log_udp_queue_idle()) {
      // Trace channel (UDP only), never debug_log_line(): see
      // docs/internals/gotchas.md#debug_log_linef-is-8-msline.
      char line[128];
      boot_trace_line(boot_trace_dump_index, line, sizeof(line));
      if (line[0] != '\0') {
        debug_log_trace_linef("%s", line);
      }
      ++boot_trace_dump_index;
    } else if (static_cast<int32_t>(iter_start_ms - next_boot_trace_dump_ms) >= 0) {
      next_boot_trace_dump_ms = iter_start_ms + 30000;
      boot_trace_dump_index = 0;
    }
#endif
    LOOP_PROFILE_MARK(kProfTraceReplay);

    canary_usb_task();
    transmit_queued_frames();
    debug_log_udp_drain();
    LOOP_PROFILE_MARK(kProfUsb);
    boot_trace_mark("loop: service_traffic");
    service_traffic();
    LOOP_PROFILE_MARK(kProfServiceTraffic);
    boot_trace_mark("loop: nt4_poll");
    nt4_poll();
    LOOP_PROFILE_MARK(kProfNt4Poll);
    // The Hub client and the HTTP status clients of the Systemcore, in the order
    // systemcore_clients.h lists them.
    boot_trace_mark("loop: systemcore_clients_poll");
    systemcore_clients::poll();
    // The order-critical slice, single-sourced in src/app_loop_ui.cpp: the behavior sim
    // (tests/behavior/sim_board.cpp) drives the same function.
    const uint32_t lvgl_start_ms = app_loop_ui_step(uptime_ms());
    const uint32_t iter_end_ms = uptime_ms();

    // Attributes a stall to rendering vs. everything else (see MAIN_LOOP_STALL_THRESHOLD_MS).
    const uint32_t total_ms = iter_end_ms - iter_start_ms;
    if (total_ms >= MAIN_LOOP_STALL_THRESHOLD_MS) {
      const uint32_t lvgl_ms = iter_end_ms - lvgl_start_ms;
      debug_log_trace_linef("[main] loop stall: total=%lums lvgl=%lums other=%lums",
                            (unsigned long)total_ms, (unsigned long)lvgl_ms,
                            (unsigned long)(total_ms - lvgl_ms));
    }

    // Once-per-second loop-rate report (see the counters' declaration).
    ++loop_stat_iters;
    if (iter_end_ms - loop_stat_window_start_ms >= 1000) {
      loop_stats_report(iter_end_ms - loop_stat_window_start_ms, loop_stat_iters);
      loop_stat_window_start_ms = iter_end_ms;
      loop_stat_iters = 0;
    }
  }

  return 0;
}
