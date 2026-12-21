#pragma once

// HTTP/1.1 WebSocket upgrade handshake for the NT4 client.
//
// The Sec-WebSocket-Key this client sends is a fixed constant rather than
// a fresh random nonce per RFC 6455 4.1's SHOULD -- there's no need to
// generate randomness on a resource-constrained target just to satisfy an
// anti-cache-poisoning mechanism that doesn't apply on a direct
// point-to-point link (see ws_frame.h for the same reasoning about
// frame masking). Because the key is fixed, the accept value the server
// must reply with (base64(sha1(key + the RFC 6455 GUID))) is also fixed,
// so it's precomputed here as a literal instead of computing SHA-1 at
// runtime. If NT4_WS_KEY ever changes, kExpectedAccept below must be
// recomputed to match -- test_handshake.c verifies the pair is consistent
// using an independent reference SHA-1 implementation.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NT4_WS_PROTOCOL "v4.1.networktables.first.wpi.edu"
#define NT4_WS_KEY "dGhlIHNhbXBsZSBub25jZQ=="

// Builds the HTTP GET Upgrade request. Returns the request length, or 0 if
// it doesn't fit in out_size.
size_t nt4_build_upgrade_request(const char *client_name, const char *server_ip, uint16_t port,
                                 char *out, size_t out_size);

// True if response (a NUL-terminated HTTP header block, as located by
// ws_find_header_terminator in ws_session/ws_frame.h) is a 101 Switching Protocols reply carrying
// the Sec-WebSocket-Accept value that matches NT4_WS_KEY.
bool nt4_validate_upgrade_response(const char *response);

#ifdef __cplusplus
}
#endif
