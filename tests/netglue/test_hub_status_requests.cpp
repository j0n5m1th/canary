// The status-page half of "what a widget read causes", through the real Providers: a read of the
// Wi-Fi AP or the USB status asks its HTTP poller, the main loop's poll of that client
// (src/main.cpp, repeated here) sends the request beside the hub connection, and no request goes out while
// the Robot-contact lock is on. test_hub_client.cpp covers the topic-group half.
//
// Its own executable: with the lock off the client creates its UDP phone-home pcb once and never removes
// it (see test_hub_phonehome.cpp), which a leak check in the shared fixture would trip over.

#include "fake_clock.h"
#include "robot_contact/robot_contact.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "lwip/tcp.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "systemcore_status/hwmon_client.h"
#include "systemcore_status/wifi_ap_client.h"
#include "nt4_link_stub.h"
#include "unity.h"

static bool s_nt4_connected;

// Mirrors main.cpp's order of the status-client polls; no test asserts that order.
static void poll_all(void) {
  systemcore_diag_client_poll();
  hwmon_client_poll();
  wifi_ap_client_poll();
}

extern "C" {
bool nt4_is_connected(void) {
  nt4_stub_observe(s_nt4_connected);
  return s_nt4_connected;
}
uint32_t nt4_session_id(void) {
  return nt4_stub_session(s_nt4_connected);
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
  s_nt4_connected = true;
  robot_contact::detail::g_locked = true;
  systemcore_diag_client_init();
  hwmon_client_init();
  wifi_ap_client_init();
}

void tearDown(void) {
  s_nt4_connected = false;
  poll_all();  // every pcb the clients still hold is let go
  fake_lwip_set_fail_hook(nullptr);
}

// The port of the connection the nth tcp_connect() opened is not exposed: read the newest one.
static uint16_t newest_port(void) {
  uint16_t port = 0;
  TEST_ASSERT_NOT_NULL(fake_tcp_connect_addr(fake_tcp_last_pcb(), &port));
  return port;
}

// Answers the newest request with nothing and closes it, so the next one is a pacing gap away.
static void finish_newest_request(void) {
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  fake_tcp_peer_close(pcb);
}

// One case in this executable, for the reason above: the client's UDP pcb outlives a fake-world reset.
// BEHAVIOR: SYSDIAG-008
static void test_a_status_widget_read_starts_its_http_request_beside_the_hub_connection(void) {
  // While the robot is enabled, reading a status page starts no request. The hub's own connection is
  // not one: it is the single connect attempt.
  robot_contact::detail::g_locked = true;
  char text[64];
  channel_status_t usb;
  for (int pass = 0; pass < 100; ++pass) {
    (void)wifi_ap_provide_summary(text, sizeof text);
    fake_clock_advance_ms(100);
    poll_all();
  }
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_EQUAL_UINT16(6810, newest_port());

  // The robot is disabled: the Wi-Fi AP read goes out at once, to the diagnostics service...
  robot_contact::detail::g_locked = false;
  (void)wifi_ap_provide_summary(text, sizeof text);
  poll_all();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  TEST_ASSERT_EQUAL_UINT16(4800, newest_port());
  finish_newest_request();

  // ...and the USB status read to the hardware-monitor service.
  (void)hwmon_provide_usb_status(&usb);
  poll_all();
  TEST_ASSERT_EQUAL_INT(3, fake_tcp_connect_attempts());
  TEST_ASSERT_EQUAL_UINT16(4802, newest_port());
  finish_newest_request();
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_status_widget_read_starts_its_http_request_beside_the_hub_connection);
  return UNITY_END();
}
