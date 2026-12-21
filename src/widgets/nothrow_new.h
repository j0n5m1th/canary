#pragma once

#include <cstddef>
#include <new>

// `new (kNoThrow) T(...)` is null when the allocation fails, where a plain `new` would run the
// constructor on null. Not `new (std::nothrow)`: this toolchain's libstdc++ builds that with a
// try/catch and links the whole exception unwinder (about 4 KB of SRAM) into the firmware. The
// Pico SDK's operator new is a bare malloc (no exceptions), so calling it gives the null.
struct NoThrow {};
inline constexpr NoThrow kNoThrow{};

inline void *operator new(std::size_t size, const NoThrow &) noexcept {
  void *memory = ::operator new(size);
#if defined(__GNUC__) && !defined(__EMSCRIPTEN__)
  // Hides the result from the optimizer, which knows a plain operator new never returns null and
  // would otherwise delete the caller's null check.
  __asm__("" : "+r"(memory));
#endif
  return memory;
}

// The matching deallocation form (what a compiler wants for a constructor that throws; none do here).
inline void operator delete(void *memory, const NoThrow &) noexcept {
  ::operator delete(memory);
}
