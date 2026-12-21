#pragma once

// Pure, platform-independent framing/parsing for the Systemcore "network
// Alerts" channel (TCP port 1740) -- no lwIP, no sockets, host-testable
// exactly like src/nt4/*. It implements a reverse-engineered wire format; the short version is
// repeated here where it affects this file's contract.
//
// DO NOT POLL THIS CHANNEL. Port 1740 is the Driver Station's own connection to the Systemcore,
// which keeps ONE slot for it: every connection replaces the previous one, so a client here
// kicks a real Driver Station off, and a client that polls it does so about once a second. The
// firmware reads alerts from the diagnostics hub instead
// (alerts_hub.h). What remains in use is the greeting below, sent only by the System menu's
// explicit restart/reboot request (systemcore_control/), and the path parser the table uses.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// The three message types this project actually acts on -- see
// alerts_table.h for what each one does to the alert table. Every other
// byte value observed on this channel (console/log lines, ANSI display
// state, an unexplained DS->robot handshake byte, ...) is deliberately
// left unnamed here: a decoder skips anything that isn't one of
// these three rather than trying to model the whole channel.
#define ALERTS_MSG_TEXT 0x17
#define ALERTS_MSG_ACTIVE 0x18
#define ALERTS_MSG_PATH 0x19

// Not a value ever observed on the wire -- alerts_protocol_parse_frame()
// reports this for the channel's zero-length ping/keepalive frame (just
// the 2-byte length field, 0x0000, with no type byte at all), so callers
// have a named sentinel to skip rather than reading one uninitialized
// byte as if it were a real type.
#define ALERTS_MSG_EMPTY 0x00

// The client "hello" this channel requires before the server will send
// anything at all. Three back-to-back frames, in this exact order, using
// the same [len:u16BE][type:u8][payload] envelope as everything else:
//
//     00 01 fe        type 0xfe, no payload
//     00 02 12 00     type 0x12, payload 0x00
//     00 02 1b 02     type 0x1b, payload 0x02
//
// Captured from the real Driver Station's own traffic (AF_PACKET sniff on
// the Systemcore, both directions). This is not optional and not a
// nicety: a client that connects and simply listens gets zero bytes and
// is disconnected by the server after ~0.2s, which is exactly how this
// feature failed for a long time. Verified by replay -- sending these
// eleven bytes makes the server immediately dump every currently-declared
// alert. Partial hellos behave differently and are not sufficient (the
// 0x1b frame alone yields a few frames then a disconnect; the 0xfe/0x12
// pair alone was never observed from the DS).
//
// The meanings of 0xfe and 0x12 are unknown -- they are replayed verbatim
// rather than constructed, so treat these as an opaque magic sequence.
#define ALERTS_CLIENT_HELLO_LEN 11
extern const uint8_t alerts_client_hello[ALERTS_CLIENT_HELLO_LEN];

// One decoded frame's envelope. The wire format is
// [len:u16BE][type:u8][remainder: len-1 bytes], length-prefixed with no
// other framing -- see alerts_protocol_parse_frame(). Only messages of
// type ALERTS_MSG_{PATH,TEXT,ACTIVE} are further structured as
// [index:u64BE][payload] within that remainder (confirmed against every
// captured example); other types' remainders (including the channel's
// other, undocumented message types) are opaque as far as this struct is
// concerned. Critically, this is NOT true for every message on this
// channel in general -- the one DS->robot message type observed
// (0x1b) had a 1-byte remainder, nowhere near the 8 bytes an index would
// need -- which is why "does this look like an indexed alert message" is
// a separate check (alerts_protocol_get_indexed()) rather than something
// this struct assumes up front.
typedef struct {
  uint8_t type;
  const uint8_t *remainder;  // Points into the caller's own buffer -- not owned, not copied.
  size_t remainder_len;      // == on-wire length field minus 1 (the type byte).
  size_t total_len;  // Bytes to consume from the stream for this whole frame (2 + length field).
} alerts_frame_t;

// Attempts to parse one complete frame from the front of buf (buf_len
// bytes available). Returns true and fills *out if a complete frame was
// found; false if buf_len isn't yet enough to know (the caller should
// wait for more bytes to arrive and retry -- this never blocks or reads
// past buf_len). Never fails outright: an on-wire length of 0 decodes as
// type ALERTS_MSG_EMPTY with an empty remainder rather than an error, per
// the observed keepalive frame's shape.
bool alerts_protocol_parse_frame(const uint8_t *buf, size_t buf_len, alerts_frame_t *out);

// True if frame is one of the three alert message types AND its
// remainder is at least 8 bytes (long enough to hold the index field) --
// i.e., it's safe to treat as [index:u64BE][payload]. On success, fills
// *index_out, and *payload_out/*payload_len_out point at whatever bytes
// (if any) follow the index within frame->remainder. Returns false (and
// touches nothing) for any other frame, including a same-typed one that's
// unexpectedly too short -- callers should simply ignore such a frame
// rather than treat a false return as an error.
bool alerts_protocol_get_indexed(const alerts_frame_t *frame, uint64_t *index_out,
                                 const uint8_t **payload_out, size_t *payload_len_out);

// Splits an ALERTS_MSG_PATH payload, "<group>/<level>/<id>", into its
// three parts. Splits on at most the first two '/' characters (i.e.
// str.split("/", 2) semantics) rather than every '/' in the string,
// because <id> itself is allowed to contain further slashes (observed in
// practice for vendor-declared alerts, e.g. a CTRE device description) --
// splitting on every '/' would silently truncate those ids. level_out is
// parsed as a plain decimal integer (0=HIGH, 1=MEDIUM, 2=LOW by
// observation -- matches Java Alert.Level's declaration-order ordinal,
// not spelled out on the wire as a string). Returns false (leaving every
// output untouched) if payload doesn't contain at least two '/'
// characters. group_out/id_out are always NUL-terminated on success, even
// if the source field was longer than the destination buffer (silently
// truncated, matching every other bounded string copy in this project).
bool alerts_protocol_parse_path(const char *payload, size_t payload_len, char *group_out,
                                size_t group_out_size, int *level_out, char *id_out,
                                size_t id_out_size);

#ifdef __cplusplus
}
#endif
