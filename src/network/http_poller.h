#pragma once

// The HTTP poller: repeats one HTTP Exchange (http_get.h) against a service on the Systemcore (or beyond
// it) for as long as a widget wants the data, and decides when the next one may start. A client keeps only
// what is particular to its service: which path to ask for, how to read the answer, and whether the
// exchange was a good one. The poller owns the connection, the Wanted claim, the pacing between exchanges
// and every rule about when a request may go out.
//
// What the poller decides (so no client repeats these rules):
//  - A request starts only when the readers still want it (want() was called within wanted_for_ms; a
//    client with always_wanted needs no reader), the pacing deadline has passed, the NT4 link is up, and
//    the Robot-contact lock is off. A running exchange is never cut short by the lock or by lost wants;
//    it is dropped at its timeout, and aborted when the NT4 link drops.
//  - After an exchange the next one is due ok_gap_ms later when client.on_done() called it good, and
//    fail_gap_ms later otherwise. A request that could not be started counts as a failure: prepare()
//    refusing is only the client's own affair, but no pcb or a failing connect is reported to
//    on_done() as kConnectFailed, like a connect that failed later.
//  - The NT4 link dropping aborts a running exchange and makes the next one due as soon as the link is
//    back; the pacing deadline is not carried across the loss. What a client has read belongs to the
//    Systemcore session it came from and is forgotten with it: the client holds it in a
//    systemcore_session::Stamp, so the poller has nothing to tell it.
//  - The request is built here (http_poller_build_request): the client names the path and any extra header
//    lines, the rest is written by http_request.cpp (flash: the poller is SRAM-resident and this runs once per
//    connect). A transport failure (kTcpError, kRefused, kRecvError) is logged
//    here once, with the port; on_done() still sees the result and decides what it means.
//  - Both deadlines are folded once per poll, so a stale one never ages into the future (see
//    wanted.h for why).
//
// Call poll() from the main loop every pass, and want() from whatever reads the data. Every call is made
// from the main loop; the client's callbacks run from an lwIP callback or from poll().

#include <stddef.h>
#include <stdint.h>

#include "lwip/ip_addr.h"
#include "network/http_get.h"
#include "network/http_poll_schedule.h"
#include "network/http_request.h"
#include "nt4/networktables_ws.h"

// What a client supplies, as one constant (it lives in flash).
struct HttpPollerClient {
  uint16_t port;
  uint32_t timeout_ms;        // an exchange not finished by then is dropped
  uint32_t wanted_for_ms;     // one want() keeps the polling alive this long
  uint32_t ok_gap_ms;         // the pause after a good exchange
  uint32_t fail_gap_ms;       // the pause after a failed one, or a request that could not start
  bool always_wanted;         // polls with no reader: the poller keeps the claim alive itself
  const char *extra_headers;  // header lines after Host, each ending in "\r\n"; nullptr: none

  // Before each request: point it at the service and get ready to read the answer. False: not now (the
  // address is not known yet); the next try is fail_gap_ms later.
  bool (*prepare)(ip4_addr_t *host);
  // The path to GET (asked when the request is built, so it may follow what prepare() chose).
  const char *(*path)();
  // The rest of the HttpGetCallbacks of one exchange, minus the context.
  bool (*on_data)(const uint8_t *data, size_t len);
  // The exchange is over and the pcb is released. True if it was a good one (picks ok_gap_ms).
  bool (*on_done)(HttpGetResult result, int err);
};

// prepare() for a service on the Systemcore: its address is the NT4 server's. False until that is known.
static inline bool http_poller_systemcore_host(ip4_addr_t *host) {
  return ip4addr_aton(nt4_server_ip(), host) == 1;
}

class HttpPoller {
public:
  // The client is a constant, so a file-static poller is fully initialized before main and a call
  // before init() cannot find it without one.
  constexpr explicit HttpPoller(const HttpPollerClient *client) : client_(client) {}

  // Starts over: no exchange, nothing wanted, due as soon as wanted. Call from the client's init.
  void init();

  // A widget that reads this client's data calls it every time it polls.
  void want();

  void poll();

private:
  friend size_t http_poller_build_request(void *ctx, char *out, size_t cap);

  void begin_request(uint32_t now_ms);
  void finish_attempt(HttpGetResult result, int err);

  // The HttpGetCallbacks of an exchange, whose context is the poller it belongs to.
  static bool on_data(void *ctx, const uint8_t *data, size_t len);
  static void on_done(void *ctx, HttpGetResult result, int err);
  static const HttpGetCallbacks kCallbacks;

  HttpGet get_;
  const HttpPollerClient *client_;
  // 9 bytes, packed (http_poll_schedule.h asserts it). The poller holds pointers, so it is word-aligned
  // whole and this member needs no alignas(1) of its own (wanted.h: that is for a packed object that is
  // itself a file-static).
  http_poll_schedule::Schedule schedule_;
};
