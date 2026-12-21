#pragma once

// The cold half of an HTTP Exchange: what runs once per connect or once per failed fetch. It has its own
// translation unit, deliberately not on the SRAM list (ld/default_text_excludes.incl.in), because
// http_poller.cpp and http_get.cpp are SRAM-resident for their per-loop poll and this is not hot.

#include <stddef.h>
#include <stdint.h>

#include "network/http_get.h"

// The HttpGetCallbacks::build_request of every HttpPoller exchange (ctx is the poller; a friend of it).
// Writes the GET request every one-shot client sends: the request line from the client's path(), the
// Host header (the peer's address from the connected pcb, with ":port" unless the port is 80, RFC 7230
// 5.4), the client's extra header lines (nullptr: none; each ends in "\r\n") and Connection: close.
// Returns its length, 0 if it does not fit in cap.
size_t http_poller_build_request(void *ctx, char *out, size_t cap);

// Logs "[HttpPoller] port <port>: tcp_err <err>" for a transport failure (kTcpError, kRefused,
// kRecvError); any other result writes nothing. Cold, like the request builder.
void http_poller_log_transport_failure(HttpGetResult result, uint16_t port, int err);
