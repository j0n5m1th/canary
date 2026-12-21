// src/debug_log_udp.cpp, the real file, through the fake lwIP and the fake TinyUSB: the queue that
// turns log lines into UDP datagrams to the peer host.
//
// What is pinned: a line leaves only when the gateway is set, the USB link is ready and idle, and it
// is truncated at the queue line maximum; a full queue drops the newest line; a failed pbuf_alloc or
// udp_sendto neither leaks a pbuf nor counts as sent.
//
// The module keeps its queue in file statics and has no teardown, so every case starts by draining
// it, and setUp() re-creates the pcb after fake_lwip_reset() (which frees the old one).

#include <cstdio>
#include <cstring>

#include "debug_log_udp.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"
#include "unity.h"

constexpr size_t kLineMax = 224;  // DEBUG_LOG_QUEUE_LINE_MAX
constexpr size_t kQueueLen = 20;  // DEBUG_LOG_QUEUE_LEN
constexpr uint16_t kPort = 6810;

static bool s_transmit_idle;
static debug_log_transport_t s_registered;

extern "C" {
void debug_log_set_transport(debug_log_transport_t transport) {
  s_registered = transport;
}
}

bool usb_netif_transmit_idle(void) {
  return s_transmit_idle;
}

static struct netif s_netif;
static int s_baseline_leaks;

static void fail_hook(const char *msg) {
  TEST_FAIL_MESSAGE(msg);
}

static ip4_addr_t addr(uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  ip4_addr_t out;
  out.addr = (uint32_t)a | ((uint32_t)b << 8) | ((uint32_t)c << 16) | ((uint32_t)d << 24);
  return out;
}

static void drain_everything(void) {
  uint8_t sink[kLineMax + 1];
  for (size_t i = 0; i < kQueueLen + 1; ++i) {
    debug_log_udp_drain();
    fake_udp_take_sent(sink, sizeof sink, nullptr, nullptr);
  }
}

void setUp(void) {
  fake_lwip_set_fail_hook(fail_hook);
  fake_lwip_reset();
  fake_tusb_reset();
  s_transmit_idle = true;
  s_registered = nullptr;
  memset(&s_netif, 0, sizeof s_netif);
  s_netif.gw = addr(172, 22, 11, 1);
  drain_everything();
  TEST_ASSERT_TRUE(debug_log_udp_init(&s_netif, debug_log_udp_transport));
  s_baseline_leaks = fake_lwip_leaks();  // the module's own pcb
}

void tearDown(void) {
  drain_everything();
  TEST_ASSERT_EQUAL_INT(s_baseline_leaks, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

static void queue(const char *text) {
  debug_log_udp_transport(text, strlen(text));
}

static size_t take(uint8_t *out, size_t cap, ip4_addr_t *to, uint16_t *port) {
  return fake_udp_take_sent(out, cap, to, port);
}

void test_init_registers_the_transport_and_opens_a_socket(void) {
  TEST_ASSERT_TRUE(s_registered == debug_log_udp_transport);
  debug_log_udp_stats_t stats;
  debug_log_udp_get_stats(&stats);
  TEST_ASSERT_TRUE(stats.socket_ready);
}

void test_a_line_goes_unicast_to_the_gateway_on_the_log_port(void) {
  queue("hello");
  TEST_ASSERT_FALSE(debug_log_udp_queue_idle());
  uint8_t out[kLineMax];
  ip4_addr_t to;
  uint16_t port = 0;
  TEST_ASSERT_EQUAL_size_t(0, take(out, sizeof out, &to, &port));  // queued, not sent inline

  debug_log_udp_stats_t before;
  debug_log_udp_get_stats(&before);
  debug_log_udp_drain();
  TEST_ASSERT_TRUE(debug_log_udp_queue_idle());
  TEST_ASSERT_EQUAL_size_t(5, take(out, sizeof out, &to, &port));
  TEST_ASSERT_EQUAL_MEMORY("hello", out, 5);
  TEST_ASSERT_EQUAL_UINT32(addr(172, 22, 11, 1).addr, to.addr);
  TEST_ASSERT_EQUAL_UINT16(kPort, port);
  debug_log_udp_stats_t after;
  debug_log_udp_get_stats(&after);
  TEST_ASSERT_EQUAL_UINT32(before.sent + 1, after.sent);
}

void test_one_line_per_drain_in_order(void) {
  queue("one");
  queue("two");
  uint8_t out[kLineMax];
  debug_log_udp_drain();
  TEST_ASSERT_EQUAL_size_t(3, take(out, sizeof out, nullptr, nullptr));
  TEST_ASSERT_EQUAL_MEMORY("one", out, 3);
  TEST_ASSERT_EQUAL_size_t(0, take(out, sizeof out, nullptr, nullptr));
  debug_log_udp_drain();
  TEST_ASSERT_EQUAL_size_t(3, take(out, sizeof out, nullptr, nullptr));
  TEST_ASSERT_EQUAL_MEMORY("two", out, 3);
}

void test_a_line_longer_than_the_queue_maximum_is_truncated(void) {
  char big[kLineMax + 80];
  memset(big, 'x', sizeof big);
  debug_log_udp_transport(big, sizeof big);
  debug_log_udp_drain();
  uint8_t out[sizeof big];
  TEST_ASSERT_EQUAL_size_t(kLineMax, take(out, sizeof out, nullptr, nullptr));
  TEST_ASSERT_EQUAL_MEMORY(big, out, kLineMax);
}

void test_nothing_is_sent_while_the_gateway_is_unset_and_the_pbuf_is_freed(void) {
  s_netif.gw.addr = 0;
  queue("early");
  debug_log_udp_stats_t before;
  debug_log_udp_get_stats(&before);
  debug_log_udp_drain();
  uint8_t out[kLineMax];
  TEST_ASSERT_EQUAL_size_t(0, take(out, sizeof out, nullptr, nullptr));
  TEST_ASSERT_TRUE(debug_log_udp_queue_idle());  // dropped, not kept for later
  debug_log_udp_stats_t after;
  debug_log_udp_get_stats(&after);
  TEST_ASSERT_EQUAL_UINT32(before.sent, after.sent);
  TEST_ASSERT_EQUAL_INT(s_baseline_leaks, fake_lwip_leaks());  // the pbuf was released
}

void test_a_busy_or_down_usb_link_keeps_the_line_queued(void) {
  uint8_t out[kLineMax];
  queue("held");

  fake_tusb_set_ready(0);
  debug_log_udp_drain();
  fake_tusb_set_ready(1);
  s_transmit_idle = false;  // real traffic is waiting for the IN endpoint
  debug_log_udp_drain();
  s_transmit_idle = true;
  fake_tusb_set_can_xmit(0);
  debug_log_udp_drain();
  fake_tusb_set_can_xmit(1);
  TEST_ASSERT_EQUAL_size_t(0, take(out, sizeof out, nullptr, nullptr));
  TEST_ASSERT_FALSE(debug_log_udp_queue_idle());

  debug_log_udp_drain();
  TEST_ASSERT_EQUAL_size_t(4, take(out, sizeof out, nullptr, nullptr));
  TEST_ASSERT_EQUAL_MEMORY("held", out, 4);
}

void test_a_full_queue_drops_the_newest_line(void) {
  char text[16];
  for (size_t i = 0; i < kQueueLen + 3; ++i) {
    snprintf(text, sizeof text, "line-%02u", (unsigned)i);
    queue(text);
  }
  uint8_t out[kLineMax];
  for (size_t i = 0; i < kQueueLen; ++i) {
    debug_log_udp_drain();
    snprintf(text, sizeof text, "line-%02u", (unsigned)i);
    const size_t n = take(out, sizeof out, nullptr, nullptr);
    TEST_ASSERT_EQUAL_size_t(strlen(text), n);
    TEST_ASSERT_EQUAL_MEMORY(text, out, n);
  }
  TEST_ASSERT_TRUE(debug_log_udp_queue_idle());
  debug_log_udp_drain();
  TEST_ASSERT_EQUAL_size_t(0, take(out, sizeof out, nullptr, nullptr));
}

void test_a_failed_pbuf_alloc_is_counted_and_leaks_nothing(void) {
  debug_log_udp_stats_t before;
  debug_log_udp_get_stats(&before);
  fake_lwip_fail_next_pbuf_alloc(1);
  queue("lost");
  debug_log_udp_drain();
  uint8_t out[kLineMax];
  TEST_ASSERT_EQUAL_size_t(0, take(out, sizeof out, nullptr, nullptr));
  debug_log_udp_stats_t after;
  debug_log_udp_get_stats(&after);
  TEST_ASSERT_EQUAL_UINT32(before.allocation_failures + 1, after.allocation_failures);
  TEST_ASSERT_EQUAL_UINT32(before.sent, after.sent);

  queue("next");  // the channel recovers
  debug_log_udp_drain();
  TEST_ASSERT_EQUAL_size_t(4, take(out, sizeof out, nullptr, nullptr));
}

void test_a_failed_send_is_not_counted_as_sent_and_frees_the_pbuf(void) {
  debug_log_udp_stats_t before;
  debug_log_udp_get_stats(&before);
  fake_udp_fail_next_send(ERR_MEM, 1);
  queue("refused");
  debug_log_udp_drain();
  uint8_t out[kLineMax];
  TEST_ASSERT_EQUAL_size_t(0, take(out, sizeof out, nullptr, nullptr));
  debug_log_udp_stats_t after;
  debug_log_udp_get_stats(&after);
  TEST_ASSERT_EQUAL_UINT32(before.sent, after.sent);
  TEST_ASSERT_EQUAL_INT(ERR_MEM, after.last_error);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_init_registers_the_transport_and_opens_a_socket);
  RUN_TEST(test_a_line_goes_unicast_to_the_gateway_on_the_log_port);
  RUN_TEST(test_one_line_per_drain_in_order);
  RUN_TEST(test_a_line_longer_than_the_queue_maximum_is_truncated);
  RUN_TEST(test_nothing_is_sent_while_the_gateway_is_unset_and_the_pbuf_is_freed);
  RUN_TEST(test_a_busy_or_down_usb_link_keeps_the_line_queued);
  RUN_TEST(test_a_full_queue_drops_the_newest_line);
  RUN_TEST(test_a_failed_pbuf_alloc_is_counted_and_leaks_nothing);
  RUN_TEST(test_a_failed_send_is_not_counted_as_sent_and_frees_the_pbuf);
  return UNITY_END();
}
