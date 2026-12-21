#pragma once

#include <stddef.h>
#include <string.h>

// The one bounded string copy: at most dst_size - 1 bytes, always NUL-terminated, and a zero-size
// destination is left alone (never indexed at -1). A source longer than the buffer is cut. Header-only
// and C-compatible, so the C protocol code and the C++ glue share it. Not used in the objects that run from
// SRAM (ld/default_text_excludes.incl: networktables_ws.c, nt4_topics.c, page_manager.cpp,
// nt4_swerve_chassis.cpp): inlined there it cost 192 B of headroom, so they keep their strncpy pairs.

// Copies the first src_len bytes of src (which need not be NUL-terminated, e.g. a wire payload).
static inline void cstr_copy_n(char *dst, size_t dst_size, const char *src, size_t src_len) {
  if (dst_size == 0) {
    return;
  }
  const size_t n = src_len < dst_size - 1 ? src_len : dst_size - 1;
  memcpy(dst, src, n);
  dst[n] = '\0';
}

// Copies the NUL-terminated string src.
static inline void cstr_copy(char *dst, size_t dst_size, const char *src) {
  cstr_copy_n(dst, dst_size, src, strlen(src));
}
