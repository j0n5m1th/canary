// Fuzz harness: the NT4 client's whole receive path, src/nt4/networktables_ws.c, on the fake lwIP
// (tests/fakes/netglue). Unlike fuzz_nt4_ws_frame / fuzz_nt4_binary_frame it covers the buffering:
// how arbitrary segmentation of the server's bytes meets the receive buffer, the skip and stream
// paths for oversize frames, and the close paths.
//
// Input: [u8 segment_count][u8 sizes...][bytes]. After a valid handshake, `bytes` is delivered in
// segments of the listed sizes (a size of 0 means "all that is left"); what remains after the last
// listed segment is one more segment. Invariants: no sanitizer report, no fake-lwIP contract
// violation (the fail hook aborts), every delivered byte is acknowledged with tcp_recved unless the
// connection ended, and closing the client leaves no pcb or pbuf live.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "canary_nt4/nt4_status_topics.h"
#include "debug_log.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "lwip/tcp.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"
#include "nt4_peer_script.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

// networktables_ws.c asks pages/nt4_status_topics.cpp for the status topics' values; any small
// string will do.
size_t nt4_status_topic_value(nt4_status_topic_t topic, uint8_t *out, size_t cap,
                              uint8_t *nt4_type) {
  (void)topic;
  if (cap < 3) {
    return 0;
  }
  out[0] = 0xa2;
  out[1] = 'o';
  out[2] = 'k';
  *nt4_type = 4;
  return 3;
}

static void contract_violation(const char *msg) {
  (void)msg;
  abort();
}

static uint8_t s_sink[65536];

static void drain_client_writes(struct tcp_pcb *pcb) {
  if (!fake_tcp_closed(pcb)) {
    (void)fake_tcp_take_written(pcb, s_sink, sizeof s_sink);
  }
}

static void restart_world(void) {
  nt4_start("10.0.0.2", 5810, "fuzz");  // closes the previous run's pcb, if any
  fake_lwip_set_fail_hook(contract_violation);
  fake_lwip_reset();
  fake_tusb_reset();
  nt4_clock_sync_reset();
  nt4_subscriptions_reset();
  nt4_topics_reset();
  debug_log_set_sink(NULL);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  restart_world();
  nt4_start("10.0.0.2", 5810, "fuzz");
  nt4_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  if (pcb == NULL || fake_tcp_accept(pcb) != ERR_OK) {
    abort();
  }
  nt4_poll();
  drain_client_writes(pcb);

  uint8_t response[512];
  const size_t response_len = peer_handshake_ok(response, sizeof response);
  if (response_len == 0 || fake_tcp_deliver(pcb, response, response_len, 0) != ERR_OK) {
    abort();
  }
  drain_client_writes(pcb);

  size_t segments = size > 0 ? data[0] : 0;
  if (segments > size - (size > 0 ? 1 : 0)) {
    segments = size > 0 ? size - 1 : 0;
  }
  const uint8_t *sizes = data + (size > 0 ? 1 : 0);
  const uint8_t *bytes = sizes + segments;
  size_t left = size > 0 ? size - 1 - segments : 0;

  for (size_t i = 0; i <= segments && left > 0 && !fake_tcp_closed(pcb); ++i) {
    size_t n = i < segments ? sizes[i] : left;
    if (n == 0 || n > left) {
      n = left;
    }
    const err_t result = fake_tcp_deliver(pcb, bytes, n, n);
    bytes += n;
    left -= n;
    fake_clock_advance_ms(20);
    nt4_poll();
    drain_client_writes(pcb);
    if (result != ERR_OK && fake_tcp_held_bytes(pcb) != 0) {
      (void)fake_tcp_redeliver_held(pcb);
      if (fake_tcp_held_bytes(pcb) != 0) {
        break;  // refused again: the next delivery would be a contract violation
      }
    }
  }

  if (!fake_tcp_closed(pcb) && fake_tcp_held_bytes(pcb) == 0 &&
      fake_tcp_unacked_delivered(pcb) != 0) {
    abort();
  }

  nt4_start("10.0.0.2", 5810, "fuzz");  // closes the connection
  if (fake_lwip_leaks() != 0) {
    abort();
  }
  return 0;
}
