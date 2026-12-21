#include "debug_log.h"

// This file implements the functions debug_log.h turns into no-ops in a release build.
#undef debug_log_linef
#undef debug_log_trace_linef
#undef debug_log_line

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>

// Room for the "#0000000042 [0000000042] " sequence+timestamp prefix plus
// a formatted message -- message bodies are bounded to 192 bytes by every
// call site below, well clear of a
// single UDP datagram.
#define DEBUG_LOG_MESSAGE_MAX 192
#define DEBUG_LOG_LINE_MAX (DEBUG_LOG_MESSAGE_MAX + 32)

static debug_log_transport_t s_transport = NULL;
static debug_log_sink_t s_sink = NULL;
static debug_log_clock_t s_clock_fn = NULL;
static uint32_t s_seq = 0;

void debug_log_set_transport(debug_log_transport_t transport) {
  s_transport = transport;
}

void debug_log_set_sink(debug_log_sink_t sink) {
  s_sink = sink;
}

void debug_log_set_clock(debug_log_clock_t clock_fn) {
  s_clock_fn = clock_fn;
}

// Sequence-numbers and timestamps `message` into `out`, returns the
// formatted length (excluding the NUL terminator), same convention
// snprintf uses.
static size_t number_line(char *out, size_t out_size, const char *message) {
  // A line logged before the clock was installed (boot_sequence.cpp sets it
  // before anything logs; the debug_log_set_clock() contract) stamps dashes,
  // not zeros: the tripwire is visible in every consumer, and no real
  // uptime can be confused with "no clock".
  char stamp[16];
  if (s_clock_fn != NULL) {
    snprintf(stamp, sizeof(stamp), "[%010lu]", (unsigned long)s_clock_fn());
  } else {
    snprintf(stamp, sizeof(stamp), "[----------]");
  }
  const int written =
      snprintf(out, out_size, "#%010lu %s %s", (unsigned long)++s_seq, stamp, message);
  if (written < 0) {
    return 0;
  }
  return (size_t)written < out_size ? (size_t)written : out_size - 1;
}

static void emit(const char *message, debug_log_sink_t sink, int use_printf) {
  char line[DEBUG_LOG_LINE_MAX];
  const size_t len = number_line(line, sizeof(line), message);

  if (use_printf) {
    printf("%s", line);
  }
  if (s_transport != NULL) {
    s_transport(line, len);
  }
  if (sink != NULL) {
    sink(line);
  }
}

void debug_log_line(const char *line) {
  emit(line, s_sink, 1);
}

void debug_log_linef(const char *fmt, ...) {
  char message[DEBUG_LOG_MESSAGE_MAX];
  va_list args;
  va_start(args, fmt);
  vsnprintf(message, sizeof(message), fmt, args);
  va_end(args);
  debug_log_line(message);
}

void debug_log_trace_linef(const char *fmt, ...) {
  char message[DEBUG_LOG_MESSAGE_MAX];
  va_list args;
  va_start(args, fmt);
  vsnprintf(message, sizeof(message), fmt, args);
  va_end(args);
  // No printf, no sink -- see debug_log.h's comment on why this channel
  // must never touch UART.
  emit(message, NULL, 0);
}
