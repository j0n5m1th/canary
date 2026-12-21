#include "debug_log_udp.h"

#include <string.h>

#include "pico/platform/sections.h"
#include "tusb.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"
#include "network/usb_netif.h"

#if CANARY_UDP_LOG

namespace {

constexpr uint16_t kDebugLogUdpPort = 6810;

struct udp_pcb *s_debug_log_pcb = nullptr;
const struct netif *s_netif = nullptr;
uint32_t s_debug_log_sent = 0;
uint32_t s_debug_log_alloc_failed = 0;
err_t s_debug_log_last_err = ERR_OK;

}  // namespace

bool debug_log_udp_init(const struct netif *netif, debug_log_transport_t transport) {
  s_netif = netif;
  s_debug_log_pcb = udp_new();
  if (s_debug_log_pcb == nullptr) {
    return false;
  }

  debug_log_set_transport(transport);
  return true;
}

void debug_log_udp_send(const char *line, size_t len) {
  if (s_debug_log_pcb == nullptr || s_netif == nullptr) {
    return;
  }

  struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
  if (p == nullptr) {
    ++s_debug_log_alloc_failed;
    return;
  }
  memcpy(p->payload, line, len);

  // Unicast to the peer host (the netif's gateway, which network/usb_netif.cpp points
  // at the current candidate's server IP: the PC / Systemcore on the far end
  // of the USB link). The log carries topic names, value dumps and addresses,
  // so it must not be a broadcast that a bridged or forwarding host could
  // pass on. Until a candidate is applied the gateway is unset: drop.
  const ip4_addr_t *host = netif_ip4_gw(s_netif);
  if (ip4_addr_isany_val(*host)) {
    pbuf_free(p);
    return;
  }
  s_debug_log_last_err = udp_sendto(s_debug_log_pcb, p, host, kDebugLogUdpPort);
  if (s_debug_log_last_err == ERR_OK) {
    ++s_debug_log_sent;
  }
  pbuf_free(p);
}

void debug_log_udp_get_stats(debug_log_udp_stats_t *out) {
  out->socket_ready = s_debug_log_pcb != nullptr;
  out->sent = s_debug_log_sent;
  out->allocation_failures = s_debug_log_alloc_failed;
  out->last_error = (int)s_debug_log_last_err;
}

// Queued rather than transmitted inline.
//
// linkoutput_fn() (network/usb_netif.cpp) can only hold TRANSMIT_FRAME_QUEUE_SIZE frames
// while the USB IN endpoint is busy (see its comment on why it must not
// wait), and the endpoint stays busy until the host collects each frame --
// on the order of a USB frame. Log lines, however, arrive in bursts, and
// must never crowd real traffic out of that queue: a page switch emits its
// "deactivating" and "activated" lines back to back, and the boot-trace
// replay emits dozens. Sending inline meant everything after the first
// line of a burst was silently lost, which is exactly backwards for a
// diagnostic channel this project leans on.
//
// Queuing also takes lwIP out of tud_task(): debug_log_trace_linef() is
// called from tud_network_recv_cb(), so the previous inline udp_sendto()
// ran lwIP from inside TinyUSB's callback. Enqueuing there is just a
// memcpy; the send happens later, from the main loop.
// 20 (not the original 32): freed for the AMOLED164's "Radio" page RAM
// budget.
// Still plenty for the primary channel's low-frequency events; a full
// queue only means the debug log drops lines, not a functional failure.
#define DEBUG_LOG_QUEUE_LEN 20
#define DEBUG_LOG_QUEUE_LINE_MAX 224

static char s_debug_log_queue[DEBUG_LOG_QUEUE_LEN][DEBUG_LOG_QUEUE_LINE_MAX];
static uint16_t s_debug_log_queue_len[DEBUG_LOG_QUEUE_LEN];
static size_t s_debug_log_queue_head = 0;  // Next slot to write.
static size_t s_debug_log_queue_tail = 0;  // Next slot to send.
static size_t s_debug_log_queue_count = 0;
static uint32_t s_debug_log_queue_dropped = 0;

void __not_in_flash_func(debug_log_udp_transport)(const char *line, size_t len) {
  if (s_debug_log_queue_count >= DEBUG_LOG_QUEUE_LEN) {
    // Drop the newest rather than evicting the oldest: when something
    // floods the log, the lines that explain how it got there are worth
    // more than the tail of the flood.
    ++s_debug_log_queue_dropped;
    return;
  }

  if (len > DEBUG_LOG_QUEUE_LINE_MAX) {
    len = DEBUG_LOG_QUEUE_LINE_MAX;
  }
  memcpy(s_debug_log_queue[s_debug_log_queue_head], line, len);
  s_debug_log_queue_len[s_debug_log_queue_head] = (uint16_t)len;
  s_debug_log_queue_head = (s_debug_log_queue_head + 1) % DEBUG_LOG_QUEUE_LEN;
  ++s_debug_log_queue_count;
}

// True when nothing is waiting to go out. Bulk producers (the boot-trace
// replay in the main loop) use this to pace themselves against the link
// instead of overrunning the queue.
bool __not_in_flash_func(debug_log_udp_queue_idle)(void) {
  return s_debug_log_queue_count == 0;
}

// Sends at most one queued line, and only when the USB IN endpoint can
// actually take it -- which self-paces the whole channel to whatever rate
// the host is draining at. It runs from the hot loop, so it is placed in SRAM
// individually (this file is not in ld/default_text_excludes.incl).
void __not_in_flash_func(debug_log_udp_drain)(void) {
  if (s_debug_log_queue_count == 0) {
    return;
  }
  // Only into an idle transmit path, so log lines never take queue slots
  // from real traffic (see s_transmit_frames).
  if (!tud_ready() || !usb_netif_transmit_idle() ||
      !tud_network_can_xmit(DEBUG_LOG_QUEUE_LINE_MAX)) {
    return;
  }

  const char *line = s_debug_log_queue[s_debug_log_queue_tail];
  const size_t len = s_debug_log_queue_len[s_debug_log_queue_tail];
  s_debug_log_queue_tail = (s_debug_log_queue_tail + 1) % DEBUG_LOG_QUEUE_LEN;
  --s_debug_log_queue_count;

  debug_log_udp_send(line, len);
}

#else

bool debug_log_udp_init(const struct netif *netif, debug_log_transport_t transport) {
  (void)netif;
  (void)transport;
  return false;
}

void debug_log_udp_send(const char *line, size_t len) {
  (void)line;
  (void)len;
}

void debug_log_udp_get_stats(debug_log_udp_stats_t *out) {
  out->socket_ready = false;
  out->sent = 0;
  out->allocation_failures = 0;
  out->last_error = 0;
}

#endif
