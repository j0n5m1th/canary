#pragma once

// One-shot HTTP GET over a raw lwIP pcb: connect, send the request, hand every received byte to the
// client, report how it ended, and drop the exchange when it runs past its time. The client keeps
// what to ask, how to read the answer and when to ask again.
//
// HttpGet reads the response head itself (network/http_response_head.h, the one head reader in the
// firmware): the status line and headers never reach the client. on_data gets body bytes only, and an
// answer that is not 2xx (or not HTTP/1.x at all) ends the exchange as kHttpError before any body byte
// is delivered, so a client parses bodies and never checks a status. Every call is made from the main
// loop or an lwIP callback.
//
// The two long-lived HTTP clients keep their own pcb instead of using this one, deliberately:
// camera_stream (src/camera/camera_stream.cpp; its HTTP parser src/camera/mjpeg_stream.c holds no
// lwIP at all) and log_fetch (src/log_store/log_fetch.cpp). Neither exchange is a one-shot GET:
//
// camera_stream: the response never ends (a camera server streams frames until one side dies), so
// no HttpGetResult is a healthy resting state; a close, an error or three seconds of silence all
// mean schedule_retry() -- release the pcb and connect again in a second. http_get_poll() times an
// exchange from started_ms with no traffic-based refresh, so it cannot express that idle rule. And
// on_data here is the frame pipeline: every chunk is pushed through the MJPEG parser inside the
// recv callback, a complete frame is handed to core1's decoder under s_slot_lock, and a frame with
// no free buffer is dropped rather than held back with ERR_MEM (mjpeg_stream.h) -- on_data's false
// would end the exchange as kStopped over one dropped frame. This receive path is main-loop traffic
// whose SRAM placement the repo decides per object file by profiling (the lists in ld/ and
// src/boards/), and the stream has no host tests at all (tests/camera covers the pure parser only), so
// a rewrite here could be neither pinned by a netglue test nor cost-assessed off the board.
//
// log_fetch: the download is paced by storage, not by lwIP. Its recv callback holds one pbuf chain
// un-acked and refuses the next with ERR_MEM (lwIP keeps and redelivers it); log_fetch_poll()
// writes the chain to the card or flash within the iteration's write budget -- a ~250 ms card
// write must never run inside an lwIP callback -- and tcp_recved() follows each consumed slice.
// http_get's on_recv() acks and frees the whole pbuf before returning, so the buffer that pacing
// needs is gone before on_data sees it. The service's FIN only raises s_fin_seen: the commit, or
// the short-body failure, is decided in the poll after the chain drains. One fetch also chains
// four requests (robot-log list, generate, status, download) through one callback set and one
// s_rx, where the robot-log list must be able to fail without failing the fetch -- no
// HttpGetResult says "this exchange was optional". tests/netglue/test_log_fetch.cpp pins exactly
// that shape: test_the_receive_callback_writes_nothing_to_the_sink,
// test_each_slice_is_acknowledged_when_it_is_written_not_before.
//
// What is still the shared contract: a new one-shot exchange (connect, bounded response, one
// terminal result) goes through http_get_start()/http_get_poll()/http_get_abort() as the one-shot
// clients do; every pcb release in all three files is lwip_tcp_release() with
// lwip_tcp_callback_result() (lwip_tcp_close.h), and an abrupt close releases without a callback
// the way http_get_abort() does. Error classification is shared or absent, never duplicated: the
// request send is tcp_queue_request() (network/tcp_queue.h) in all three, which is where treating
// tcp_output()'s ERR_MEM/ERR_RTE as queued rather than failed lives, and the ERR_RST-while-
// connecting decision in on_err() is the only err_t-dependent outcome left among the three; it
// exists for pkg_version's "package not installed" reading -- pinned by
// test_pkg_version_client's "a reset after the connect is not 'refused'". Neither streaming client
// has any outcome that depends on which err_t arrived: log_fetch picks its Failure from the
// request in flight (an interrupted download is kShortBody, an interrupted reply kConnectFailed)
// and camera_stream retries on every error alike; each only logs the raw number, "[tag] tcp_err
// %d", the line the HTTP poller writes for the one-shot clients. There is no duplicated
// mapping left to extract; if a client ever does classify an err_t beyond the send, the table
// belongs here beside HttpGetResult.

#include <stddef.h>
#include <stdint.h>

#include "lwip/ip_addr.h"
#include "lwip/tcp.h"
#include "network/http_response_head.h"

enum class HttpGetResult : uint8_t {
  kPeerClosed,  // the service closed the connection after a 2xx head and a whole body
  kHttpError,   // answered, but not 2xx: err is the status code (0: the head is not HTTP/1.x)
  kTruncated,   // closed before the head ended or before Content-Length body bytes arrived, or the
                // body is Transfer-Encoded (chunked): its framing reaches on_data, so never "whole"
  kStopped,     // on_data returned false
  kTimeout,     // http_get_poll() found the exchange past its time
  kRefused,     // lwIP's error callback with ERR_RST while still connecting
  kTcpError,    // lwIP's error callback otherwise (the pcb is already gone)
  kConnectFailed,  // the connect callback reported an error
  kSendFailed,     // the request could not be built (err 0) or lwIP refused to queue it (its err_t)
  kRecvError,      // the receive callback reported an error
};

enum class HttpGetStart : uint8_t { kStarted, kNoPcb, kConnectFailed };

struct HttpGetCallbacks {
  // Writes the whole request into out (at most cap - 1 characters) and returns its length, 0 if it
  // does not fit.
  size_t (*build_request)(void *ctx, char *out, size_t cap);
  // A piece of the response body, in order (never the head). False: stop reading (the exchange ends
  // as kStopped).
  bool (*on_data)(void *ctx, const uint8_t *data, size_t len);
  // The exchange is over and the pcb is released; `err` is lwIP's error for the kinds that have one.
  void (*on_done)(void *ctx, HttpGetResult result, int err);
};

struct HttpGet {
  tcp_pcb *pcb = nullptr;
  const HttpGetCallbacks *callbacks = nullptr;
  void *ctx = nullptr;
  uint32_t started_ms = 0;
  uint32_t timeout_ms = 0;
  bool connected = false;
  http_head::Reader head;
  uint32_t body_bytes = 0;  // handed to on_data so far
};

// Opens the connection. The pcb is the exchange: it is active until on_done runs or it is aborted.
HttpGetStart http_get_start(HttpGet *g, const ip4_addr_t *host, uint16_t port, uint32_t timeout_ms,
                            const HttpGetCallbacks *callbacks, void *ctx);

// Ends an exchange that has run past its timeout (on_done gets kTimeout). Cheap when idle.
void http_get_poll(HttpGet *g, uint32_t now_ms);

// Releases the pcb without calling on_done.
void http_get_abort(HttpGet *g);

static inline bool http_get_active(const HttpGet *g) {
  return g->pcb != nullptr;
}
