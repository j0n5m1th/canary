// Self-tests of the fake lwIP harness (tests/fakes/netglue). A tiny hand-written client, not
// firmware code, exercises each API and each contract check; a check "fires" when the fail hook
// registered in setUp() counts a violation. No glue file is under test here.

#include <string.h>

#include "fake_clock.h"
#include "fake_lwip.h"
#include "fake_thread.h"
#include "fake_tusb.h"
#include "lwip/err.h"
#include "lwip/ip_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip_tcp_close.h"  // the firmware's own header must compile against the fake
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "tusb.h"
#include "unity.h"
#include "uptime_ms.h"

// ---- a deliberately small client -------------------------------------------------------------

typedef struct {
  struct tcp_pcb *pcb;
  int recv_calls;
  int connected_calls;
  int err_calls;
  err_t last_err;
  size_t seg_lens[16];
  size_t total;
  uint8_t data[256];
  // Behaviour switches.
  err_t recv_result;  // returned when not aborting
  int abort_in_recv;  // tcp_abort() in the callback
  int abort_return;   // what an aborting callback returns (ERR_ABRT unless a test breaks it)
  int free_pbuf;      // pbuf_free() in the callback
  int ack_bytes;      // tcp_recved() the segment
  int close_in_err;   // misbehave: tcp_close() from the err callback
  int fin_seen;
  struct pbuf *last_p;  // the chain of the latest callback
} client_t;

static client_t c;
static unsigned s_hook_hits;

static void count_hook(const char *msg) {
  (void)msg;
  ++s_hook_hits;
}

static err_t cb_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  (void)arg;
  (void)err;
  if (p == NULL) {
    c.fin_seen = 1;
    return ERR_OK;
  }
  if (c.recv_calls < 16) {
    c.seg_lens[c.recv_calls] = p->tot_len;
  }
  ++c.recv_calls;
  c.last_p = p;
  if (c.abort_in_recv) {
    pbuf_free(p);
    tcp_abort(pcb);
    return (err_t)c.abort_return;
  }
  if (c.recv_result != ERR_OK) {
    return c.recv_result;  // lwIP keeps the pbuf
  }
  size_t n = pbuf_copy_partial(p, c.data + c.total, (u16_t)(sizeof c.data - c.total), 0);
  c.total += n;
  if (c.ack_bytes) {
    tcp_recved(pcb, p->tot_len);
  }
  if (c.free_pbuf) {
    pbuf_free(p);
  }
  return ERR_OK;
}

static err_t cb_connected(void *arg, struct tcp_pcb *pcb, err_t err) {
  (void)arg;
  (void)pcb;
  (void)err;
  ++c.connected_calls;
  return ERR_OK;
}

static void cb_err(void *arg, err_t err) {
  (void)arg;
  ++c.err_calls;
  c.last_err = err;
  if (c.close_in_err) {
    tcp_close(c.pcb);  // the pcb is already gone: the fake must object
  }
}

static struct tcp_pcb *new_client_pcb(void) {
  struct tcp_pcb *pcb = tcp_new();
  TEST_ASSERT_NOT_NULL(pcb);
  c.pcb = pcb;
  tcp_arg(pcb, &c);
  tcp_recv(pcb, cb_recv);
  tcp_err(pcb, cb_err);
  return pcb;
}

static struct tcp_pcb *established(void) {
  struct tcp_pcb *pcb = new_client_pcb();
  ip_addr_t addr;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton("192.168.7.1", &addr));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_connect(pcb, &addr, 5810, cb_connected));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  return pcb;
}

void setUp(void) {
  memset(&c, 0, sizeof c);
  c.free_pbuf = 1;
  c.ack_bytes = 1;
  c.abort_return = ERR_ABRT;
  s_hook_hits = 0;
  fake_lwip_set_fail_hook(count_hook);
  fake_lwip_reset();
  fake_tusb_reset();
}

void tearDown(void) {
  fake_lwip_set_fail_hook(NULL);
}

// ---- pools -----------------------------------------------------------------------------------

static void test_pcb_pool_exhaustion_returns_null(void) {
  fake_lwip_set_pcb_pool(2);
  struct tcp_pcb *a = tcp_new();
  struct tcp_pcb *b = tcp_new();
  TEST_ASSERT_NOT_NULL(a);
  TEST_ASSERT_NOT_NULL(b);
  TEST_ASSERT_NULL(tcp_new());
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_close(a));
  struct tcp_pcb *again = tcp_new();  // a closed pcb returns its slot to the pool
  TEST_ASSERT_NOT_NULL(again);
  TEST_ASSERT_EQUAL_INT(2, fake_lwip_leaks());
  tcp_abort(again);
  tcp_abort(b);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

static void test_pbuf_pool_exhaustion_returns_null_and_free_returns_nodes(void) {
  fake_lwip_set_pbuf_pool(2);
  struct pbuf *big = pbuf_alloc(PBUF_RAW, 2 * PBUF_POOL_BUFSIZE - 10, PBUF_POOL);
  TEST_ASSERT_NOT_NULL(big);
  TEST_ASSERT_NOT_NULL(big->next);
  TEST_ASSERT_NULL(big->next->next);
  TEST_ASSERT_EQUAL_UINT16(2 * PBUF_POOL_BUFSIZE - 10, big->tot_len);
  TEST_ASSERT_EQUAL_UINT16(PBUF_POOL_BUFSIZE, big->len);
  TEST_ASSERT_EQUAL_UINT(0, fake_lwip_pbuf_pool_available());
  TEST_ASSERT_NULL(pbuf_alloc(PBUF_RAW, 1, PBUF_POOL));
  TEST_ASSERT_EQUAL_UINT8(2, pbuf_free(big));
  TEST_ASSERT_EQUAL_UINT(2, fake_lwip_pbuf_pool_available());
  // A request needing three nodes fails whole and takes nothing from the pool.
  TEST_ASSERT_NULL(pbuf_alloc(PBUF_RAW, 2 * PBUF_POOL_BUFSIZE + 1, PBUF_POOL));
  TEST_ASSERT_EQUAL_UINT(2, fake_lwip_pbuf_pool_available());
  struct pbuf *p = pbuf_alloc(PBUF_RAW, 100, PBUF_POOL);
  TEST_ASSERT_NOT_NULL(p);
  TEST_ASSERT_EQUAL_UINT8(1, pbuf_free(p));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

static void test_pbuf_copy_partial_walks_the_chain(void) {
  uint8_t src[PBUF_POOL_BUFSIZE + 20];
  for (size_t i = 0; i < sizeof src; ++i) {
    src[i] = (uint8_t)(i * 7u);
  }
  struct pbuf *p = pbuf_alloc(PBUF_RAW, (u16_t)sizeof src, PBUF_POOL);
  TEST_ASSERT_NOT_NULL(p);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, pbuf_take(p, src, (u16_t)sizeof src));
  uint8_t out[40];
  // Straddles the node boundary.
  TEST_ASSERT_EQUAL_UINT16(40, pbuf_copy_partial(p, out, 40, PBUF_POOL_BUFSIZE - 20));
  TEST_ASSERT_EQUAL_MEMORY(src + PBUF_POOL_BUFSIZE - 20, out, 40);
  TEST_ASSERT_EQUAL_UINT16(0, pbuf_copy_partial(p, out, 10, (u16_t)sizeof src));
  TEST_ASSERT_EQUAL_UINT16(5, pbuf_copy_partial(p, out, 10, (u16_t)(sizeof src - 5)));
  pbuf_free(p);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

// ---- pbuf contract checks --------------------------------------------------------------------

static void test_double_pbuf_free_fails(void) {
  struct pbuf *p = pbuf_alloc(PBUF_RAW, 10, PBUF_RAM);
  TEST_ASSERT_NOT_NULL(p);
  pbuf_free(p);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
  pbuf_free(p);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_NOT_NULL(strstr(fake_lwip_last_violation(), "double free"));
}

static void test_pbuf_ref_keeps_it_alive_and_ref_after_free_fails(void) {
  struct pbuf *p = pbuf_alloc(PBUF_RAW, 10, PBUF_RAM);
  pbuf_ref(p);
  TEST_ASSERT_EQUAL_UINT8(0, pbuf_free(p));  // one reference left
  TEST_ASSERT_EQUAL_INT(1, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT8(1, pbuf_free(p));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
  pbuf_ref(p);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
}

// ---- tcp contract checks ---------------------------------------------------------------------

static void test_tcp_write_after_abort_fails(void) {
  struct tcp_pcb *pcb = established();
  tcp_abort(pcb);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
  (void)tcp_write(pcb, "x", 1, TCP_WRITE_FLAG_COPY);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_NOT_NULL(strstr(fake_lwip_last_violation(), "tcp_write"));
}

static void test_calls_after_close_fail(void) {
  struct tcp_pcb *pcb = established();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_close(pcb));
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
  tcp_arg(pcb, NULL);
  (void)tcp_output(pcb);
  tcp_recved(pcb, 1);
  (void)tcp_close(pcb);
  TEST_ASSERT_EQUAL_UINT(4, s_hook_hits);
}

static void test_recv_abrt_then_any_call_fails(void) {
  struct tcp_pcb *pcb = established();
  c.abort_in_recv = 1;
  TEST_ASSERT_EQUAL_INT8(ERR_ABRT, fake_tcp_deliver(pcb, "abc", 3, 0));
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);  // correct protocol: abort and return ERR_ABRT
  tcp_recved(pcb, 3);                      // a client that keeps using the freed pcb
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_abort_must_be_paired_with_err_abrt(void) {
  struct tcp_pcb *pcb = established();
  c.abort_in_recv = 1;
  c.abort_return = ERR_OK;  // aborted, but tells lwIP everything is fine
  (void)fake_tcp_deliver(pcb, "abc", 3, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_NOT_NULL(strstr(fake_lwip_last_violation(), "did not return ERR_ABRT"));
}

static void test_err_abrt_without_abort_fails(void) {
  struct tcp_pcb *pcb = established();
  c.recv_result = ERR_ABRT;  // claims abort, never called tcp_abort()
  (void)fake_tcp_deliver(pcb, "abc", 3, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_NOT_NULL(strstr(fake_lwip_last_violation(), "without tcp_abort"));
}

static void test_over_tcp_recved_fails(void) {
  struct tcp_pcb *pcb = established();
  c.ack_bytes = 0;
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, "abcdef", 6, 0));
  TEST_ASSERT_EQUAL_UINT(6, fake_tcp_unacked_delivered(pcb));
  tcp_recved(pcb, 6);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);  // exactly what was delivered is fine
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  tcp_recved(pcb, 1);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  tcp_abort(pcb);
}

static void test_err_callback_pcb_is_gone(void) {
  struct tcp_pcb *pcb = established();
  fake_tcp_peer_reset(pcb);
  TEST_ASSERT_EQUAL_INT(1, c.err_calls);
  TEST_ASSERT_EQUAL_INT8(ERR_RST, c.last_err);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);       // a client that does not touch it is fine
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());  // lwIP already freed it: nothing to close
  (void)tcp_write(pcb, "x", 1, TCP_WRITE_FLAG_COPY);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
}

static void test_close_inside_err_callback_fails(void) {
  struct tcp_pcb *pcb = established();
  c.close_in_err = 1;
  fake_tcp_peer_abort_err(pcb, ERR_ABRT);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_NOT_NULL(strstr(fake_lwip_last_violation(), "tcp_close"));
}

static void test_cleared_err_callback_is_not_called(void) {
  struct tcp_pcb *pcb = established();
  TEST_ASSERT_FALSE(lwip_tcp_detach_and_close(pcb));  // detaches every callback, then closes
  fake_tcp_peer_reset(pcb);                           // closed pcb: lwIP has no callback to run
  TEST_ASSERT_EQUAL_INT(0, c.err_calls);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

static void test_tcp_close_failure_falls_back_to_abort(void) {
  struct tcp_pcb *pcb = established();
  fake_tcp_fail_next_close(ERR_MEM, 1);
  TEST_ASSERT_TRUE(lwip_tcp_detach_and_close(pcb));  // had to abort: caller returns ERR_ABRT
  TEST_ASSERT_EQUAL_INT8(ERR_ABRT, lwip_tcp_callback_result(true));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

static void test_connect_twice_fails(void) {
  struct tcp_pcb *pcb = new_client_pcb();
  ip_addr_t addr;
  ip4addr_aton("10.0.0.2", &addr);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_connect(pcb, &addr, 5810, cb_connected));
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  uint16_t port = 0;
  const ip4_addr_t *seen = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(seen);
  TEST_ASSERT_EQUAL_UINT32(addr.addr, seen->addr);
  TEST_ASSERT_EQUAL_UINT16(5810, port);
  TEST_ASSERT_EQUAL_INT(SYN_SENT, pcb->state);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
  (void)tcp_connect(pcb, &addr, 5810, cb_connected);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  tcp_abort(pcb);
}

static void test_connect_result_override_and_accept(void) {
  struct tcp_pcb *pcb = new_client_pcb();
  ip_addr_t addr;
  ip4addr_aton("10.0.0.2", &addr);
  fake_tcp_set_connect_result(ERR_RTE);
  TEST_ASSERT_EQUAL_INT8(ERR_RTE, tcp_connect(pcb, &addr, 1, cb_connected));
  TEST_ASSERT_EQUAL_INT(CLOSED, pcb->state);
  fake_tcp_set_connect_result(ERR_OK);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_connect(pcb, &addr, 1, cb_connected));
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_INT(1, c.connected_calls);
  TEST_ASSERT_EQUAL_INT(ESTABLISHED, pcb->state);
  tcp_abort(pcb);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

static void test_tcp_new_pcb_leak_is_counted(void) {
  struct tcp_pcb *pcb = tcp_new();
  TEST_ASSERT_EQUAL_INT(1, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_INT(TCP_PRIO_NORMAL, fake_tcp_prio(pcb));
  tcp_setprio(pcb, TCP_PRIO_MAX);
  TEST_ASSERT_EQUAL_INT(TCP_PRIO_MAX, fake_tcp_prio(pcb));
  tcp_abort(pcb);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  struct pbuf *p = pbuf_alloc(PBUF_RAW, 4, PBUF_RAM);
  TEST_ASSERT_EQUAL_INT(1, fake_lwip_leaks());
  pbuf_free(p);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

// ---- writes ----------------------------------------------------------------------------------

static void test_fail_write_number_fails_only_the_third_write(void) {
  struct tcp_pcb *pcb = established();
  fake_tcp_fail_write_number(3, ERR_MEM);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_write(pcb, "a", 1, TCP_WRITE_FLAG_COPY));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_write(pcb, "b", 1, TCP_WRITE_FLAG_COPY));
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, tcp_write(pcb, "c", 1, TCP_WRITE_FLAG_COPY));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_write(pcb, "d", 1, TCP_WRITE_FLAG_COPY));
  TEST_ASSERT_EQUAL_UINT(4, fake_tcp_write_calls(pcb));
  uint8_t out[8];
  TEST_ASSERT_EQUAL_size_t(3, fake_tcp_take_written(pcb, out, sizeof out));
  TEST_ASSERT_EQUAL_MEMORY("abd", out, 3);
  tcp_abort(pcb);
}

static void test_fail_next_write_counts_down(void) {
  struct tcp_pcb *pcb = established();
  fake_tcp_fail_next_write(ERR_MEM, 2);
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, tcp_write(pcb, "a", 1, TCP_WRITE_FLAG_COPY));
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, tcp_write(pcb, "a", 1, TCP_WRITE_FLAG_COPY));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_write(pcb, "a", 1, TCP_WRITE_FLAG_COPY));
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, tcp_output(pcb));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_output(pcb));
  TEST_ASSERT_EQUAL_UINT(2, fake_tcp_output_calls(pcb));
  tcp_abort(pcb);
}

static void test_send_buffer_limit_and_ack(void) {
  struct tcp_pcb *pcb = established();
  fake_lwip_set_sndbuf(10);
  TEST_ASSERT_EQUAL_UINT16(10, tcp_sndbuf(pcb));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_write(pcb, "123456", 6, TCP_WRITE_FLAG_COPY));
  TEST_ASSERT_EQUAL_UINT16(4, tcp_sndbuf(pcb));
  TEST_ASSERT_EQUAL_UINT16(1, tcp_sndqueuelen(pcb));
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, tcp_write(pcb, "789012", 6, TCP_WRITE_FLAG_COPY));
  uint8_t out[4];
  TEST_ASSERT_EQUAL_size_t(4, fake_tcp_take_written(pcb, out, sizeof out));  // the peer ACKs 4
  TEST_ASSERT_EQUAL_size_t(2, fake_tcp_written_len(pcb));
  TEST_ASSERT_EQUAL_UINT16(8, tcp_sndbuf(pcb));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_write(pcb, "789012", 6, TCP_WRITE_FLAG_COPY));
  tcp_abort(pcb);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

// ---- inbound data ----------------------------------------------------------------------------

static void test_deliver_splits_into_segments(void) {
  struct tcp_pcb *pcb = established();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, "0123456789", 10, 3));
  TEST_ASSERT_EQUAL_INT(4, c.recv_calls);
  TEST_ASSERT_EQUAL_size_t(3, c.seg_lens[0]);
  TEST_ASSERT_EQUAL_size_t(1, c.seg_lens[3]);
  TEST_ASSERT_EQUAL_size_t(10, c.total);
  TEST_ASSERT_EQUAL_MEMORY("0123456789", c.data, 10);
  TEST_ASSERT_EQUAL_UINT(10, fake_tcp_acked_window(pcb));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  tcp_abort(pcb);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_deliver_chain_uses_multi_node_pbufs(void) {
  struct tcp_pcb *pcb = established();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver_chain(pcb, "abcdefghij", 10, 0, 4));
  TEST_ASSERT_EQUAL_INT(1, c.recv_calls);
  TEST_ASSERT_EQUAL_MEMORY("abcdefghij", c.data, 10);  // copy_partial walked 3 nodes
  tcp_abort(pcb);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

static void test_refused_pbuf_is_kept_and_redelivered(void) {
  struct tcp_pcb *pcb = established();
  c.recv_result = ERR_MEM;
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, fake_tcp_deliver(pcb, "abcdef", 6, 0));
  TEST_ASSERT_EQUAL_size_t(6, fake_tcp_held_bytes(pcb));
  TEST_ASSERT_EQUAL_UINT(6, fake_tcp_unacked_delivered(pcb));  // refused data is not acked
  TEST_ASSERT_EQUAL_INT(2, fake_lwip_leaks());  // the pcb, and the pbuf the fake holds
  c.recv_result = ERR_OK;
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_redeliver_held(pcb));
  TEST_ASSERT_EQUAL_INT(2, c.recv_calls);
  TEST_ASSERT_EQUAL_size_t(0, fake_tcp_held_bytes(pcb));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));  // counted once, not twice
  TEST_ASSERT_EQUAL_MEMORY("abcdef", c.data, 6);
  tcp_abort(pcb);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

static void test_freeing_a_refused_pbuf_fails(void) {
  struct tcp_pcb *pcb = established();
  c.recv_result = ERR_MEM;
  (void)fake_tcp_deliver(pcb, "abc", 3, 0);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
  pbuf_free(c.last_p);  // lwIP kept it: the client must not free it as well
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_NOT_NULL(strstr(fake_lwip_last_violation(), "lwIP kept"));
}

static void test_abort_drops_a_refused_pbuf(void) {
  struct tcp_pcb *pcb = established();
  c.recv_result = ERR_MEM;
  (void)fake_tcp_deliver(pcb, "abc", 3, 0);
  tcp_abort(pcb);  // lwIP drops what it was holding along with the pcb
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

static err_t cb_free_and_refuse(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  (void)arg;
  (void)pcb;
  (void)err;
  if (p != NULL) {
    pbuf_free(p);  // a client that frees AND returns an error: lwIP would redeliver freed memory
  }
  return ERR_MEM;
}

static void test_free_and_refuse_fails(void) {
  struct tcp_pcb *pcb = established();
  tcp_recv(pcb, cb_free_and_refuse);
  (void)fake_tcp_deliver(pcb, "abc", 3, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_NOT_NULL(strstr(fake_lwip_last_violation(), "freed the pbuf yet returned an error"));
}

static void test_deliver_while_holding_fails(void) {
  struct tcp_pcb *pcb = established();
  c.recv_result = ERR_MEM;
  (void)fake_tcp_deliver(pcb, "abc", 3, 0);
  (void)fake_tcp_deliver(pcb, "def", 3, 0);
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  tcp_abort(pcb);
}

static void test_peer_close_delivers_fin(void) {
  struct tcp_pcb *pcb = established();
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(c.fin_seen);
  tcp_abort(pcb);
}

static void test_default_recv_handler_acks_and_frees(void) {
  struct tcp_pcb *pcb = established();
  tcp_recv(pcb, NULL);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, "abcdef", 6, 0));
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
  TEST_ASSERT_EQUAL_INT(1, fake_lwip_leaks());  // only the pcb
  tcp_abort(pcb);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);
}

// ---- udp -------------------------------------------------------------------------------------

static struct pbuf *s_udp_got;
static u16_t s_udp_port;
static u32_t s_udp_from;

static void cb_udp(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr,
                   u16_t port) {
  (void)arg;
  (void)pcb;
  s_udp_got = p;
  s_udp_port = port;
  s_udp_from = ip4_addr_get_u32(ip_2_ip4(addr));
}

static void test_udp_send_receive_and_leaks(void) {
  struct udp_pcb *u = udp_new();
  TEST_ASSERT_NOT_NULL(u);
  TEST_ASSERT_EQUAL_INT(1, fake_lwip_leaks());
  struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, 5, PBUF_RAM);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, pbuf_take(p, "hello", 5));
  ip_addr_t to;
  ip4addr_aton("172.22.11.1", &to);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, udp_sendto(u, p, &to, 6810));
  pbuf_free(p);  // udp_sendto does not take ownership
  uint8_t out[16];
  ip4_addr_t dest;
  uint16_t port = 0;
  TEST_ASSERT_EQUAL_size_t(5, fake_udp_take_sent(out, sizeof out, &dest, &port));
  TEST_ASSERT_EQUAL_MEMORY("hello", out, 5);
  TEST_ASSERT_EQUAL_UINT32(to.addr, dest.addr);
  TEST_ASSERT_EQUAL_UINT16(6810, port);
  TEST_ASSERT_EQUAL_size_t(0, fake_udp_take_sent(out, sizeof out, NULL, NULL));

  udp_recv(u, cb_udp, NULL);
  fake_udp_deliver("xyz", 3, to, 5805);
  TEST_ASSERT_NOT_NULL(s_udp_got);
  TEST_ASSERT_EQUAL_UINT16(5805, s_udp_port);
  TEST_ASSERT_EQUAL_UINT32(to.addr, s_udp_from);
  pbuf_free(s_udp_got);
  s_udp_got = NULL;

  fake_udp_fail_next_send(ERR_MEM, 1);
  p = pbuf_alloc(PBUF_TRANSPORT, 1, PBUF_RAM);
  TEST_ASSERT_EQUAL_INT8(ERR_MEM, udp_sendto(u, p, &to, 1));
  pbuf_free(p);
  TEST_ASSERT_EQUAL_UINT(0, s_hook_hits);

  fake_lwip_fail_next_pbuf_alloc(1);
  TEST_ASSERT_NULL(pbuf_alloc(PBUF_TRANSPORT, 1, PBUF_RAM));
  p = pbuf_alloc(PBUF_TRANSPORT, 1, PBUF_RAM);
  TEST_ASSERT_NOT_NULL(p);
  pbuf_free(p);

  udp_remove(u);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  udp_recv(u, cb_udp, NULL);  // use after remove
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
}

// ---- addresses -------------------------------------------------------------------------------

static void test_ip4addr_aton_and_ntoa(void) {
  ip4_addr_t a;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton("192.168.1.2", &a));
  uint8_t bytes[4];
  memcpy(bytes, &a.addr, 4);  // network order: first octet first, whatever the host order is
  TEST_ASSERT_EQUAL_UINT8(192, bytes[0]);
  TEST_ASSERT_EQUAL_UINT8(2, bytes[3]);
  char text[16];
  TEST_ASSERT_EQUAL_STRING("192.168.1.2", ip4addr_ntoa_r(&a, text, sizeof text));
  TEST_ASSERT_NULL(ip4addr_ntoa_r(&a, text, 5));
  TEST_ASSERT_EQUAL_INT(0, ip4addr_aton("", &a));
  TEST_ASSERT_EQUAL_INT(0, ip4addr_aton("1.2.3", &a));
  TEST_ASSERT_EQUAL_INT(0, ip4addr_aton("1.2.3.4.5", &a));
  TEST_ASSERT_EQUAL_INT(0, ip4addr_aton("1.2.3.256", &a));
  TEST_ASSERT_EQUAL_INT(0, ip4addr_aton("1.2.3.x", &a));
  TEST_ASSERT_EQUAL_INT(0, ip4addr_aton("1.2.3.4 ", &a));
  ip4_addr_t any;
  any.addr = 0;
  TEST_ASSERT_TRUE(ip4_addr_isany_val(any));
  struct netif nif;
  memset(&nif, 0, sizeof nif);
  TEST_ASSERT_TRUE(ip4_addr_isany_val(*netif_ip4_gw(&nif)));
}

// ---- clock, tusb, platform shims -------------------------------------------------------------

static void test_clock_moves_only_when_told(void) {
  TEST_ASSERT_EQUAL_UINT32(0, uptime_ms());
  TEST_ASSERT_EQUAL_UINT32(0, uptime_ms());  // reading never advances it
  fake_clock_advance_ms(1500);
  TEST_ASSERT_EQUAL_UINT32(1500, uptime_ms());
  TEST_ASSERT_EQUAL_UINT64(1500000u, to_us_since_boot(get_absolute_time()));
  absolute_time_t deadline = make_timeout_time_ms(250);
  TEST_ASSERT_EQUAL_INT64(250000, absolute_time_diff_us(get_absolute_time(), deadline));
  fake_clock_advance_ms(251);
  TEST_ASSERT_TRUE(absolute_time_diff_us(get_absolute_time(), deadline) < 0);
  fake_lwip_reset();
  TEST_ASSERT_EQUAL_UINT64(0, fake_clock_now_us());
}

static void test_clock_wraps_at_2_pow_32_ms(void) {
  fake_clock_set_us(0xFFFFFFFFull * 1000u);
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, uptime_ms());
  absolute_time_t deadline = make_timeout_time_ms(10);
  TEST_ASSERT_EQUAL_UINT32(9u, to_ms_since_boot(deadline));  // the 32-bit ms count wrapped
  TEST_ASSERT_EQUAL_INT64(10000, absolute_time_diff_us(get_absolute_time(), deadline));
  fake_clock_advance_ms(2);
  TEST_ASSERT_EQUAL_UINT32(1u, uptime_ms());
  const uint64_t expect_us = 0x100000000ull * 1000u + 1000u;
  TEST_ASSERT_EQUAL_UINT64(expect_us, time_us_64());
  TEST_ASSERT_EQUAL_UINT32((uint32_t)(expect_us & 0xFFFFFFFFull), time_us_32());
  fake_clock_set_us(0xFFFFFFFFull);
  fake_clock_advance_ms(1);  // time_us_32 wraps independently of the ms count
  TEST_ASSERT_EQUAL_UINT32(999u, time_us_32());
}

static void test_tusb_and_unique_id_shims(void) {
  TEST_ASSERT_TRUE(tud_ready());
  fake_tusb_set_ready(0);
  TEST_ASSERT_FALSE(tud_ready());
  TEST_ASSERT_TRUE(tud_network_can_xmit(64));
  fake_tusb_set_can_xmit(0);
  TEST_ASSERT_FALSE(tud_network_can_xmit(64));
  tud_network_xmit(NULL, 0);
  tud_network_recv_renew();
  TEST_ASSERT_EQUAL_UINT(1, fake_tusb_xmit_count());
  TEST_ASSERT_EQUAL_UINT(1, fake_tusb_recv_renew_count());
  fake_tusb_reset();
  TEST_ASSERT_TRUE(tud_ready());
  TEST_ASSERT_EQUAL_UINT(0, fake_tusb_xmit_count());
  char id[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
  pico_get_unique_board_id_string(id, sizeof id);
  TEST_ASSERT_EQUAL_STRING("E66138A3C1B2D4F5", id);
}

// ---- thread rule -----------------------------------------------------------------------------

static void other_thread_allocates(void *arg) {
  struct pbuf *p = pbuf_alloc(PBUF_RAW, 1, PBUF_RAM);
  *(struct pbuf **)arg = p;
}

static void test_call_from_another_thread_fails(void) {
  struct pbuf *p = NULL;
  TEST_ASSERT_EQUAL_INT(0, fake_thread_run_and_join(other_thread_allocates, &p));
  TEST_ASSERT_EQUAL_UINT(1, s_hook_hits);
  TEST_ASSERT_NOT_NULL(strstr(fake_lwip_last_violation(), "thread"));
  fake_lwip_reset();  // the node the other thread took is dropped with the rest
}

// ---- the hook --------------------------------------------------------------------------------

static void test_violations_are_counted_and_reset_clears_them(void) {
  struct pbuf *p = pbuf_alloc(PBUF_RAW, 1, PBUF_RAM);
  pbuf_free(p);
  pbuf_free(p);
  TEST_ASSERT_EQUAL_UINT(1, fake_lwip_violation_count());
  fake_lwip_reset();
  TEST_ASSERT_EQUAL_UINT(0, fake_lwip_violation_count());
  TEST_ASSERT_EQUAL_STRING("", fake_lwip_last_violation());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_pcb_pool_exhaustion_returns_null);
  RUN_TEST(test_pbuf_pool_exhaustion_returns_null_and_free_returns_nodes);
  RUN_TEST(test_pbuf_copy_partial_walks_the_chain);
  RUN_TEST(test_double_pbuf_free_fails);
  RUN_TEST(test_pbuf_ref_keeps_it_alive_and_ref_after_free_fails);
  RUN_TEST(test_tcp_write_after_abort_fails);
  RUN_TEST(test_calls_after_close_fail);
  RUN_TEST(test_recv_abrt_then_any_call_fails);
  RUN_TEST(test_abort_must_be_paired_with_err_abrt);
  RUN_TEST(test_err_abrt_without_abort_fails);
  RUN_TEST(test_over_tcp_recved_fails);
  RUN_TEST(test_err_callback_pcb_is_gone);
  RUN_TEST(test_close_inside_err_callback_fails);
  RUN_TEST(test_cleared_err_callback_is_not_called);
  RUN_TEST(test_tcp_close_failure_falls_back_to_abort);
  RUN_TEST(test_connect_twice_fails);
  RUN_TEST(test_connect_result_override_and_accept);
  RUN_TEST(test_tcp_new_pcb_leak_is_counted);
  RUN_TEST(test_fail_write_number_fails_only_the_third_write);
  RUN_TEST(test_fail_next_write_counts_down);
  RUN_TEST(test_send_buffer_limit_and_ack);
  RUN_TEST(test_deliver_splits_into_segments);
  RUN_TEST(test_deliver_chain_uses_multi_node_pbufs);
  RUN_TEST(test_refused_pbuf_is_kept_and_redelivered);
  RUN_TEST(test_freeing_a_refused_pbuf_fails);
  RUN_TEST(test_abort_drops_a_refused_pbuf);
  RUN_TEST(test_free_and_refuse_fails);
  RUN_TEST(test_deliver_while_holding_fails);
  RUN_TEST(test_peer_close_delivers_fin);
  RUN_TEST(test_default_recv_handler_acks_and_frees);
  RUN_TEST(test_udp_send_receive_and_leaks);
  RUN_TEST(test_ip4addr_aton_and_ntoa);
  RUN_TEST(test_clock_moves_only_when_told);
  RUN_TEST(test_clock_wraps_at_2_pow_32_ms);
  RUN_TEST(test_tusb_and_unique_id_shims);
  RUN_TEST(test_call_from_another_thread_fails);
  RUN_TEST(test_violations_are_counted_and_reset_clears_them);
  return UNITY_END();
}
