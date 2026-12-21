#pragma once

// Small helpers shared by the tests of the one-shot HTTP clients (wifi_ap, hwmon, pkg_version, radio,
// systemcore_control) that run through the fake lwIP. Include after unity.h and fake_lwip.h.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "fake_clock.h"
#include "fake_lwip.h"
#include "unity.h"

static inline void http_fail_hook(const char *msg) {
  TEST_FAIL_MESSAGE(msg);
}

// Everything the client has written so far on `pcb`, NUL-terminated (consumed).
static inline size_t http_take_request(struct tcp_pcb *pcb, char *out, size_t cap) {
  const size_t n = fake_tcp_take_written(pcb, (uint8_t *)out, cap - 1);
  out[n] = '\0';
  return n;
}

// "<status_line>\r\n<headers>\r\nContent-Length: n\r\nConnection: close\r\n\r\n<body>".
static inline size_t http_response(char *out, size_t cap, const char *status_line,
                                   const char *body) {
  const int n = snprintf(out, cap,
                         "%s\r\nContent-Type: application/json\r\nContent-Length: %u\r\n"
                         "Connection: close\r\n\r\n%s",
                         status_line, (unsigned)strlen(body), body);
  TEST_ASSERT_TRUE(n > 0 && (size_t)n < cap);
  return (size_t)n;
}

// The fake world starts over (clock 0, no pcbs). The client must already have let go of its pcb.
static inline void http_world_reset(void) {
  fake_lwip_reset();
}

// Advances the clock in steps no longer than step_ms, calling poll between steps.
typedef void (*http_poll_fn)(void);
static inline void http_advance_polling(http_poll_fn poll, uint32_t total_ms, uint32_t step_ms) {
  while (total_ms > 0) {
    const uint32_t step = total_ms < step_ms ? total_ms : step_ms;
    fake_clock_advance_ms(step);
    poll();
    total_ms -= step;
  }
}

// uptime_ms() is a uint32 of milliseconds: put the clock `before_ms` ms before it wraps.
static inline void http_put_clock_before_wrap(uint32_t before_ms) {
  fake_clock_set_us((((uint64_t)1) << 32) * 1000u - (uint64_t)before_ms * 1000u);
}
