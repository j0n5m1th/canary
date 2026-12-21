#include "diagnostics/loop_profile.h"

#include <stdio.h>

#include "pico/stdlib.h"
#include "hardware/structs/xip.h"

#include "camera/camera_stream.h"
#include "debug_log.h"
#include "diagnostics/memory_watermarks.h"
#include "stack_watermark.h"

#if CANARY_LOOP_PROFILE
static const char *const kProfStageNames[kProfStageCount] = {
    "replay", "usb",     "svc",    "nt4", "cpages", "bootsel",
    "board",  "pagemgr", "dpower", "lvgl"};  // "cpages" covers page_loader_poll() + camera_pages_poll()
uint64_t g_loop_prof_us[kProfStageCount];
uint32_t g_loop_prof_t;
#endif

#if CANARY_STACK_WATERMARK
extern "C" {
extern uint32_t __StackLimit;
extern uint32_t __StackTop;
}

static constexpr size_t kStackGuardReserveBytes = 32;
static bool s_main_stack_watermark_seeded = false;
static size_t s_main_stack_peak_bytes = 0;

void loop_stats_seed_main_stack(uintptr_t current_sp) {
  uint32_t *const stack_begin = reinterpret_cast<uint32_t *>(
      reinterpret_cast<uintptr_t>(&__StackLimit) + kStackGuardReserveBytes);
  uint32_t *const stack_top = &__StackTop;
  if (current_sp > reinterpret_cast<uintptr_t>(stack_begin) + kStackGuardReserveBytes &&
      current_sp <= reinterpret_cast<uintptr_t>(stack_top)) {
    const uintptr_t seed_end = current_sp - kStackGuardReserveBytes;
    stack_watermark_seed(stack_begin, reinterpret_cast<uint32_t *>(seed_end));
    s_main_stack_watermark_seeded = true;
  }
}
#endif

void loop_stats_begin(void) {
  // The XIP flash-cache counters count from here. The misses are reported
  // alongside the loop rate: they're what made the loop rate depend on
  // code layout before the hot code moved to RAM (see
  // ld/default_text_excludes.incl), so a jump in them is the first sign
  // that some new hot code is running from flash. Write-to-clear.
  xip_ctrl_hw->ctr_hit = 0;
  xip_ctrl_hw->ctr_acc = 0;
}

void loop_stats_report(uint32_t window_ms, uint32_t iters) {
  const uint32_t xip_hits = xip_ctrl_hw->ctr_hit;
  const uint32_t xip_accesses = xip_ctrl_hw->ctr_acc;
  xip_ctrl_hw->ctr_hit = 0;
  xip_ctrl_hw->ctr_acc = 0;
  memory_watermarks_log_loop_line(
      (unsigned long)((uint64_t)iters * 1000 / window_ms),
      (unsigned long)((uint64_t)(xip_accesses - xip_hits) * 1000 / window_ms));
#if CANARY_STACK_WATERMARK
  if (s_main_stack_watermark_seeded) {
    const uint32_t *const main_stack_begin = reinterpret_cast<const uint32_t *>(
        reinterpret_cast<uintptr_t>(&__StackLimit) + kStackGuardReserveBytes);
    const uint32_t *const main_stack_top = &__StackTop;
    const size_t main_stack_used = stack_watermark_used_bytes(main_stack_begin, main_stack_top);
    if (main_stack_used > s_main_stack_peak_bytes) {
      s_main_stack_peak_bytes = main_stack_used;
    }
    const uint32_t camera_stack_used = camera_stream_core1_stack_peak_bytes();
    const size_t main_stack_size = (size_t)(main_stack_top - main_stack_begin) * sizeof(uint32_t);
    if (camera_stack_used != 0) {
      debug_log_trace_linef("[stack] core0=%lu/%lu core1.camera=%lu/%lu bytes",
                            (unsigned long)s_main_stack_peak_bytes, (unsigned long)main_stack_size,
                            (unsigned long)camera_stack_used,
                            (unsigned long)camera_stream_core1_stack_size_bytes());
    } else {
      debug_log_trace_linef("[stack] core0=%lu/%lu bytes core1.camera=unmeasured",
                            (unsigned long)s_main_stack_peak_bytes, (unsigned long)main_stack_size);
    }
  } else {
    debug_log_trace_linef("[stack] core0=unavailable");
  }
#endif
#if CANARY_LOOP_PROFILE
  // Average per-iteration cost of each stage, in hundredths of a us
  // (e.g. "nt4=153" = 1.53us).
  char prof_line[180];
  size_t prof_len = (size_t)snprintf(prof_line, sizeof(prof_line), "[prof] cus/iter");
  for (int stage = 0; stage < kProfStageCount; ++stage) {
    const unsigned long cus = iters > 0 ? (unsigned long)(g_loop_prof_us[stage] * 100 / iters) : 0;
    if (prof_len < sizeof(prof_line)) {
      prof_len += (size_t)snprintf(prof_line + prof_len, sizeof(prof_line) - prof_len, " %s=%lu",
                                   kProfStageNames[stage], cus);
    }
    g_loop_prof_us[stage] = 0;
  }
  debug_log_trace_linef("%s", prof_line);
#endif
}
