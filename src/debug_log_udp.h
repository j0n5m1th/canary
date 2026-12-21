#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "debug_log.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"

// A release build compiles the log out (src/debug_log.h), so nothing can enqueue: no queue.
#ifndef CANARY_UDP_LOG
#if CANARY_RELEASE
#define CANARY_UDP_LOG 0
#else
#define CANARY_UDP_LOG 1
#endif
#endif

typedef struct {
  bool socket_ready;
  uint32_t sent;
  uint32_t allocation_failures;
  int last_error;
} debug_log_udp_stats_t;

// Lines go unicast to the netif's gateway (the peer host), never broadcast. This module owns
// the line queue (coordinated with the USB transmit path), the lwIP socket and the UDP send.
bool debug_log_udp_init(const struct netif *netif, debug_log_transport_t transport);
void debug_log_udp_send(const char *line, size_t len);
void debug_log_udp_get_stats(debug_log_udp_stats_t *out);

#if CANARY_UDP_LOG
// The transport to hand to debug_log_udp_init(): queues a line, never sends inline.
void debug_log_udp_transport(const char *line, size_t len);
// True when nothing is waiting to go out; bulk producers pace themselves on it.
bool debug_log_udp_queue_idle(void);
// Sends at most one queued line, once the USB IN endpoint is idle. Main loop, every iteration.
void debug_log_udp_drain(void);
#else
static inline bool debug_log_udp_queue_idle(void) {
  return true;
}
static inline void debug_log_udp_drain(void) {}
#endif
