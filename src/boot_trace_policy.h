#pragma once

#include <stdbool.h>

// The one rule about WHEN a boot_trace_mark() feeds the 4 s hardware watchdog, kept in a
// header with no hardware dependency so it is host-tested (tests/board/test_boot_trace_policy.cpp);
// boot_trace.c holds the state and does the actual watchdog_update().
//
// During boot every mark feeds it, so each boot stage gets its own allowance: only
// canary_usb_task() would otherwise feed it, the pre-loop stages do not call that between
// them, and every stage would then share a single 4 s window. Once the main loop is running,
// canary_usb_task() runs every iteration and feeds it, so marks stop feeding it: they run
// many times per iteration and a peripheral write each is pure overhead.
//
// "Started" only ever goes one way.

typedef struct {
  bool main_loop_started;
} boot_trace_feed_state_t;

static inline bool boot_trace_mark_should_feed(const boot_trace_feed_state_t *state) {
  return !state->main_loop_started;
}

static inline void boot_trace_note_main_loop_started(boot_trace_feed_state_t *state) {
  state->main_loop_started = true;
}
