#include "fake_clock.h"

static uint64_t s_now_us;

void fake_clock_advance_ms(uint32_t ms) {
  s_now_us += (uint64_t)ms * 1000u;
}

void fake_clock_set_us(uint64_t us) {
  s_now_us = us;
}

uint64_t fake_clock_now_us(void) {
  return s_now_us;
}
