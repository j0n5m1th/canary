#pragma once

#include <cstddef>
#include "nothrow_new.h"

#include "lvgl.h"

// Base class for an object that should live in LVGL's memory pool (LV_MEM_SIZE) instead of
// the C heap.
//
// Why: the C heap that `new` draws from is tiny on the AMOLED164 -- everything between the end of
// .bss and the end of SRAM, about 3.6 KB (see CLAUDE.md and scripts/report-memory.py), and every
// widget the page manager builds is a `new`. A Selectable is 1 KB for its state alone (the
// 16 x 32-byte option list) plus ~0.1 KB for its card, and its picker ~0.25 KB while open, against a
// largest other widget of ~0.3 KB; two of them next to a few ordinary widgets would not fit the C
// heap. LVGL's pool already carries the page's whole object tree (and has room: tens of KB free on
// the heaviest pages), and the selectable's objects are created and destroyed with that tree.
//
// An object of a derived class made with `new` comes from lv_malloc() and goes back with lv_free();
// objects on the stack or inside another object are unaffected. A plain `new` handles pool exhaustion
// the way LVGL does for its own objects (LV_ASSERT_MALLOC); `new (kNoThrow)` returns null.
struct LVPoolAllocated {
  static void *operator new(std::size_t size) {
    void *memory = lv_malloc(size);
    LV_ASSERT_MALLOC(memory);
    return memory;
  }

  static void *operator new(std::size_t size, const NoThrow &) noexcept {
    return lv_malloc(size);
  }

  static void operator delete(void *memory) {
    lv_free(memory);
  }

  static void operator delete(void *memory, const NoThrow &) noexcept {
    lv_free(memory);
  }
};
