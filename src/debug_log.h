#pragma once

// General-purpose system debug logging -- printf (UART) plus an optional
// registered transport (this firmware wires in a UDP broadcast through
// debug_log_udp.cpp) plus up to two optional registered "sink" callbacks for
// mirroring lines somewhere else entirely (this firmware uses that to
// republish onto NT4 topics; see networktables_ws.c). Nothing in this file
// knows or cares whether NT4 is connected, or exists at all -- it's called
// during boot, network setup, and page transitions long before any NT4
// session is even attempted, and must keep working with NT4 fully absent.
//
// This module owns no lwIP/socket code itself (that would break the plain
// host build every other pure module here -- nt4_topics.c, nt4_binary_frame.c,
// etc. -- relies on; see tests/CMakeLists.txt). The actual UDP send is
// supplied by whoever calls debug_log_set_transport(), which in this
// firmware is debug_log_udp.cpp.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "release_build.h"

#ifdef __cplusplus
extern "C" {
#endif

// One already-formatted, already-newline-terminated line, handed to
// whichever transport/sink is registered. `len` excludes the NUL
// terminator (matches strlen(line)).
typedef void (*debug_log_transport_t)(const char *line, size_t len);
typedef void (*debug_log_sink_t)(const char *line);

// Registers the one live transport (this firmware: a UDP broadcast socket).
// NULL (the default, and always true in host tests, which never call this)
// means every channel still sequence-numbers as normal (and debug_log_line()
// still printfs), they just have nowhere else to send the line -- never an
// error, just fewer places watching.
void debug_log_set_transport(debug_log_transport_t transport);

// Registers the primary channel's sink (this firmware: the NT4 topic
// /Canary/DebugLog). Only the primary channel feeds a sink; the trace
// channel below never does.
void debug_log_set_sink(debug_log_sink_t sink);

// Registers the one live monotonic-clock source (this firmware:
// to_ms_since_boot(get_absolute_time()), the same call lvgl_tick() uses --
// see src/main.cpp). NULL (the default, and always true in host tests,
// which never call this) stamps every line's timestamp field as dashes --
// never an error, just no board-time correlation available, and
// deliberately distinguishable from a real uptime-0 line. The boot
// sequence installs the clock before anything logs; dashes in a capture
// past the first boot lines mean something started logging too early.
// Every channel below stamps this into the line alongside the sequence
// number, so a capture can be ordered/correlated by board time directly
// instead of relying on UDP delivery/receipt order (see
// scripts/udp-log-listen.py).
typedef uint32_t (*debug_log_clock_t)(void);
void debug_log_set_clock(debug_log_clock_t clock_fn);

// Primary channel: sequence-numbers the line, printfs it (UART), hands it
// to the registered transport (UDP) and primary sink if any are
// registered. For low-frequency events -- lifecycle logs, page
// transitions, decode/parse errors -- printf's own blocking UART write is
// not a concern at this call volume.
void debug_log_line(const char *line);
void debug_log_linef(const char *fmt, ...);

// High-frequency trace channel: sequence-numbers the line and hands it
// ONLY to the registered transport (UDP) -- no printf, no sink. Raw-value
// hex dumps (nt4_topics_set_raw()) and other frequent diagnostics go here.
//
// Deliberately UDP-only: at a real sustained rate (CTRE swerve's 250Hz
// OdometryFrequency) a blocking UART write of these lines needs roughly 2x
// the bytes/sec a 115200-baud link can carry, and with no RTOS to keep
// anything else moving, a stalled UART write freezes the whole firmware.
// Trace logging must never touch UART.
void debug_log_trace_linef(const char *fmt, ...);

// ---- Release builds ---------------------------------------------------------------
// A release build (CANARY_RELEASE=1, `scripts/build.py --release`) is what gets
// distributed, and the log text -- every "[NT4] closing: %s", "[PageManager] ..." --
// describes the firmware's internals, so none of it may reach the image. The calls
// below become `sizeof` of a call to a function that is declared but never defined:
// an unevaluated operand, so no code, no format string in the image and no side
// effects from the arguments (which must therefore not be relied on), while the
// compiler still checks the format against its arguments and sees every variable
// as used (no unused-variable warnings from log-only values). The dev build, and
// every host test, is unchanged. The real functions below stay declared for the
// implementation in debug_log.c (which #undef's these); nothing references them in a
// release build, so the linker drops them.
#if CANARY_RELEASE
#if defined(__GNUC__)
int debug_log_discard(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#else
int debug_log_discard(const char *fmt, ...);
#endif
#define debug_log_linef(...) ((void)sizeof(debug_log_discard(__VA_ARGS__)))
#define debug_log_trace_linef(...) ((void)sizeof(debug_log_discard(__VA_ARGS__)))
#define debug_log_line(line) ((void)sizeof(debug_log_discard("%s", (line))))
// A diagnostic line straight to the UART (the early-boot and transport-failure lines
// that cannot use the log channels): printf in a dev build, nothing in a release one.
#define debug_log_uart_printf(...) ((void)sizeof(debug_log_discard(__VA_ARGS__)))
#else
#define debug_log_uart_printf(...) printf(__VA_ARGS__)
#endif

#ifndef DEBUG_LOG_VERBOSE
#define DEBUG_LOG_VERBOSE 0
#endif

#if DEBUG_LOG_VERBOSE
#define DEBUG_LOG_TRACE(...) debug_log_trace_linef(__VA_ARGS__)
#else
#define DEBUG_LOG_TRACE(...) ((void)0)
#endif

#ifdef __cplusplus
}
#endif
