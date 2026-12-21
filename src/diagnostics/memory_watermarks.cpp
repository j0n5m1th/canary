#include "memory_watermarks.h"

#include <malloc.h>
#include <stdint.h>
#include <unistd.h>

#include "debug_log.h"
#include "lvgl.h"

// The end of what sbrk() may hand out (pico_standard_link's linker script; _sbrk() in
// pico_clib_interface refuses to go past it).
extern "C" char __StackLimit;

void memory_watermarks_log_loop_line(unsigned long iters_per_s, unsigned long xip_misses_per_s) {
  // Free C heap: what malloc still holds free, plus the part of the heap sbrk() has not
  // claimed yet. (mallinfo()'s fordblks is the free list only.)
  static uint32_t s_heap_min = UINT32_MAX;

  const uint32_t unclaimed = static_cast<uint32_t>(&__StackLimit - static_cast<char *>(sbrk(0)));
  const uint32_t heap_free = unclaimed + static_cast<uint32_t>(mallinfo().fordblks);
  if (heap_free < s_heap_min) {
    s_heap_min = heap_free;
  }

  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  const uint32_t lv_max_pct =
      mon.total_size != 0
          ? static_cast<uint32_t>(static_cast<uint64_t>(mon.max_used) * 100 / mon.total_size)
          : 0;

  debug_log_trace_linef("[main] loop: %lu iters/s, %lu XIP misses/s heapmin=%lu lvmax=%lu%%",
                        iters_per_s, xip_misses_per_s, static_cast<unsigned long>(s_heap_min),
                        static_cast<unsigned long>(lv_max_pct));
}
