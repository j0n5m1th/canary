#include "network/http_request.h"

#include <stdio.h>
#include <string.h>

#include "debug_log.h"
#include "release_build.h"
#include "network/http_poller.h"

size_t http_poller_build_request(void *ctx, char *out, size_t cap) {
  const HttpPoller *poller = static_cast<const HttpPoller *>(ctx);
  const tcp_pcb *pcb = poller->get_.pcb;
  char host[IP4ADDR_STRLEN_MAX + sizeof(":65535")];
  ip4addr_ntoa_r(&pcb->remote_ip, host, sizeof(host));
  if (pcb->remote_port != 80) {
    const size_t ip_len = strlen(host);
    snprintf(host + ip_len, sizeof(host) - ip_len, ":%u", (unsigned)pcb->remote_port);
  }
  const char *extra = poller->client_->extra_headers;
  const int n = snprintf(out, cap, "GET %s HTTP/1.1\r\nHost: %s\r\n%sConnection: close\r\n\r\n",
                         poller->client_->path(), host, extra != nullptr ? extra : "");
  return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

void http_poller_log_transport_failure(HttpGetResult result, uint16_t port, int err) {
  if (CANARY_RELEASE)
    return;
  if (result == HttpGetResult::kTcpError || result == HttpGetResult::kRefused ||
      result == HttpGetResult::kRecvError) {
    debug_log_linef("[HttpPoller] port %u: tcp_err %d", (unsigned)port, err);
  }
}
