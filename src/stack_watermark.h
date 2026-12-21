#pragma once

#include <stddef.h>
#include <stdint.h>

#define STACK_WATERMARK_PATTERN UINT32_C(0xA55A3CC3)

static inline void stack_watermark_seed(uint32_t *begin, uint32_t *end) {
  while (begin < end) {
    *begin++ = STACK_WATERMARK_PATTERN;
  }
}

// Stack grows down: the first changed word marks the deepest observed use.
static inline size_t stack_watermark_used_bytes(const uint32_t *begin, const uint32_t *end) {
  const uint32_t *word = begin;
  while (word < end && *word == STACK_WATERMARK_PATTERN) {
    ++word;
  }
  return (size_t)(end - word) * sizeof(*word);
}
