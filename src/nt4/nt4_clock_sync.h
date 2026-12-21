#pragma once

// NT4.1's clock-synchronization mechanism (see networktables4.adoc's
// "Timestamps" section): the topic id -1 is reserved for a periodic
// client-initiated round-trip exchange -- the client sends
// [-1, 0, <type>, <client's own local time>], and the server echoes back
// [-1, <server's own local time>, <type>, <the same value the client
// sent>]. Comparing the two lets the client estimate the offset between
// its own local clock and the server's, so future published values can
// be timestamped in a way that's actually comparable to other publishers'
// (see nt4_binary_frame.h's own id=-1 handling for where a decoded pong
// is reported, and networktables_ws.c for where this module is driven
// from).
//
// This exists because every value this client publishes needs a
// timestamp NT4 servers will treat as "at least as new as" whatever's
// already on that topic (see the spec's "Caching and Reconnection
// Handling" section: a topic's retained value is the one with the
// largest-seen timestamp) -- an unsynced local clock (e.g. "microseconds
// since this board's own boot") has no fixed relationship to another
// publisher's own local clock (e.g. a robot program's own uptime), so
// whichever one happens to have booted earlier can spuriously "win" the
// ordering forever, silently discarding every future write from the
// other side. Confirmed against a real ntcore server (see nt4_widgets/
// nt4_command_button.h): even a small, perfectly legitimate local
// timestamp loses this race against a continuously-updating robot
// publisher's own clock.
//
// Pure, host-testable: every function takes whatever time value it needs
// as a plain parameter rather than reading a real clock itself, so this
// module has no dependency on pico/time.h (or any other hardware/OS
// clock source) at all -- the caller (networktables_ws.c, which does
// have one) supplies "now."

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Limits that keep a forged or garbled pong from steering the estimate.
#define NT4_CLOCK_SYNC_MAX_PENDING_PINGS 4u
// A round trip longer than this is not a usable measurement (10 s).
#define NT4_CLOCK_SYNC_MAX_RTT_US 10000000ull
// Times above this (2^62 us, ~146k years) are rejected so int64 math cannot overflow.
#define NT4_CLOCK_SYNC_MAX_TIME_US (1ull << 62)
// The best-RTT sample is replaced by any valid one once it is this old (60 s).
#define NT4_CLOCK_SYNC_BEST_RTT_MAX_AGE_US 60000000ull

// Resets all tracked sync state -- call once per fresh connection. A
// clock-offset measurement from a previous connection (or before this
// board's own clock last reset, e.g. across a reflash) is meaningless
// once reconnected; nt4_clock_sync_to_server_time() falls back to
// returning its input unchanged until a fresh measurement completes.
void nt4_clock_sync_reset(void);

// Records that a ping carrying local_time_us was just sent. Call it for every ping; a pong is
// only accepted if its echoed value matches one noted here that has not been answered yet.
void nt4_clock_sync_note_ping_sent(uint64_t local_time_us);

// Records that a pong was received: server_time_us is the record's own
// timestamp field (the server's local time when it echoed the ping),
// echoed_local_time_us is the record's value field (this client's own
// local_time_us from whichever earlier ping it originated from, i.e. the
// same value previously passed to a call this module doesn't itself
// make -- see nt4_msgpack_write_uint()-based encoding in
// networktables_ws.c's ping sender). now_local_us is this client's
// local time right now, at receipt. Per the NT4.1 spec, only updates the
// tracked offset if this measurement's round-trip time is an improvement
// over the best one seen so far this connection -- a noisy/delayed
// measurement should never make the estimate worse. A no-op (not a
// crash) if echoed_local_time_us is negative or greater than
// now_local_us, if it does not match an outstanding ping (unsolicited or
// replayed), if the RTT exceeds NT4_CLOCK_SYNC_MAX_RTT_US, or if a time
// exceeds NT4_CLOCK_SYNC_MAX_TIME_US. The best-RTT sample ages out after
// NT4_CLOCK_SYNC_BEST_RTT_MAX_AGE_US so the estimate can re-converge.
void nt4_clock_sync_on_pong(uint64_t server_time_us, int64_t echoed_local_time_us,
                            uint64_t now_local_us);

// Converts local_time_us to this client's current best estimate of the
// server's own time base, using the offset tracked by the best pong seen
// so far. Returns local_time_us unchanged if no successful measurement
// has completed yet -- an unsynced local time is still an acceptable,
// spec-anticipated fallback (see the NT4.1 spec's own "there is no global
// total order for timestamps... applications need to be able to handle
// out-of-order timestamps"), just less reliable than a synced one.
uint64_t nt4_clock_sync_to_server_time(uint64_t local_time_us);

// True once a pong measurement has produced an offset on this connection
// (false again after nt4_clock_sync_reset()). A write that must win "largest
// timestamp wins" against a remote publisher (a command button tap) should
// wait for this rather than send the unsynced fallback above.
bool nt4_clock_sync_has_offset(void);

#ifdef __cplusplus
}
#endif
