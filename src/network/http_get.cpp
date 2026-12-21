#include "http_get.h"

#include "lwip_tcp_close.h"
#include "network/tcp_queue.h"
#include "uptime_ms.h"

namespace {

constexpr size_t kRequestCap = 192;

// Releases the pcb, then tells the client. Returns what the calling lwIP callback must return.
err_t finish(HttpGet *g, HttpGetResult result, int err) {
  const bool aborted = lwip_tcp_release(&g->pcb);
  g->callbacks->on_done(g->ctx, result, err);
  return lwip_tcp_callback_result(aborted);
}

enum class Take : uint8_t { kMore, kStop, kNotOk };

// Reads the head out of one segment and hands the rest to the client. kNotOk: the answer is not 2xx.
Take take(HttpGet *g, const uint8_t *data, size_t len) {
  using http_head::State;
  if (g->head.state != State::kDone) {
    const size_t used = http_head::feed(&g->head, data, len);
    data += used;
    len -= used;
    const bool status_known = g->head.state != State::kStatusLine;
    if (g->head.state == State::kBad ||
        (status_known && (g->head.status < 200 || g->head.status > 299))) {
      return Take::kNotOk;
    }
  }
  if (len == 0) {
    return Take::kMore;
  }
  g->body_bytes += static_cast<uint32_t>(len);
  return g->callbacks->on_data(g->ctx, data, len) ? Take::kMore : Take::kStop;
}

err_t on_recv(void *arg, tcp_pcb *pcb, pbuf *p, err_t err) {
  HttpGet *g = static_cast<HttpGet *>(arg);
  if (err != ERR_OK) {
    if (p != nullptr) {
      pbuf_free(p);
    }
    return finish(g, HttpGetResult::kRecvError, err);
  }
  if (p == nullptr) {
    // A framed (chunked) body is never claimed whole: its end is a zero chunk this does not read.
    const bool whole = g->head.state == http_head::State::kDone && !g->head.chunked &&
                       (!g->head.have_length || g->body_bytes >= g->head.content_length);
    return finish(g, whole ? HttpGetResult::kPeerClosed : HttpGetResult::kTruncated, 0);
  }
  // Acknowledge first: a callback may release the pcb, which tcp_recved must not then touch.
  tcp_recved(pcb, p->tot_len);
  Take taken = Take::kMore;
  for (pbuf *q = p; q != nullptr && taken == Take::kMore; q = q->next) {
    taken = take(g, static_cast<const uint8_t *>(q->payload), q->len);
  }
  pbuf_free(p);
  if (taken == Take::kNotOk) {
    const bool bad = g->head.state == http_head::State::kBad;
    return finish(g, HttpGetResult::kHttpError, bad ? 0 : g->head.status);
  }
  if (taken == Take::kStop) {
    return finish(g, HttpGetResult::kStopped, 0);
  }
  return ERR_OK;
}

void on_err(void *arg, err_t err) {
  HttpGet *g = static_cast<HttpGet *>(arg);
  g->pcb = nullptr;  // already freed by lwIP
  g->callbacks->on_done(
      g->ctx, err == ERR_RST && !g->connected ? HttpGetResult::kRefused : HttpGetResult::kTcpError,
      err);
}

err_t on_connected(void *arg, tcp_pcb *pcb, err_t err) {
  HttpGet *g = static_cast<HttpGet *>(arg);
  if (err != ERR_OK) {
    return finish(g, HttpGetResult::kConnectFailed, err);
  }
  g->connected = true;
  char request[kRequestCap];
  const size_t n = g->callbacks->build_request(g->ctx, request, sizeof(request));
  // Queued-or-failed classification: network/tcp_queue.h. A request that could not even be built
  // carries no lwIP error; one lwIP refused to queue carries its err_t (on_done's contract).
  if (n == 0 || n >= sizeof(request)) {
    return finish(g, HttpGetResult::kSendFailed, 0);
  }
  const err_t queued = tcp_queue_request(pcb, request, n);
  if (queued != ERR_OK) {
    return finish(g, HttpGetResult::kSendFailed, queued);
  }
  return ERR_OK;
}

}  // namespace

HttpGetStart http_get_start(HttpGet *g, const ip4_addr_t *host, uint16_t port, uint32_t timeout_ms,
                            const HttpGetCallbacks *callbacks, void *ctx) {
  g->started_ms = uptime_ms();
  tcp_pcb *pcb = tcp_new();
  if (pcb == nullptr) {
    return HttpGetStart::kNoPcb;
  }
  g->callbacks = callbacks;
  g->ctx = ctx;
  g->timeout_ms = timeout_ms;
  g->connected = false;
  g->head = http_head::Reader{};
  g->body_bytes = 0;
  tcp_arg(pcb, g);
  tcp_err(pcb, on_err);
  tcp_recv(pcb, on_recv);
  g->pcb = pcb;
  if (tcp_connect(pcb, reinterpret_cast<const ip_addr_t *>(host), port, on_connected) != ERR_OK) {
    tcp_abort(pcb);
    g->pcb = nullptr;
    return HttpGetStart::kConnectFailed;
  }
  return HttpGetStart::kStarted;
}

void http_get_poll(HttpGet *g, uint32_t now_ms) {
  if (g->pcb != nullptr && static_cast<uint32_t>(now_ms - g->started_ms) >= g->timeout_ms) {
    finish(g, HttpGetResult::kTimeout, 0);
  }
}

void http_get_abort(HttpGet *g) {
  lwip_tcp_release(&g->pcb);
}
