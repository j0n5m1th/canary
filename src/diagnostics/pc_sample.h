#pragma once

// PC-sampling profiler: answers "which code is the CPU actually running",
// including inside interrupt handlers, which the per-stage main-loop
// profiler (CANARY_LOOP_PROFILE) can't see. A timer alarm interrupt at the highest priority records the
// interrupted program counter PC_SAMPLE_RATE_HZ times a second. When the
// buffer is full the main loop sends it as "[pcs] <round> <line> <pc>..."
// trace lines (paced on an idle UDP queue, like the boot-trace replay) and
// then starts a new round; sampling stops during the dump, so the dump
// doesn't profile itself. scripts/dev/pc-profile.py turns a captured log into
// hot functions and object files. That's how ld/default_text_excludes.incl
// was chosen. Off by default: the buffer is 32 KB of RAM.
#ifndef CANARY_PC_SAMPLE
#define CANARY_PC_SAMPLE 0
#endif

#if CANARY_PC_SAMPLE
// Claims a timer alarm, starts the first round. Once, before the main loop.
void pc_sample_init(void);
// Once per main-loop iteration: sends one line of a full buffer. Placed in SRAM individually
// (pc_sample.cpp is not in ld/default_text_excludes.incl) because it runs every iteration.
void pc_sample_poll(void);
#else
static inline void pc_sample_init(void) {}
static inline void pc_sample_poll(void) {}
#endif
