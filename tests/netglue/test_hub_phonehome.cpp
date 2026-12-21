// The hub client's UDP "LLPhoneHome" query (src/systemcore_diag/systemcore_diag_phonehome.cpp), through
// the fake lwIP. One case in its own executable: the client creates its udp pcb once and never
// removes it, so the case needs a virgin start.

#include <cstring>

#include "fake_clock.h"
#include "robot_contact/robot_contact.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "unity.h"

extern "C" {
// The hub (a TCP client) stays idle: the main NT4 link is down in this test.
bool nt4_is_connected(void) {
  return false;
}
// The phone-home asks a session's Systemcore; this case needs one, and no hub.
uint32_t nt4_session_id(void) {
  return 1;
}
const char *nt4_server_ip(void) {
  return "10.0.0.2";
}
}

static void fail_hook(const char *msg) {
  TEST_FAIL_MESSAGE(msg);
}

void setUp(void) {
  fake_lwip_set_fail_hook(fail_hook);
  fake_lwip_reset();
  fake_tusb_reset();
  robot_contact::detail::g_locked = false;
  systemcore_diag_client_init();
}

void tearDown(void) {
  fake_lwip_set_fail_hook(nullptr);
}

static ip4_addr_t addr_of(const char *text) {
  ip4_addr_t a;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(text, &a));
  return a;
}

static const char kReply[] = "v2:h:robot:interfaces:eth0=10.12.34.2/255.255.255.0/10.12.34.255;";

// BEHAVIOR: DISP-021
static void test_phonehome_query_goes_to_the_server_and_only_its_reply_is_accepted(void) {
  uint8_t sent[64];
  ip4_addr_t to;
  uint16_t port = 0;

  // The robot is enabled: nothing is sent (the lock lifting makes the next query due at once).
  robot_contact::detail::g_locked = true;
  systemcore_diag_client_poll();
  TEST_ASSERT_EQUAL_size_t(0, fake_udp_take_sent(sent, sizeof sent, &to, &port));
  robot_contact::detail::g_locked = false;

  fake_clock_advance_ms(100);  // the client looks at the phone-home every 100 ms
  systemcore_diag_client_poll();
  const size_t n = fake_udp_take_sent(sent, sizeof sent, &to, &port);
  TEST_ASSERT_EQUAL_size_t(strlen("LLPhoneHome"), n);
  TEST_ASSERT_EQUAL_MEMORY("LLPhoneHome", sent, n);
  TEST_ASSERT_EQUAL_UINT32(addr_of("10.0.0.2").addr, to.addr);
  TEST_ASSERT_EQUAL_UINT16(5808, port);

  // Not again before the interval.
  fake_clock_advance_ms(4999);
  systemcore_diag_client_poll();
  TEST_ASSERT_EQUAL_size_t(0, fake_udp_take_sent(sent, sizeof sent, &to, &port));

  char text[32];
  TEST_ASSERT_FALSE(systemcore_diag_provide_eth_ip(text, sizeof text));
  // A reply from anyone but the server is ignored (it would steer the radio client's fetch).
  fake_udp_deliver(kReply, sizeof kReply - 1, addr_of("10.0.0.99"), 5808);
  TEST_ASSERT_FALSE(systemcore_diag_provide_eth_ip(text, sizeof text));
  // ... from the server it is accepted, whatever its source port.
  fake_udp_deliver(kReply, sizeof kReply - 1, addr_of("10.0.0.2"), 5809);
  TEST_ASSERT_TRUE(systemcore_diag_provide_eth_ip(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("10.12.34.2", text);

  // The next query goes out one interval after the first (the client looks every 100 ms).
  fake_clock_advance_ms(100);
  systemcore_diag_client_poll();
  TEST_ASSERT_EQUAL_size_t(strlen("LLPhoneHome"),
                           fake_udp_take_sent(sent, sizeof sent, &to, &port));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_phonehome_query_goes_to_the_server_and_only_its_reply_is_accepted);
  return UNITY_END();
}
