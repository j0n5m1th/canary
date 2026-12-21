#pragma once

// Low-water marks of the two memory pools, for the once-per-second `loop:` debug line.
//
// On this firmware the C heap (every new / malloc / lwIP mem_malloc) IS the main-SRAM headroom
// scripts/report-memory.py reports, and LVGL has its own fixed pool (LV_MEM_SIZE). Neither has
// any runtime visibility otherwise, and a static report cannot show how close a real session
// (a page with four selectables and a 16-row picker open, the camera page) came to the edge.
//
// memory_watermarks_log_loop_line() takes both samples, keeps the lowest free heap and the
// highest LVGL pool use seen so far, and writes the main loop's once-per-second report line on
// the trace channel (UDP only):
//   [main] loop: <iters> iters/s, <misses> XIP misses/s heapmin=NNNN lvmax=NN%
// (the line lives here, not in the main loop's file, so its formatting and buffers stay out of the
// SRAM-resident main loop). Call it ONCE A SECOND: it walks the malloc free list and LVGL's pool
// (a few hundred blocks), which is nothing at 1 Hz and far too much per iteration. Because it
// samples, a spike shorter than the call interval can be missed; the heap figure is a lower bound
// on the true minimum.
//
//   heapmin  lowest FREE C heap in bytes (unclaimed space up to the stack limit plus the free
//            blocks malloc already holds). If it reaches 0, the next new/malloc returns null.
//   lvmax    highest LVGL pool use as a percentage of LV_MEM_SIZE (lv_mem_monitor()'s max_used,
//            which LVGL itself tracks at every allocation, so it does not depend on the sample).
//
// Lives in its own flash-resident translation unit (NOT in ld/default_text_excludes.incl): it
// runs once a second and must not cost main-SRAM.
void memory_watermarks_log_loop_line(unsigned long iters_per_s, unsigned long xip_misses_per_s);
