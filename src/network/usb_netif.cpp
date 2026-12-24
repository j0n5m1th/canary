#include "network/usb_netif.h"

#include <stdio.h>
#include <string.h>

#include "uptime_ms.h"
#include "tusb.h"

#include "nt4/networktables_ws.h"
#include "lwip/ethip6.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/sys.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include "boot_trace.h"
#include "debug_log.h"
#include "identity/device_identity.h"
#include "network/network_candidates.h"
#include "network/network_rotation.h"

extern "C" u32_t sys_now(void) {
  return uptime_ms();
}

static struct netif netif_data;

// Incoming USB frames not yet processed: decouples what tud_network_recv_cb() accepts per
// tud_task() from what service_traffic() drains per iteration. 8 slots is cheap headroom (a
// pointer each; the pbufs come from PBUF_POOL). One slot starved WebSocket pongs, see
// docs/internals/gotchas.md#tud_network_recv_cb-returns-true-only-for-a-frame-it-actually-queued.
#define RECEIVED_FRAME_RING_SIZE 8
static struct pbuf *s_received_frames[RECEIVED_FRAME_RING_SIZE];
static size_t s_received_frame_head;   // next slot service_traffic() drains
static size_t s_received_frame_count;  // frames currently queued, 0..RECEIVED_FRAME_RING_SIZE
// Frames tud_network_recv_cb() dropped because the ring above was full (logged on each).
static uint32_t s_frame_drop_count = 0;
// Frames it refused as zero-length, or because PBUF_POOL was empty (the latter is logged on each).
static uint32_t s_rx_empty_frame_count = 0;
static uint32_t s_rx_pbuf_alloc_failed_count = 0;

// The host end's MAC, set from the device identity at boot (boot_sequence.cpp): every Board has
// its own, or a host with two of them could not tell them apart.
uint8_t tud_network_mac_address[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x00};

static const ip4_addr_t netmask = NETWORK_LINK_NETMASK;

// The candidates themselves are in network_candidates.h (flash).

// Outgoing frames dropped because the transmit queue below was full (the "Debug Log" row).
static uint32_t s_tx_busy_drop_count = 0;

// Outgoing frames waiting for the USB IN endpoint (TinyUSB's RNDIS driver has one transmit
// buffer). Copied in, not pbuf_ref()'d: lwIP rewrites TCP headers in place on retransmit.
// See docs/internals/gotchas.md#outgoing-frames-go-through-s_transmit_frames.
#define TRANSMIT_FRAME_QUEUE_SIZE 8
struct TransmitFrame {
  uint16_t len;
  uint8_t data[CFG_TUD_NET_MTU];
};
static TransmitFrame s_transmit_frames[TRANSMIT_FRAME_QUEUE_SIZE];
static size_t s_transmit_frame_head = 0;  // Next frame to send.
static size_t s_transmit_frame_count = 0;

bool usb_netif_transmit_idle(void) {
  return s_transmit_frame_count == 0;
}

// Hands queued frames to TinyUSB while its buffer is free (in practice one per call). Main-loop
// context only, never from inside a TinyUSB callback.
void transmit_queued_frames(void) {
  while (s_transmit_frame_count > 0 && tud_ready() &&
         tud_network_can_xmit(s_transmit_frames[s_transmit_frame_head].len)) {
    TransmitFrame *frame = &s_transmit_frames[s_transmit_frame_head];
    s_transmit_frame_head = (s_transmit_frame_head + 1) % TRANSMIT_FRAME_QUEUE_SIZE;
    --s_transmit_frame_count;
    tud_network_xmit(frame, frame->len);
  }
}

// Queues one frame (s_transmit_frames), or drops it when the queue is full. Never waits for the
// endpoint and never calls tud_task(): it is not re-entrant, and nesting it here hard-faults the
// board (docs/internals/gotchas.md#outgoing-frames-go-through-s_transmit_frames). The main loop
// sends queued frames right after its own tud_task().
static err_t linkoutput_fn(struct netif *netif, struct pbuf *p) {
  (void)netif;

  if (!tud_ready()) {
    return ERR_USE;
  }

  if (p->tot_len > CFG_TUD_NET_MTU) {
    return ERR_IF;
  }

  if (s_transmit_frame_count == TRANSMIT_FRAME_QUEUE_SIZE) {
    ++s_tx_busy_drop_count;
    // ERR_MEM: tcp_output() leaves the segment queued for retransmission, not a hard failure.
    return ERR_MEM;
  }

  TransmitFrame *frame = &s_transmit_frames[(s_transmit_frame_head + s_transmit_frame_count) %
                                            TRANSMIT_FRAME_QUEUE_SIZE];
  frame->len = pbuf_copy_partial(p, frame->data, p->tot_len, 0);
  ++s_transmit_frame_count;
  transmit_queued_frames();
  return ERR_OK;
}

static err_t ip4_output_fn(struct netif *netif, struct pbuf *p, const ip4_addr_t *addr) {
  return etharp_output(netif, p, addr);
}

static err_t netif_init_cb(struct netif *netif) {
  LWIP_ASSERT("netif != NULL", (netif != NULL));
  netif->mtu = CFG_TUD_NET_MTU;
  netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_LINK_UP | NETIF_FLAG_UP;
  netif->state = NULL;
  netif->name[0] = 'E';
  netif->name[1] = 'X';
  netif->linkoutput = linkoutput_fn;
  netif->output = ip4_output_fn;
  return ERR_OK;
}

void print_netif_addrs(const char *tag, const struct netif *netif) {
  char ip[IP4ADDR_STRLEN_MAX];
  char mask[IP4ADDR_STRLEN_MAX];
  char gw[IP4ADDR_STRLEN_MAX];
  ip4addr_ntoa_r(&netif->ip_addr, ip, sizeof(ip));
  ip4addr_ntoa_r(&netif->netmask, mask, sizeof(mask));
  ip4addr_ntoa_r(&netif->gw, gw, sizeof(gw));
  debug_log_uart_printf("[main] %s: ip=%s mask=%s gw=%s\n", tag, ip, mask, gw);
}

void init_lwip(void) {
  struct netif *netif = &netif_data;
  lwip_init();

  netif->hwaddr_len = sizeof(tud_network_mac_address);
  memcpy(netif->hwaddr, tud_network_mac_address, sizeof(tud_network_mac_address));
  netif->hwaddr[5] ^= 0x01;

  netif = netif_add(netif, &g_network_candidates[0].self_ip, &netmask,
                    &g_network_candidates[0].server_ip, NULL, netif_init_cb, ethernet_input);
  if (netif == NULL) {
    debug_log_uart_printf("[main] netif_add failed\n");
    return;
  }

  netif_set_default(netif);
  netif_set_up(netif);
  netif_set_link_up(netif);
  print_netif_addrs("netif configured", netif);
}

struct netif *canary_usb_netif(void) {
  return &netif_data;
}

bool dns_query_proc(const char *name, ip4_addr_t *addr) {
  if (0 == strcmp(name, "tiny.usb")) {
    *addr = netif_data.ip_addr;
    return true;
  }
  return false;
}

// Where the rotation through the network candidates stands (the timing and locking decisions are
// network_rotation.h's; this file applies each step to the netif and the NT4 client).
static network_rotation::Rotation s_rotation(kNetworkCandidateCount);

void apply_network_candidate(size_t index) {
  const NetworkCandidate &candidate = g_network_candidates[index];
  // The server IP doubles as the default gateway: the radio (10.TE.AM.1) is off the board's link
  // and only reachable through the Systemcore. On-subnet
  // traffic never consults the gateway.
  netif_set_addr(&netif_data, &candidate.self_ip, &netmask, &candidate.server_ip);

  char server_ip_text[IP4ADDR_STRLEN_MAX];
  ip4addr_ntoa_r(&candidate.server_ip, server_ip_text, sizeof(server_ip_text));
  char client_name[sizeof("canary-") + DEVICE_ID_LEN];
  snprintf(client_name, sizeof(client_name), "canary-%s", device_id());
  nt4_start(server_ip_text, 5810, client_name);
  // Alerts come from the diagnostics hub, never TCP 1740 (the Driver Station's single slot, see
  // docs/internals/gotchas.md#tcp-port-1740-on-the-systemcore-is-the-driver-stations-with-one-slot-never-poll-or-probe-it).

  s_rotation.applied(index, uptime_ms());
  debug_log_uart_printf("[main] trying network candidate '%s' (attempt #%lu): server=%s\n",
                        candidate.label, (unsigned long)s_rotation.attempts(), server_ip_text);
  print_netif_addrs(candidate.label, &netif_data);
}

void usb_netif_poll_rotation(void) {
  switch (s_rotation.poll(nt4_is_connected(), uptime_ms())) {
    case network_rotation::Step::kLocked:
      debug_log_uart_printf("[main] network candidate locked: %s\n",
                            g_network_candidates[s_rotation.index()].label);
      break;
    case network_rotation::Step::kAdvance:
      apply_network_candidate(s_rotation.next_index());
      break;
    case network_rotation::Step::kNone:
      break;
  }
}

// The "Connecting" page reads the rotation's state through this (network_candidates.h).
void canary_network_state(NetworkProbeState *out) {
  out->locked = s_rotation.locked();
  out->has_connected = s_rotation.has_connected();
  out->index = s_rotation.index();
  out->microseconds_left = static_cast<int64_t>(s_rotation.ms_left(uptime_ms())) * 1000;
  out->attempts = s_rotation.attempts();
}

void canary_netif_ip_text(char *out, size_t out_size) {
  ip4addr_ntoa_r(&netif_data.ip_addr, out, out_size);
}

// Accepts a frame only if it queues it (see the gotchas anchor at s_received_frames). The drop
// count shows only in the UDP debug log.
bool tud_network_recv_cb(const uint8_t *src, uint16_t size) {
  if (s_received_frame_count >= RECEIVED_FRAME_RING_SIZE) {
    ++s_frame_drop_count;
    // Trace channel, not debug_log_linef(): this runs inside tud_task(), and drops come in bursts.
    debug_log_trace_linef("[main] USB frame dropped (total=%lu)",
                          (unsigned long)s_frame_drop_count);
    return false;
  }

  // Return true ONLY for a frame actually queued, or the RNDIS OUT endpoint is never re-armed and
  // USB receive dies for good (docs/internals/gotchas.md#tud_network_recv_cb-returns-true-only-for-a-frame-it-actually-queued).
  // Refusing a frame (empty, or PBUF_POOL dry) drops just that frame; TCP retransmits.
  if (size == 0) {
    ++s_rx_empty_frame_count;
    return false;
  }

  struct pbuf *p = pbuf_alloc(PBUF_RAW, size, PBUF_POOL);
  if (p == nullptr) {
    ++s_rx_pbuf_alloc_failed_count;
    // Trace channel, as for the ring-full drop.
    debug_log_trace_linef("[main] USB frame dropped: PBUF_POOL empty (total=%lu)",
                          (unsigned long)s_rx_pbuf_alloc_failed_count);
    return false;
  }
  memcpy(p->payload, src, size);
  const size_t slot = (s_received_frame_head + s_received_frame_count) % RECEIVED_FRAME_RING_SIZE;
  s_received_frames[slot] = p;
  ++s_received_frame_count;
  return true;
}

uint16_t tud_network_xmit_cb(uint8_t *dst, void *ref, uint16_t arg) {
  // ref is always a TransmitFrame, arg its length (transmit_queued_frames()).
  memcpy(dst, static_cast<const TransmitFrame *>(ref)->data, arg);
  return arg;
}

void service_traffic(void) {
  // Drains every queued frame (one tud_task() can accept several), calling
  // tud_network_recv_renew() once per frame to match what tud_network_recv_cb() accepted.
  while (s_received_frame_count > 0) {
    struct pbuf *p = s_received_frames[s_received_frame_head];
    s_received_frames[s_received_frame_head] = NULL;
    s_received_frame_head = (s_received_frame_head + 1) % RECEIVED_FRAME_RING_SIZE;
    --s_received_frame_count;

    if (ethernet_input(p, &netif_data) != ERR_OK) {
      pbuf_free(p);
    }
    tud_network_recv_renew();
  }

  sys_check_timeouts();
}

// tud_task() is not re-entrant (see linkoutput_fn()); its call sites are spread across boot and
// the main loop, so the guard lives here rather than in each of them.
static bool s_in_usb_task = false;

void canary_usb_task(void) {
  if (s_in_usb_task) {
    boot_trace_note_usb_task_reentry();
    return;
  }
  s_in_usb_task = true;

  boot_trace_note_usb_task(uptime_ms());

  tud_task();

  s_in_usb_task = false;
}

void tud_network_init_cb(void) {
  s_transmit_frame_head = 0;
  s_transmit_frame_count = 0;
  while (s_received_frame_count > 0) {
    pbuf_free(s_received_frames[s_received_frame_head]);
    s_received_frames[s_received_frame_head] = NULL;
    s_received_frame_head = (s_received_frame_head + 1) % RECEIVED_FRAME_RING_SIZE;
    --s_received_frame_count;
  }
  s_received_frame_head = 0;
}
