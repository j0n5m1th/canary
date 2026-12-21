#pragma once

#include <stddef.h>
#include <stdint.h>

// Per-stage main-loop profiler: accumulates how long each stage of the
// main loop takes (time_us_32() deltas -- individually 1us-coarse, but
// averaged over the tens of thousands of iterations in each 1 s window the
// rounding washes out) and reports the average microseconds per iteration
// for each stage alongside the once-per-second "loop: N iters/s" line.
// Answers "where does an iteration's time go", which the iteration rate
// and the stall line alone can't. Off by default: the timer reads it adds
// (~11 per iteration) are themselves a small per-iteration cost.
#ifndef CANARY_LOOP_PROFILE
#define CANARY_LOOP_PROFILE 0
#endif

#ifndef CANARY_STACK_WATERMARK
#define CANARY_STACK_WATERMARK 0
#endif

#if CANARY_LOOP_PROFILE
#include "pico/time.h"

enum LoopProfileStage {
  kProfTraceReplay,
  kProfUsb,
  kProfServiceTraffic,
  kProfNt4Poll,
  kProfCustomPages,
  kProfBootsel,
  kProfBoardAndNav,
  kProfPageManager,
  kProfDisplayPower,
  kProfLvgl,
  kProfStageCount
};
extern uint64_t g_loop_prof_us[kProfStageCount];
// The timestamp of the previous mark. A global rather than a caller local because the marks
// span two files now (src/main.cpp and src/app_loop_ui.cpp), and each must still charge the
// time since the previous one.
extern uint32_t g_loop_prof_t;
// Charges the time since the previous mark to `stage`.
#define LOOP_PROFILE_MARK(stage)                       \
  do {                                                 \
    const uint32_t prof_now = time_us_32();            \
    g_loop_prof_us[stage] += prof_now - g_loop_prof_t; \
    g_loop_prof_t = prof_now;                          \
  } while (0)
#else
#define LOOP_PROFILE_MARK(stage) ((void)0)
#endif

// The main loop's once-per-second statistics. Flash-resident (not in ld/default_text_excludes.incl):
// the loop calls these once at start and once a second, never per iteration.

// Zeroes the XIP flash-cache counters, which the report below reads. Call just before the loop.
void loop_stats_begin(void);

// Reports the window that just ended: the loop rate and XIP misses ("loop:" line), then the stack
// and per-stage lines when those options are on. `iters` is the iterations in `window_ms`.
void loop_stats_report(uint32_t window_ms, uint32_t iters);

#if CANARY_STACK_WATERMARK
// Seeds the main stack below `current_sp` (read in main()) so the report can measure its peak use.
void loop_stats_seed_main_stack(uintptr_t current_sp);
#endif
