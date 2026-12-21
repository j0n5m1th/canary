// The glue includes several .cpp files; the harness headers must work from C++ too (extern "C"
// guards, no C-only constructs) and link against the C fake.

#include "fake_clock.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "lwip/err.h"
#include "lwip/ip_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"
#include "lwip_tcp_close.h"
#include "pico/stdlib.h"
#include "pico/unique_id.h"
#include "tusb.h"
#include "unity.h"
#include "uptime_ms.h"

namespace {
unsigned s_hits = 0;
void hook(const char *) {
  ++s_hits;
}
}  // namespace

void setUp(void) {
  s_hits = 0;
  fake_lwip_set_fail_hook(hook);
  fake_lwip_reset();
  fake_tusb_reset();
}
void tearDown(void) {
  fake_lwip_set_fail_hook(nullptr);
}

static void test_cpp_client_round_trip(void) {
  struct tcp_pcb *pcb = tcp_new();
  TEST_ASSERT_NOT_NULL(pcb);
  tcp_arg(pcb, nullptr);
  ip_addr_t addr;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton("10.1.2.3", &addr));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_connect(pcb, &addr, 80, nullptr));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, tcp_write(pcb, "hi", 2, TCP_WRITE_FLAG_COPY));
  TEST_ASSERT_EQUAL_size_t(2, fake_tcp_written_len(pcb));
  TEST_ASSERT_FALSE(lwip_tcp_release(&pcb));
  TEST_ASSERT_NULL(pcb);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_clock_advance_ms(5);
  TEST_ASSERT_EQUAL_UINT32(5, uptime_ms());
  TEST_ASSERT_TRUE(tud_ready());
  TEST_ASSERT_EQUAL_UINT(0, s_hits);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_cpp_client_round_trip);
  return UNITY_END();
}
