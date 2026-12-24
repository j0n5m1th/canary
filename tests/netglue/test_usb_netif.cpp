// src/network/usb_netif.cpp, the real file, through the fake lwIP and the fake TinyUSB: the USB
// Ethernet link between TinyUSB's RNDIS driver and lwIP.
//
// The contracts pinned here are the ones a hang or a silent wedge on a real Systemcore taught:
// tud_network_recv_cb() returns true ONLY for a frame it queued (TinyUSB re-arms the OUT endpoint in
// exactly two places, so a true for an unqueued frame kills USB receive for good);
// service_traffic() renews once per drained frame; linkoutput_fn() queues and never calls tud_task();
// outgoing frames reach TinyUSB only through the transmit queue; canary_usb_task() refuses
// re-entry.
//
// The unit keeps everything in file statics (rings, rotation), so this executable has its own copy.
// Every case leaves both rings empty (tud_network_init_cb() in tearDown), except the rotation case
// which is last in main(): it ends with the rotation in a state the other cases do not expect.
//
// Not covered: the empty-frame and transmit-drop counters (they are never read or printed; the
// observable parts are the return values and the trace lines). debug_log_udp.cpp: test_debug_log_udp.

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "boot_trace.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "identity/device_identity.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/pbuf.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"
#include "network/network_candidates.h"
#include "network/usb_netif.h"
#include "nt4/networktables_ws.h"
#include "tusb.h"
#include "unity.h"

// ---- what the unit links against --------------------------------------------------------------

static bool s_nt4_connected;
static int s_nt4_start_calls;
static char s_nt4_start_host[32];
static uint16_t s_nt4_start_port;
static char s_nt4_start_name[16];

static unsigned s_note_usb_task_calls;
static uint32_t s_note_usb_task_now;
static unsigned s_note_reentry_calls;

static char s_trace_line[160];
static unsigned s_trace_lines;
static unsigned s_timeouts_checks;
static unsigned s_lwip_init_calls;

extern "C" {
void nt4_start(const char *server_ip, uint16_t port, const char *client_name) {
  ++s_nt4_start_calls;
  snprintf(s_nt4_start_host, sizeof s_nt4_start_host, "%s", server_ip);
  s_nt4_start_port = port;
  snprintf(s_nt4_start_name, sizeof s_nt4_start_name, "%s", client_name);
}
bool nt4_is_connected(void) {
  return s_nt4_connected;
}

void boot_trace_note_usb_task(uint32_t now_ms) {
  ++s_note_usb_task_calls;
  s_note_usb_task_now = now_ms;
}
void boot_trace_note_usb_task_reentry(void) {
  ++s_note_reentry_calls;
}

void debug_log_trace_linef(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vsnprintf(s_trace_line, sizeof s_trace_line, fmt, args);
  va_end(args);
  ++s_trace_lines;
}

void lwip_init(void) {
  ++s_lwip_init_calls;
}
void sys_check_timeouts(void) {
  ++s_timeouts_checks;
}
err_t etharp_output(struct netif *netif, struct pbuf *q, const ip4_addr_t *ipaddr) {
  (void)netif;
  (void)q;
  (void)ipaddr;
  return ERR_OK;
}
}

static struct netif *s_added_netif;
static unsigned s_default_calls, s_up_calls, s_link_up_calls;

extern "C" {
struct netif *netif_add(struct netif *netif, const ip4_addr_t *ipaddr, const ip4_addr_t *netmask,
                        const ip4_addr_t *gw, void *state, netif_init_fn init,
                        netif_input_fn input) {
  netif->ip_addr = *ipaddr;
  netif->netmask = *netmask;
  netif->gw = *gw;
  netif->state = state;
  netif->input = input;
  if (init(netif) != ERR_OK) {
    return NULL;
  }
  s_added_netif = netif;
  return netif;
}
void netif_set_addr(struct netif *netif, const ip4_addr_t *ipaddr, const ip4_addr_t *netmask,
                    const ip4_addr_t *gw) {
  netif->ip_addr = *ipaddr;
  netif->netmask = *netmask;
  netif->gw = *gw;
}
void netif_set_default(struct netif *netif) {
  (void)netif;
  ++s_default_calls;
}
void netif_set_up(struct netif *netif) {
  (void)netif;
  ++s_up_calls;
}
void netif_set_link_up(struct netif *netif) {
  (void)netif;
  ++s_link_up_calls;
}
}

// ethernet_input(): lwIP owns the pbuf on ERR_OK (the fake frees it); on an error the caller still
// owns it (usb_netif.cpp frees it, and the fake's double-free check proves exactly once).
#define MAX_SEEN 32
static unsigned s_eth_calls;
static unsigned s_eth_fail_mask;  // bit n set: the n-th call (0-based) returns ERR_MEM
static uint8_t s_eth_tag[MAX_SEEN];
static uint16_t s_eth_len[MAX_SEEN];
static int s_eth_content_ok[MAX_SEEN];
static struct netif *s_eth_netif;

static uint8_t frame_byte(unsigned tag, size_t i) {
  return static_cast<uint8_t>(tag + i);
}

extern "C" err_t ethernet_input(struct pbuf *p, struct netif *netif) {
  const unsigned n = s_eth_calls++;
  s_eth_netif = netif;
  if (n < MAX_SEEN) {
    static uint8_t copy[4000];
    const u16_t got = pbuf_copy_partial(p, copy, sizeof copy, 0);
    s_eth_tag[n] = got > 0 ? copy[0] : 0;
    s_eth_len[n] = p->tot_len;
    int ok = got == p->tot_len;
    for (size_t i = 0; ok && i < got; ++i) {
      ok = copy[i] == frame_byte(copy[0], i);
    }
    s_eth_content_ok[n] = ok;
  }
  if (n < 32 && (s_eth_fail_mask & (1u << n))) {
    return ERR_MEM;
  }
  pbuf_free(p);
  return ERR_OK;
}

// tud_network_xmit(): TinyUSB calls tud_network_xmit_cb to copy the frame out; record what it copies.
static unsigned s_sent;
static uint8_t s_sent_tag[64];
static uint16_t s_sent_len[64];
static int s_sent_content_ok[64];

static void xmit_hook(void *ref, unsigned short len) {
  static uint8_t buf[CFG_TUD_NET_MTU];
  const uint16_t n = tud_network_xmit_cb(buf, ref, len);
  if (s_sent < 64) {
    s_sent_tag[s_sent] = buf[0];
    s_sent_len[s_sent] = n;
    int ok = n == len;
    for (size_t i = 0; ok && i < n; ++i) {
      ok = buf[i] == frame_byte(buf[0], i);
    }
    s_sent_content_ok[s_sent] = ok;
  }
  ++s_sent;
}

// ---- fixture ----------------------------------------------------------------------------------

static void fail_hook(const char *msg) {
  TEST_FAIL_MESSAGE(msg);
}

void setUp(void) {
  fake_lwip_set_fail_hook(fail_hook);
  fake_lwip_reset();
  fake_tusb_reset();
  fake_tusb_set_xmit_hook(xmit_hook);
  s_eth_calls = 0;
  s_eth_fail_mask = 0;
  memset(s_eth_content_ok, 0, sizeof s_eth_content_ok);
  s_sent = 0;
  s_trace_lines = 0;
  s_trace_line[0] = '\0';
  s_timeouts_checks = 0;
  s_note_usb_task_calls = 0;
  s_note_reentry_calls = 0;
  init_lwip();
}

void tearDown(void) {
  tud_network_init_cb();  // drops whatever a case left queued, in both directions
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  TEST_ASSERT_TRUE(usb_netif_transmit_idle());
  fake_lwip_set_fail_hook(nullptr);
}

// A frame of `size` bytes whose byte i is tag + i, offered to tud_network_recv_cb().
static bool receive(unsigned tag, uint16_t size) {
  static uint8_t buf[4000];
  for (size_t i = 0; i < size; ++i) {
    buf[i] = frame_byte(tag, i);
  }
  return tud_network_recv_cb(buf, size);
}

// A frame of `len` bytes offered to the netif's linkoutput (lwIP's transmit path).
static err_t transmit(unsigned tag, uint16_t len) {
  static uint8_t buf[4000];
  for (size_t i = 0; i < len; ++i) {
    buf[i] = frame_byte(tag, i);
  }
  struct pbuf *p = pbuf_alloc(PBUF_RAW_TX, len, PBUF_RAM);
  TEST_ASSERT_NOT_NULL(p);
  pbuf_take(p, buf, len);
  struct netif *netif = canary_usb_netif();
  const err_t err = netif->linkoutput(netif, p);
  pbuf_free(p);  // lwIP's caller keeps ownership: the glue copies
  return err;
}

// ---- receive ----------------------------------------------------------------------------------

// BEHAVIOR: NT4-CONN-007
void test_a_received_frame_is_queued_and_handed_to_lwip_with_one_renew(void) {
  TEST_ASSERT_TRUE(receive(10, 60));
  TEST_ASSERT_EQUAL_UINT(0, s_eth_calls);  // queued only: lwIP is fed from the main loop
  TEST_ASSERT_EQUAL_UINT(0, fake_tusb_recv_renew_count());

  service_traffic();

  TEST_ASSERT_EQUAL_UINT(1, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT8(10, s_eth_tag[0]);
  TEST_ASSERT_EQUAL_UINT16(60, s_eth_len[0]);
  TEST_ASSERT_TRUE(s_eth_content_ok[0]);
  TEST_ASSERT_TRUE(s_eth_netif == canary_usb_netif());
  TEST_ASSERT_EQUAL_UINT(1, fake_tusb_recv_renew_count());
}

// BEHAVIOR: NT4-CONN-007
void test_a_full_size_frame_arrives_intact(void) {
  // The largest frame TinyUSB hands over (the MTU) must fit one PBUF_POOL buffer: the unit copies it
  // into the first node only, which is why the pool buffer is sized for a full frame.
  TEST_ASSERT_TRUE(receive(77, CFG_TUD_NET_MTU));
  service_traffic();
  TEST_ASSERT_EQUAL_UINT(1, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT16(CFG_TUD_NET_MTU, s_eth_len[0]);
  TEST_ASSERT_TRUE(s_eth_content_ok[0]);
}

// BEHAVIOR: NT4-CONN-007
void test_the_ring_takes_eight_frames_and_refuses_the_ninth(void) {
  for (unsigned i = 0; i < 8; ++i) {
    TEST_ASSERT_TRUE_MESSAGE(receive(i + 1, 64), "a frame the ring has room for was refused");
  }
  const unsigned pool_before = fake_lwip_pbuf_pool_available();
  s_trace_lines = 0;
  TEST_ASSERT_FALSE_MESSAGE(receive(9, 64), "true for a frame that was not queued");
  TEST_ASSERT_EQUAL_UINT(pool_before, fake_lwip_pbuf_pool_available());  // nothing was allocated
  TEST_ASSERT_EQUAL_UINT(1, s_trace_lines);
  TEST_ASSERT_NOT_NULL(strstr(s_trace_line, "USB frame dropped (total="));

  service_traffic();

  // Exactly the eight queued frames, in arrival order, one renew each. The refused one got none:
  // TinyUSB re-arms the endpoint itself when the callback returns false.
  TEST_ASSERT_EQUAL_UINT(8, s_eth_calls);
  for (unsigned i = 0; i < 8; ++i) {
    TEST_ASSERT_EQUAL_UINT8(i + 1, s_eth_tag[i]);
  }
  TEST_ASSERT_EQUAL_UINT(8, fake_tusb_recv_renew_count());
}

void test_the_ring_wraps_around_and_keeps_order(void) {
  unsigned next = 1, expect = 1;
  for (int round = 0; round < 5; ++round) {
    for (int i = 0; i < 5; ++i) {
      TEST_ASSERT_TRUE(receive(next++, 40));
    }
    s_eth_calls = 0;
    service_traffic();
    TEST_ASSERT_EQUAL_UINT(5, s_eth_calls);
    for (unsigned i = 0; i < 5; ++i) {
      TEST_ASSERT_EQUAL_UINT8(expect++, s_eth_tag[i]);
    }
  }
  // After the head has moved past the end of the ring, it still takes a full eight.
  for (unsigned i = 0; i < 8; ++i) {
    TEST_ASSERT_TRUE(receive(100 + i, 40));
  }
  TEST_ASSERT_FALSE(receive(200, 40));
}

// BEHAVIOR: NT4-CONN-007
void test_a_zero_length_frame_is_refused_and_allocates_nothing(void) {
  const unsigned pool_before = fake_lwip_pbuf_pool_available();
  static const uint8_t kByte = 0;
  TEST_ASSERT_FALSE_MESSAGE(tud_network_recv_cb(&kByte, 0), "true for a frame that was not queued");
  TEST_ASSERT_EQUAL_UINT(pool_before, fake_lwip_pbuf_pool_available());
  service_traffic();
  TEST_ASSERT_EQUAL_UINT(0, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT(0, fake_tusb_recv_renew_count());
}

// BEHAVIOR: NT4-CONN-007
void test_an_exhausted_pbuf_pool_refuses_the_frame_and_recovers(void) {
  fake_lwip_set_pbuf_pool(0);
  TEST_ASSERT_FALSE_MESSAGE(receive(1, 64), "true for a frame that was not queued");
  TEST_ASSERT_NOT_NULL(strstr(s_trace_line, "PBUF_POOL empty (total="));
  service_traffic();
  TEST_ASSERT_EQUAL_UINT(0, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT(0, fake_tusb_recv_renew_count());

  fake_lwip_set_pbuf_pool(8);
  TEST_ASSERT_TRUE(receive(2, 64));  // the next frame is not poisoned by the earlier refusal
  service_traffic();
  TEST_ASSERT_EQUAL_UINT(1, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT8(2, s_eth_tag[0]);
}

// BEHAVIOR: NT4-CONN-007
void test_every_accepted_frame_gets_exactly_one_renew(void) {
  for (unsigned i = 0; i < 5; ++i) {
    TEST_ASSERT_TRUE(receive(i, 90));
  }
  service_traffic();
  TEST_ASSERT_EQUAL_UINT(5, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT(5, fake_tusb_recv_renew_count());
  service_traffic();  // nothing left: no further renew, no further lwIP input
  TEST_ASSERT_EQUAL_UINT(5, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT(5, fake_tusb_recv_renew_count());
}

void test_lwip_timers_run_on_every_service_traffic_even_when_idle(void) {
  service_traffic();
  service_traffic();
  TEST_ASSERT_EQUAL_UINT(2, s_timeouts_checks);
}

// BEHAVIOR: NT4-CONN-007
void test_a_frame_lwip_rejects_is_freed_once_and_still_renewed(void) {
  s_eth_fail_mask = 0x2;  // the second frame fails
  for (unsigned i = 0; i < 3; ++i) {
    TEST_ASSERT_TRUE(receive(i + 1, 70));
  }
  service_traffic();  // the fake fails on a double free; tearDown fails on a leak
  TEST_ASSERT_EQUAL_UINT(3, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT(3, fake_tusb_recv_renew_count());
}

void test_init_cb_frees_queued_frames_and_empties_both_rings(void) {
  const unsigned pool_full = fake_lwip_pbuf_pool_available();
  for (unsigned i = 0; i < 3; ++i) {
    TEST_ASSERT_TRUE(receive(i + 1, 64));
  }
  fake_tusb_set_can_xmit(0);
  TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(1, 100));
  TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(2, 100));
  TEST_ASSERT_FALSE(usb_netif_transmit_idle());

  tud_network_init_cb();

  TEST_ASSERT_EQUAL_UINT(pool_full, fake_lwip_pbuf_pool_available());
  TEST_ASSERT_TRUE(usb_netif_transmit_idle());
  fake_tusb_set_can_xmit(1);
  transmit_queued_frames();
  service_traffic();
  TEST_ASSERT_EQUAL_UINT(0, s_sent);
  TEST_ASSERT_EQUAL_UINT(0, s_eth_calls);
  TEST_ASSERT_EQUAL_UINT(0, fake_tusb_recv_renew_count());

  // Both rings work again from slot 0.
  TEST_ASSERT_TRUE(receive(50, 64));
  service_traffic();
  TEST_ASSERT_EQUAL_UINT8(50, s_eth_tag[0]);
  TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(51, 64));
  TEST_ASSERT_EQUAL_UINT(1, s_sent);
  TEST_ASSERT_EQUAL_UINT8(51, s_sent_tag[0]);
}

// ---- transmit ---------------------------------------------------------------------------------

// BEHAVIOR: NT4-CONN-008
void test_a_frame_goes_out_through_tinyusb_with_its_bytes(void) {
  TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(5, 120));
  TEST_ASSERT_EQUAL_UINT(1, fake_tusb_xmit_count());
  TEST_ASSERT_EQUAL_UINT(1, s_sent);
  TEST_ASSERT_EQUAL_UINT16(120, s_sent_len[0]);
  TEST_ASSERT_TRUE(s_sent_content_ok[0]);
  TEST_ASSERT_TRUE(usb_netif_transmit_idle());
}

// BEHAVIOR: NT4-CONN-008
void test_a_frame_of_exactly_the_mtu_is_accepted_and_one_byte_more_is_not(void) {
  TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(1, CFG_TUD_NET_MTU));
  TEST_ASSERT_EQUAL_UINT16(CFG_TUD_NET_MTU, s_sent_len[0]);
  TEST_ASSERT_TRUE(s_sent_content_ok[0]);

  fake_tusb_set_can_xmit(0);
  TEST_ASSERT_EQUAL_INT(ERR_IF, transmit(2, CFG_TUD_NET_MTU + 1));
  TEST_ASSERT_TRUE_MESSAGE(usb_netif_transmit_idle(), "an oversize frame was queued anyway");
}

// BEHAVIOR: NT4-CONN-008
void test_a_frame_is_refused_with_err_use_while_usb_is_not_ready(void) {
  fake_tusb_set_ready(0);
  TEST_ASSERT_EQUAL_INT(ERR_USE, transmit(1, 100));
  TEST_ASSERT_EQUAL_UINT(0, s_sent);
  TEST_ASSERT_TRUE(usb_netif_transmit_idle());
  fake_tusb_set_ready(1);
  TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(2, 100));
  TEST_ASSERT_EQUAL_UINT(1, s_sent);
}

// BEHAVIOR: NT4-CONN-008
void test_a_busy_endpoint_queues_eight_frames_and_refuses_the_ninth_with_err_mem(void) {
  fake_tusb_set_can_xmit(0);
  for (unsigned i = 0; i < 8; ++i) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(ERR_OK, transmit(i + 1, 80 + i), "queue refused early");
  }
  TEST_ASSERT_EQUAL_INT(ERR_MEM, transmit(9, 80));
  TEST_ASSERT_FALSE(usb_netif_transmit_idle());
  // Nothing reached TinyUSB while it was busy, and the transmit path never ran the USB stack:
  // tud_task() is not re-entrant (calling it here hangs the board).
  TEST_ASSERT_EQUAL_UINT(0, fake_tusb_xmit_count());
  TEST_ASSERT_EQUAL_UINT(0, fake_tusb_task_count());

  fake_tusb_set_can_xmit(1);
  transmit_queued_frames();

  TEST_ASSERT_EQUAL_UINT(8, s_sent);  // the refused ninth is gone, the eight are in order
  for (unsigned i = 0; i < 8; ++i) {
    TEST_ASSERT_EQUAL_UINT8(i + 1, s_sent_tag[i]);
    TEST_ASSERT_EQUAL_UINT16(80 + i, s_sent_len[i]);
    TEST_ASSERT_TRUE(s_sent_content_ok[i]);
  }
  TEST_ASSERT_TRUE(usb_netif_transmit_idle());
  TEST_ASSERT_EQUAL_UINT(0, fake_tusb_task_count());
}

// BEHAVIOR: NT4-CONN-008
void test_queued_frames_are_sent_while_can_xmit_is_true_and_stop_when_it_is_not(void) {
  fake_tusb_set_can_xmit(0);
  for (unsigned i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(i + 1, 64));
  }
  transmit_queued_frames();  // still busy: nothing goes
  TEST_ASSERT_EQUAL_UINT(0, s_sent);

  // The RNDIS class has one buffer: each xmit makes it busy again, so one frame per release.
  fake_tusb_set_busy_after_xmit(1);
  fake_tusb_set_can_xmit(1);
  transmit_queued_frames();
  TEST_ASSERT_EQUAL_UINT(1, s_sent);
  TEST_ASSERT_FALSE(usb_netif_transmit_idle());
  transmit_queued_frames();  // busy again: no change
  TEST_ASSERT_EQUAL_UINT(1, s_sent);

  fake_tusb_set_can_xmit(1);
  transmit_queued_frames();
  TEST_ASSERT_EQUAL_UINT(2, s_sent);

  // With the endpoint free the rest drain in one call.
  fake_tusb_set_busy_after_xmit(0);
  fake_tusb_set_can_xmit(1);
  transmit_queued_frames();
  TEST_ASSERT_EQUAL_UINT(4, s_sent);
  for (unsigned i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL_UINT8(i + 1, s_sent_tag[i]);
  }
}

void test_nothing_is_sent_while_usb_is_not_ready_and_the_queue_is_kept(void) {
  fake_tusb_set_can_xmit(0);
  TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(1, 64));
  fake_tusb_set_ready(0);
  fake_tusb_set_can_xmit(1);
  transmit_queued_frames();
  TEST_ASSERT_EQUAL_UINT(0, s_sent);
  TEST_ASSERT_FALSE(usb_netif_transmit_idle());
  fake_tusb_set_ready(1);
  transmit_queued_frames();
  TEST_ASSERT_EQUAL_UINT(1, s_sent);
}

// BEHAVIOR: NT4-CONN-008
void test_the_transmit_queue_wraps_around_and_keeps_order(void) {
  fake_tusb_set_can_xmit(0);
  unsigned next = 1;
  for (int i = 0; i < 6; ++i) {
    TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(next++, 50 + (unsigned)i));
  }
  fake_tusb_set_busy_after_xmit(1);
  for (int i = 0; i < 4; ++i) {
    fake_tusb_set_can_xmit(1);
    transmit_queued_frames();
  }
  TEST_ASSERT_EQUAL_UINT(4, s_sent);
  fake_tusb_set_can_xmit(0);
  for (int i = 0; i < 6; ++i) {  // two left + six = a full queue, the slots wrapped past the end
    TEST_ASSERT_EQUAL_INT(ERR_OK, transmit(next++, 50));
  }
  TEST_ASSERT_EQUAL_INT(ERR_MEM, transmit(99, 50));
  fake_tusb_set_busy_after_xmit(0);
  fake_tusb_set_can_xmit(1);
  transmit_queued_frames();
  TEST_ASSERT_EQUAL_UINT(12, s_sent);
  for (unsigned i = 0; i < 12; ++i) {
    TEST_ASSERT_EQUAL_UINT8(i + 1, s_sent_tag[i]);
    TEST_ASSERT_TRUE(s_sent_content_ok[i]);
  }
}

// ---- the USB task and the netif ---------------------------------------------------------------

static int s_reentries;

static void reenter(void) {
  if (s_reentries++ ==
      0) {  // once: a guard that fails must show as a count, not as endless recursion
    canary_usb_task();
  }
}

void test_the_usb_task_runs_tud_task_once_and_reports_the_time(void) {
  fake_clock_advance_ms(1234);
  canary_usb_task();
  TEST_ASSERT_EQUAL_UINT(1, fake_tusb_task_count());
  TEST_ASSERT_EQUAL_UINT(1, s_note_usb_task_calls);
  TEST_ASSERT_EQUAL_UINT32(1234, s_note_usb_task_now);
  TEST_ASSERT_EQUAL_UINT(0, s_note_reentry_calls);
}

void test_the_usb_task_refuses_re_entry_and_reports_it(void) {
  s_reentries = 0;
  fake_tusb_set_task_hook(reenter);  // tud_task() calling back into the application
  canary_usb_task();
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, fake_tusb_task_count(), "tud_task() was re-entered");
  TEST_ASSERT_EQUAL_UINT(1, s_note_reentry_calls);
  TEST_ASSERT_EQUAL_UINT(1, s_note_usb_task_calls);

  // The refusal does not wedge the guard: the next, ordinary call runs.
  fake_tusb_set_task_hook(nullptr);
  canary_usb_task();
  TEST_ASSERT_EQUAL_UINT(2, fake_tusb_task_count());
  TEST_ASSERT_EQUAL_UINT(1, s_note_reentry_calls);
}

void test_init_lwip_adds_the_netif_on_the_first_candidates_addresses(void) {
  struct netif *netif = canary_usb_netif();
  TEST_ASSERT_TRUE(s_added_netif == netif);
  TEST_ASSERT_TRUE(s_lwip_init_calls >= 1);
  TEST_ASSERT_EQUAL_UINT32(g_network_candidates[0].self_ip.addr, netif->ip_addr.addr);
  TEST_ASSERT_EQUAL_UINT32(g_network_candidates[0].server_ip.addr, netif->gw.addr);
  TEST_ASSERT_EQUAL_UINT16(CFG_TUD_NET_MTU, netif->mtu);
  // A /29 on every candidate, so the mask the DHCP server hands out does not depend on which is up.
  const ip4_addr_t mask = INIT_IP4(255, 255, 255, 248);
  TEST_ASSERT_EQUAL_HEX32(mask.addr, netif->netmask.addr);
  TEST_ASSERT_TRUE(netif->input == ethernet_input);
  TEST_ASSERT_EQUAL_UINT8(6, netif->hwaddr_len);
  TEST_ASSERT_EQUAL_UINT8(tud_network_mac_address[5] ^ 0x01,
                          netif->hwaddr[5]);  // not the host's MAC
  char text[IP4ADDR_STRLEN_MAX];
  canary_netif_ip_text(text, sizeof text);
  TEST_ASSERT_EQUAL_STRING("172.27.0.2", text);

  ip4_addr_t answer = {0};
  TEST_ASSERT_TRUE(dns_query_proc("tiny.usb", &answer));
  TEST_ASSERT_EQUAL_UINT32(netif->ip_addr.addr, answer.addr);
  TEST_ASSERT_FALSE(dns_query_proc("example.com", &answer));
}

// Last: it leaves the rotation connected-once, which nothing can undo.
// BEHAVIOR: BOOT-004
void test_the_rotation_applies_each_candidate_to_the_netif_and_nt4_and_then_locks(void) {
  struct netif *netif = canary_usb_netif();
  s_nt4_connected = false;
  fake_clock_advance_ms(1000);
  s_nt4_start_calls = 0;
  static const uint8_t kRaw[DEVICE_RAW_ID_BYTES] = {1, 2, 3, 4, 5, 6, 7, 8};
  device_identity_init(kRaw);

  apply_network_candidate(0);
  TEST_ASSERT_EQUAL_INT(1, s_nt4_start_calls);
  TEST_ASSERT_EQUAL_STRING("172.27.0.1", s_nt4_start_host);
  TEST_ASSERT_EQUAL_UINT16(5810, s_nt4_start_port);
  char client_name[16];
  snprintf(client_name, sizeof client_name, "canary-%s", device_id());
  TEST_ASSERT_EQUAL_STRING(client_name, s_nt4_start_name);  // one name per board
  TEST_ASSERT_EQUAL_UINT32(g_network_candidates[0].self_ip.addr, netif->ip_addr.addr);
  TEST_ASSERT_EQUAL_UINT32(g_network_candidates[0].server_ip.addr, netif->gw.addr);
  NetworkProbeState state;
  canary_network_state(&state);
  TEST_ASSERT_FALSE(state.locked);
  TEST_ASSERT_EQUAL_UINT(0, state.index);
  TEST_ASSERT_EQUAL_UINT32(1, state.attempts);
  TEST_ASSERT_EQUAL_INT64(8000 * 1000, state.microseconds_left);

  fake_clock_advance_ms(7999);
  usb_netif_poll_rotation();
  TEST_ASSERT_EQUAL_INT(1, s_nt4_start_calls);  // not yet

  fake_clock_advance_ms(1);
  usb_netif_poll_rotation();  // the timeout passed: the next candidate
  TEST_ASSERT_EQUAL_INT(2, s_nt4_start_calls);
  TEST_ASSERT_EQUAL_STRING("172.26.0.1", s_nt4_start_host);
  TEST_ASSERT_EQUAL_UINT32(g_network_candidates[1].self_ip.addr, netif->ip_addr.addr);
  canary_network_state(&state);
  TEST_ASSERT_EQUAL_UINT(1, state.index);
  TEST_ASSERT_EQUAL_UINT32(2, state.attempts);

  s_nt4_connected = true;
  usb_netif_poll_rotation();
  canary_network_state(&state);
  TEST_ASSERT_TRUE(state.locked);
  fake_clock_advance_ms(60000);
  usb_netif_poll_rotation();  // locked: no more rotating
  TEST_ASSERT_EQUAL_INT(2, s_nt4_start_calls);
  TEST_ASSERT_EQUAL_UINT(1, state.index);

  // A link down for long enough moves on: the host may have renamed the adapter.
  s_nt4_connected = false;
  usb_netif_poll_rotation();
  fake_clock_advance_ms(30000);
  usb_netif_poll_rotation();
  TEST_ASSERT_EQUAL_INT(3, s_nt4_start_calls);
  canary_network_state(&state);
  TEST_ASSERT_FALSE(state.locked);
  TEST_ASSERT_TRUE(state.has_connected);
  TEST_ASSERT_EQUAL_UINT(2, state.index);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_received_frame_is_queued_and_handed_to_lwip_with_one_renew);
  RUN_TEST(test_a_full_size_frame_arrives_intact);
  RUN_TEST(test_the_ring_takes_eight_frames_and_refuses_the_ninth);
  RUN_TEST(test_the_ring_wraps_around_and_keeps_order);
  RUN_TEST(test_a_zero_length_frame_is_refused_and_allocates_nothing);
  RUN_TEST(test_an_exhausted_pbuf_pool_refuses_the_frame_and_recovers);
  RUN_TEST(test_every_accepted_frame_gets_exactly_one_renew);
  RUN_TEST(test_lwip_timers_run_on_every_service_traffic_even_when_idle);
  RUN_TEST(test_a_frame_lwip_rejects_is_freed_once_and_still_renewed);
  RUN_TEST(test_init_cb_frees_queued_frames_and_empties_both_rings);
  RUN_TEST(test_a_frame_goes_out_through_tinyusb_with_its_bytes);
  RUN_TEST(test_a_frame_of_exactly_the_mtu_is_accepted_and_one_byte_more_is_not);
  RUN_TEST(test_a_frame_is_refused_with_err_use_while_usb_is_not_ready);
  RUN_TEST(test_a_busy_endpoint_queues_eight_frames_and_refuses_the_ninth_with_err_mem);
  RUN_TEST(test_queued_frames_are_sent_while_can_xmit_is_true_and_stop_when_it_is_not);
  RUN_TEST(test_nothing_is_sent_while_usb_is_not_ready_and_the_queue_is_kept);
  RUN_TEST(test_the_transmit_queue_wraps_around_and_keeps_order);
  RUN_TEST(test_the_usb_task_runs_tud_task_once_and_reports_the_time);
  RUN_TEST(test_the_usb_task_refuses_re_entry_and_reports_it);
  RUN_TEST(test_init_lwip_adds_the_netif_on_the_first_candidates_addresses);
  RUN_TEST(test_the_rotation_applies_each_candidate_to_the_netif_and_nt4_and_then_locks);
  return UNITY_END();
}
