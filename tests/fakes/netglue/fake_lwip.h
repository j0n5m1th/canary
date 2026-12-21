#pragma once

// Test-only fake of the lwIP raw API (tcp, udp, pbuf) with a scriptable peer, so the files that call
// lwIP directly (src/nt4/networktables_ws.c and the other network clients) can be built and driven
// on the host. It models only documented lwIP contracts and fails the test where a client breaks
// one (see the "Contract checks" in fake_lwip.c).
//
// How a test uses it:
//   - include order: tests/fakes/netglue BEFORE src, and never tests/fakes itself, so <pico/time.h>
//     and "lwip/tcp.h" resolve to these C-compatible fakes (glue_add_test() does this);
//   - setUp(): fake_lwip_set_fail_hook(hook); fake_lwip_reset(); fake_tusb_reset();
//   - tearDown(): close the client, then assert fake_lwip_leaks() == 0.
// The fake itself has no Unity dependency: a violation calls the registered hook (a test makes it
// TEST_FAIL_MESSAGE); with no hook it prints the message and abort()s. Everything must be called
// from the thread that called fake_lwip_reset().

#include <stddef.h>
#include <stdint.h>

#include "fake_clock.h"
#include "lwip/err.h"
#include "lwip/ip_addr.h"
#include "lwip/tcp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*fake_lwip_fail_fn)(const char *msg);
void fake_lwip_set_fail_hook(fake_lwip_fail_fn hook);
unsigned fake_lwip_violation_count(void);
const char *fake_lwip_last_violation(void);  // "" if none

// Lifecycle: all pools full and at their defaults, no pcbs, no pbufs, no scripted faults, clock 0.
void fake_lwip_reset(void);
// Live tcp pcbs + live pbuf nodes + live udp pcbs. Zero once the client has released everything.
int fake_lwip_leaks(void);

// Configuration. Defaults: pcb pool 10 (MEMP_NUM_TCP_PCB in src/lwipopts.h), pbuf pool 8 (PBUF_POOL_SIZE in
// src/lwipopts.h), send buffer 5840 (TCP_SND_BUF there).
void fake_lwip_set_pcb_pool(unsigned n);   // tcp_new() returns NULL while n pcbs are live
void fake_lwip_set_pbuf_pool(unsigned n);  // PBUF_POOL nodes available
void fake_lwip_fail_next_pbuf_alloc(
    unsigned count);                        // the next `count` pbuf_alloc() calls return NULL
void fake_lwip_set_sndbuf(unsigned bytes);  // tcp_sndbuf(); tcp_write -> ERR_MEM beyond it
unsigned fake_lwip_pbuf_pool_available(void);

// The peer: one pcb per connect attempt.
struct tcp_pcb *fake_tcp_last_pcb(void);  // the newest pcb tcp_new() returned, or NULL
int fake_tcp_connect_attempts(void);      // tcp_connect() calls since reset
const ip4_addr_t *fake_tcp_connect_addr(const struct tcp_pcb *pcb, uint16_t *port);
err_t fake_tcp_accept(struct tcp_pcb *pcb);  // connect succeeded: runs the connected callback
// Connect refused or any asynchronous failure: runs the err callback with `err` and frees the pcb.
void fake_tcp_refuse(struct tcp_pcb *pcb, err_t err);
void fake_tcp_set_connect_result(err_t e);  // tcp_connect() itself returns e (ERR_OK: normal)

// Inbound data. Returns the err_t the client's recv callback returned (the last one if it was
// called several times; delivery stops at the first non-ERR_OK result). A refused chain
// (result other than ERR_OK/ERR_ABRT) is kept by the fake, as lwIP keeps it, until
// fake_tcp_redeliver_held().
err_t fake_tcp_deliver(struct tcp_pcb *pcb, const void *bytes, size_t len, size_t segment_size);
// Each segment is one pbuf chain of nodes of node_size bytes.
err_t fake_tcp_deliver_chain(struct tcp_pcb *pcb, const void *bytes, size_t len,
                             size_t segment_size, size_t node_size);
err_t fake_tcp_redeliver_held(struct tcp_pcb *pcb);
size_t fake_tcp_held_bytes(const struct tcp_pcb *pcb);  // tot_len of the refused chain, or 0
void fake_tcp_peer_close(struct tcp_pcb *pcb);          // recv callback with p == NULL (FIN)
void fake_tcp_peer_reset(struct tcp_pcb *pcb);          // err callback with ERR_RST; pcb is freed
void fake_tcp_peer_abort_err(struct tcp_pcb *pcb, err_t e);  // err callback, any code

// Outbound faults and records. Write numbers count tcp_write() calls on every pcb since reset.
void fake_tcp_fail_next_write(err_t err, unsigned count);
void fake_tcp_fail_write_number(unsigned n, err_t err);  // only the n-th call, 1-based
void fake_tcp_fail_next_output(err_t err, unsigned count);
void fake_tcp_fail_next_close(err_t err, unsigned count);  // tcp_close() fails, pcb stays open
size_t fake_tcp_written_len(const struct tcp_pcb *pcb);
// Consumes what the client wrote (and frees that much send buffer, as an ACK would).
size_t fake_tcp_take_written(struct tcp_pcb *pcb, uint8_t *out, size_t cap);
unsigned fake_tcp_write_calls(const struct tcp_pcb *pcb);
unsigned fake_tcp_output_calls(const struct tcp_pcb *pcb);
unsigned fake_tcp_acked_window(const struct tcp_pcb *pcb);       // sum of tcp_recved() lengths
unsigned fake_tcp_unacked_delivered(const struct tcp_pcb *pcb);  // delivered - recved
int fake_tcp_prio(const struct tcp_pcb *pcb);                    // tcp_setprio() value (H1)
int fake_tcp_closed(const struct tcp_pcb *pcb);                  // closed or aborted by the client

// UDP (hub phone-home, debug log). The queue holds the last 16 datagrams.
void fake_udp_fail_next_send(err_t err, unsigned count);
size_t fake_udp_take_sent(uint8_t *out, size_t cap, ip4_addr_t *to, uint16_t *port);
void fake_udp_deliver(const void *bytes, size_t len, ip4_addr_t from, uint16_t port);

#ifdef __cplusplus
}
#endif
