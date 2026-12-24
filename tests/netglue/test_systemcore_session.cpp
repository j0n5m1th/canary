// The Systemcore session across the real clients (the Hub client with its phone-home, the radio client, the
// two status clients), through the fake lwIP: when the link to the Systemcore drops, or the Board moves
// to another one (Candidate rotation), everything learned from the old Systemcore is forgotten, and
// nothing keeps polling an address it supplied. Each client's own cadence is in its own test file; this
// one drives them together because the stale cases are the seams between them (the radio's address
// comes from the phone-home reply).

#include <cstdio>
#include <cstring>

#include "alerts/alerts_table.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "http_client_fixture.h"
#include "lwip/tcp.h"
#include "radio/radio_client.h"
#include "robot_contact/robot_contact.h"
#include "systemcore_clients/systemcore_clients.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "systemcore_status/hwmon_client.h"
#include "systemcore_status/wifi_ap_client.h"
#include "unity.h"

#define FIRST_SERVER "10.0.0.2"
#define SECOND_SERVER "10.0.0.3"

static bool s_connected;
static uint32_t s_session;  // a new id each time link_up() brings the link up
static const char *s_server = FIRST_SERVER;

extern "C" {
bool nt4_is_connected(void) {
  return s_connected;
}
uint32_t nt4_session_id(void) {
  return s_connected ? s_session : 0;
}
const char *nt4_server_ip(void) {
  return s_server;
}
const char *firmware_version(void) {
  return "0.0.0-test";  // the package check compares the package's version with it
}
}

// What the first Systemcore says about itself, and what its radio says.
static const char kFirstReply[] =
    "v2:h:robot:interfaces:eth0=10.12.34.2/255.255.255.0/10.12.34.255;"
    "wlan0=172.30.0.1/255.255.255.0/172.30.0.255;";
static const char kSecondReply[] =
    "v2:h:robot:interfaces:eth0=10.99.88.2/255.255.255.0/10.99.88.255;"
    "wlan0=172.30.1.1/255.255.255.0/172.30.1.255;";
static const char kRadioBody[] =
    "{\"status\":\"ACTIVE\",\"version\":\"VH-109_2.0.1\",\"teamNumber\":1234,"
    "\"networkStatus24\":{\"ssid\":\"FRC-TEAM-test\",\"isLinked\":true,"
    "\"signalDbm\":-47,\"noiseDbm\":-92,\"signalNoiseRatio\":45,"
    "\"rxRateMbps\":54.0,\"txRateMbps\":72.25,\"bandwidthUsedMbps\":3.5,"
    "\"dataAgeMs\":120},"
    "\"networkStatus6\":{\"isLinked\":false,\"bandwidthUsedMbps\":0.0}}";
static const char kUsbBody[] =
    "{\"devices\":[],\"hubs_raw\":\"\",\"tree\":\"/:  Bus 003.Port 001: Dev 001, Class=root_hub, "
    "Driver=xhci-hcd/2p, 480M\n"
    "    |__ Port 001: Dev 002, If 0, Class=Hub, Driver=hub/4p, 480M\n"
    "        |__ Port 003: Dev 003, If 0, Class=Video, Driver=uvcvideo, 480M\n\"}";

static const char kWifiBody[] =
    "{\"channel\":0,\"passphrase\":\"1c3a4103\",\"ssid\":\"SYSTEMCORE-9C306A2A\","
    "\"ssid_suffix\":\"9C306A2A\"}";

static char s_response[4096];
static char s_request[512];

// What main.cpp calls once per pass: the hub, the phone-home and every status client.
static void poll_all(void) {
  systemcore_clients::poll();
}

// The widgets on screen ask for the radio and the status clients' readings every pass.
static void ask_all(void) {
  char text[48];
  (void)radio_provide_reachable(text, sizeof text);
  hwmon_client_want();
  wifi_ap_client_want();
}

static void pass(void) {
  ask_all();
  poll_all();
}

static void link_down(void) {
  s_connected = false;
  pass();
}

static void link_up(const char *server) {
  s_server = server;
  ++s_session;
  s_connected = true;
}

static ip4_addr_t addr_of(const char *text) {
  ip4_addr_t a;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(text, &a));
  return a;
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  s_connected = false;
  poll_all();
  fake_lwip_reset();
  fake_tusb_reset();
  robot_contact::detail::g_locked = false;
  s_session = 0;
  systemcore_clients::init();
  link_up(FIRST_SERVER);
}

void tearDown(void) {
  s_connected = false;
  poll_all();
  // Nothing is left but the phone-home's udp pcb, which it keeps for the whole boot.
  TEST_ASSERT_TRUE(fake_lwip_leaks() <= 1);
  fake_lwip_set_fail_hook(nullptr);
}

// The Systemcore answers the phone-home query that went out on the last pass.
static void phonehome_answers(const char *server, const char *reply) {
  uint8_t sent[64];
  ip4_addr_t to;
  uint16_t port = 0;
  TEST_ASSERT_EQUAL_size_t(strlen("LLPhoneHome"),
                           fake_udp_take_sent(sent, sizeof sent, &to, &port));
  fake_udp_deliver(reply, strlen(reply), addr_of(server), port);
}

// The newest pcb is a connection to this host and port; the service accepts it and answers with body.
static void service_answers(const char *host, uint16_t port, const char *body) {
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  uint16_t pcb_port = 0;
  const ip4_addr_t *pcb_addr = fake_tcp_connect_addr(pcb, &pcb_port);
  TEST_ASSERT_NOT_NULL(pcb_addr);
  TEST_ASSERT_EQUAL_UINT16(port, pcb_port);
  TEST_ASSERT_EQUAL_UINT32(addr_of(host).addr, pcb_addr->addr);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  http_take_request(pcb, s_request, sizeof s_request);
  const size_t n = http_response(s_response, sizeof s_response, "HTTP/1.1 200 OK", body);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, n, 0));
  fake_tcp_peer_close(pcb);
}

// Passes until the radio client has started a request (the newest pcb is then the radio's).
static void until_the_radio_connects(void) {
  const int before = fake_tcp_connect_attempts();
  for (int i = 0; i < 60 && fake_tcp_connect_attempts() == before; ++i) {
    fake_clock_advance_ms(100);
    ask_all();
    radio_client_poll();
  }
  TEST_ASSERT_TRUE_MESSAGE(fake_tcp_connect_attempts() > before, "the radio never connected");
}

static bool have_radio_status(void) {
  char text[48];
  TEST_ASSERT_TRUE(radio_provide_status(text, sizeof text));
  return strcmp(text, "--") != 0;
}

// Brings the first Systemcore's addresses, the radio's reading and the WiFi access point in.
static void learn_everything_from_the_first_systemcore(void) {
  char text[32];
  poll_all();  // the phone-home query goes out
  phonehome_answers(FIRST_SERVER, kFirstReply);
  TEST_ASSERT_TRUE(systemcore_diag_provide_eth_ip(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("10.12.34.2", text);
  TEST_ASSERT_TRUE(systemcore_diag_provide_wifi_ip(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("172.30.0.1", text);

  until_the_radio_connects();
  service_answers("10.12.34.1", 80, kRadioBody);
  radio_client_poll();
  TEST_ASSERT_TRUE(have_radio_status());

  // wifi_ap's request went out with the first pass; its pcb is not the newest any more.
  fake_clock_advance_ms(100);
}

// BEHAVIOR: SYSDIAG-011
static void test_the_phonehome_addresses_and_the_radio_reading_are_forgotten_when_the_link_drops(
    void) {
  learn_everything_from_the_first_systemcore();

  link_down();
  link_up(SECOND_SERVER);
  pass();

  char text[48];
  TEST_ASSERT_FALSE_MESSAGE(systemcore_diag_provide_eth_ip(text, sizeof text),
                            "the old Systemcore's eth0 address is still shown");
  TEST_ASSERT_FALSE_MESSAGE(systemcore_diag_provide_wifi_ip(text, sizeof text),
                            "the old Systemcore's WiFi address is still shown");
  TEST_ASSERT_FALSE_MESSAGE(have_radio_status(), "the old radio's reading is still shown");
  TEST_ASSERT_TRUE(radio_provide_ssid(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("--", text);
  TEST_ASSERT_TRUE(radio_provide_reachable(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("No", text);  // not the old "Yes"
  TEST_ASSERT_TRUE(radio_provide_trip(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("--", text);
  double mbps = 0;
  TEST_ASSERT_FALSE(radio_provide_bandwidth_mbps(&mbps));
}

// BEHAVIOR: SYSDIAG-011
static void test_the_radio_is_not_polled_at_the_old_address_after_moving_to_another_systemcore(
    void) {
  learn_everything_from_the_first_systemcore();
  const int connects = fake_tcp_connect_attempts();

  link_down();
  link_up(SECOND_SERVER);
  // The new Systemcore has not answered its phone-home yet: ten seconds of radio polls, no request
  // (only the radio client is polled here, so any connect would be to the old radio's address).
  for (int i = 0; i < 100; ++i) {
    fake_clock_advance_ms(100);
    ask_all();
    radio_client_poll();
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(connects, fake_tcp_connect_attempts(),
                                "the radio client polled an address from the old Systemcore");

  // Once the new Systemcore answers, the radio at its own address is polled.
  poll_all();
  phonehome_answers(SECOND_SERVER, kSecondReply);
  until_the_radio_connects();
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(fake_tcp_last_pcb(), &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(80, port);
  TEST_ASSERT_EQUAL_UINT32(addr_of("10.99.88.1").addr, addr->addr);
  fake_tcp_accept(fake_tcp_last_pcb());
}

// BEHAVIOR: SYSDIAG-011
static bool have_wifi_ap(void) {
  char suffix[16], password[16];
  return wifi_ap_client_get(suffix, sizeof suffix, password, sizeof password);
}

static void test_the_usb_hub_and_wifi_ap_readings_are_forgotten_when_the_link_drops(void) {
  // Only hwmon is polled here, so its request is the newest pcb.
  for (int i = 0; i < 5; ++i) {
    hwmon_client_want();
    hwmon_client_poll();
  }
  service_answers(FIRST_SERVER, 4802, kUsbBody);
  hwmon_client_poll();
  uint8_t ports, mask;
  TEST_ASSERT_TRUE(hwmon_usb_ports(&ports, &mask));
  wifi_ap_client_want();
  wifi_ap_client_poll();  // its request is now the newest pcb
  service_answers(FIRST_SERVER, 4800, kWifiBody);
  wifi_ap_client_poll();
  TEST_ASSERT_TRUE(have_wifi_ap());

  s_connected = false;
  hwmon_client_poll();
  wifi_ap_client_poll();
  link_up(SECOND_SERVER);
  hwmon_client_poll();
  wifi_ap_client_poll();
  TEST_ASSERT_FALSE_MESSAGE(have_wifi_ap(), "the old Systemcore's access point is still shown");
  TEST_ASSERT_FALSE_MESSAGE(hwmon_usb_ports(&ports, &mask),
                            "the old Systemcore's USB hub reading is still shown");
}

// BEHAVIOR: SYSDIAG-011
static void test_a_new_session_asks_for_the_addresses_within_100_ms(void) {
  poll_all();
  uint8_t sent[64];
  ip4_addr_t to;
  uint16_t port = 0;
  TEST_ASSERT_TRUE(fake_udp_take_sent(sent, sizeof sent, &to, &port) > 0);  // the first session's

  fake_clock_advance_ms(100);  // well inside the 5 s between queries
  poll_all();
  TEST_ASSERT_EQUAL_size_t(0, fake_udp_take_sent(sent, sizeof sent, &to, &port));
  link_down();
  link_up(SECOND_SERVER);
  fake_clock_advance_ms(100);  // the poll looks at the phone-home this often
  poll_all();
  TEST_ASSERT_TRUE(fake_udp_take_sent(sent, sizeof sent, &to, &port) > 0);
  TEST_ASSERT_EQUAL_UINT32(addr_of(SECOND_SERVER).addr, to.addr);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_phonehome_addresses_and_the_radio_reading_are_forgotten_when_the_link_drops);
  RUN_TEST(test_the_radio_is_not_polled_at_the_old_address_after_moving_to_another_systemcore);
  RUN_TEST(test_the_usb_hub_and_wifi_ap_readings_are_forgotten_when_the_link_drops);
  RUN_TEST(test_a_new_session_asks_for_the_addresses_within_100_ms);
  return UNITY_END();
}
