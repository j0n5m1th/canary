// src/systemcore_status/hwmon_client.cpp, the real file, through the fake lwIP: the one-shot HTTP
// client for the Systemcore's hwmon service (GET /api/usb and /api/i2c, alternating).
//
// A case that exposes a firmware bug is written against the correct behavior and is ignored until
// the flag below is 1.

#include <cstdio>
#include <cstring>

#include "fake_clock.h"
#include "robot_contact/robot_contact.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "http_client_fixture.h"
#include "lwip/tcp.h"
#include "systemcore_status/hwmon_client.h"
#include "systemcore_status/hwmon_parse.h"
#include "nt4_link_stub.h"
#include "unity.h"

#define SERVER_IP_TEXT "10.0.0.2"
#define HWMON_PORT 4802
#define GAP_MS 2000u  // between requests, and after a failure
#define TIMEOUT_MS 3000u
#define STALE_AFTER_MS 12000u

static bool s_connected;

extern "C" {
bool nt4_is_connected(void) {
  nt4_stub_observe(s_connected);
  return s_connected;
}
uint32_t nt4_session_id(void) {
  return nt4_stub_session(s_connected);
}
const char *nt4_server_ip(void) {
  return SERVER_IP_TEXT;
}
}

// The hub's USB fault word, as the Hub client would report it (the providers below ask for it).
static bool s_usb_fault_known;
static bool s_usb_ok;
bool systemcore_diag_provide_usb_ok(bool *ok) {
  *ok = s_usb_ok;
  return s_usb_fault_known;
}

// A real /api/usb body: a camera on port 3 of the four-port hub.
static const char kUsbBody[] =
    "{\"devices\":[{\"bus\":\"001\",\"description\":\"Linux Foundation 2.0 root "
    "hub\",\"device\":\"001\"}],"
    "\"hubs_raw\":\"\",\"tree\":\"/:  Bus 001.Port 001: Dev 001, Class=root_hub, "
    "Driver=xhci-hcd/2p, 480M\\n"
    "    |__ Port 001: Dev 003, If 0, Class=Communications, Driver=cdc_acm, 12M\\n"
    "/:  Bus 002.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/1p, 5000M\\n"
    "/:  Bus 003.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/2p, 480M\\n"
    "    |__ Port 001: Dev 002, If 0, Class=Hub, Driver=hub/4p, 480M\\n"
    "        |__ Port 003: Dev 003, If 0, Class=Video, Driver=uvcvideo, 480M\\n"
    "        |__ Port 003: Dev 003, If 1, Class=Video, Driver=uvcvideo, 480M\\n"
    "/:  Bus 004.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/1p, 5000M\\n\"}";
static const char kI2cBody[] =
    "{\"buses\":[{\"bus_number\":1,\"device_count\":0,\"devices\":[]},"
    "{\"bus_number\":10,\"device_count\":2,\"devices\":[]}]}";

static char s_usb_response[2048];
static size_t s_usb_response_len;
static char s_i2c_response[512];
static size_t s_i2c_response_len;
static char s_request[256];

static void poll(void) {
  hwmon_client_poll();
}

static void restart_world(void) {
  s_connected = false;
  poll();
  fake_lwip_reset();
  fake_tusb_reset();
  s_connected = true;
  robot_contact::detail::g_locked = false;
  hwmon_client_init();
}

// Starts every case from "the next request is for /api/usb": init() leaves the page the client was
// on, so a request that would be /api/i2c is answered once (which turns the page back).
static void restart_clean(void) {
  restart_world();
  hwmon_client_want();
  poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  char request[128];
  http_take_request(pcb, request, sizeof request);
  if (strstr(request, "/api/i2c") != nullptr) {
    fake_tcp_deliver(pcb, s_i2c_response, s_i2c_response_len, 0);
  }
  fake_tcp_peer_close(pcb);
  restart_world();
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  s_usb_response_len =
      http_response(s_usb_response, sizeof s_usb_response, "HTTP/1.1 200 OK", kUsbBody);
  s_i2c_response_len =
      http_response(s_i2c_response, sizeof s_i2c_response, "HTTP/1.1 200 OK", kI2cBody);
  restart_clean();
}

void tearDown(void) {
  s_connected = false;
  poll();
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

static bool have_usb(void) {
  uint8_t ports, mask;
  return hwmon_usb_ports(&ports, &mask);
}

static bool have_i2c(void) {
  uint8_t buses, devices[HWMON_I2C_MAX_BUSES];
  return hwmon_i2c_buses(&buses, devices, HWMON_I2C_MAX_BUSES);
}

static void assert_the_usb_reading_arrived(void) {
  uint8_t ports = 0, mask = 0;
  TEST_ASSERT_TRUE(hwmon_usb_ports(&ports, &mask));
  TEST_ASSERT_EQUAL_UINT8(4, ports);
  TEST_ASSERT_EQUAL_HEX8(0x04, mask);
}

static void assert_the_i2c_reading_arrived(void) {
  uint8_t buses = 0, devices[HWMON_I2C_MAX_BUSES] = {};
  TEST_ASSERT_TRUE(hwmon_i2c_buses(&buses, devices, HWMON_I2C_MAX_BUSES));
  TEST_ASSERT_EQUAL_UINT8(2, buses);
  TEST_ASSERT_EQUAL_UINT8(0, devices[0]);
  TEST_ASSERT_EQUAL_UINT8(2, devices[1]);
}

static struct tcp_pcb *start_request(void) {
  hwmon_client_want();
  poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  return pcb;
}

static struct tcp_pcb *connect_and_accept(void) {
  struct tcp_pcb *pcb = start_request();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_TRUE(http_take_request(pcb, s_request, sizeof s_request) > 0);
  return pcb;
}

static void wanted_poll(void) {
  hwmon_client_want();
  hwmon_client_poll();
}

static void advance_wanted(uint32_t total_ms) {
  http_advance_polling(wanted_poll, total_ms, 100);
}

// After a failure or a finished fetch: nothing for delay_ms - 1 ms, then exactly one new request.
static void assert_next_request_after(uint32_t delay_ms) {
  const int attempts = fake_tcp_connect_attempts();
  advance_wanted(delay_ms - 1);
  TEST_ASSERT_EQUAL_INT_MESSAGE(attempts, fake_tcp_connect_attempts(), "requested too early");
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT_MESSAGE(attempts + 1, fake_tcp_connect_attempts(),
                                "did not request on time");
}

static void assert_all_consumed(struct tcp_pcb *pcb) {
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
}

// The path of the request just read into s_request.
static void assert_requested(const char *path) {
  char expected[128];
  (void)snprintf(expected, sizeof expected,
                 "GET %s HTTP/1.1\r\nHost: " SERVER_IP_TEXT ":4802\r\nConnection: close\r\n\r\n",
                 path);
  TEST_ASSERT_EQUAL_STRING(expected, s_request);
}

// ---- starting a request -----------------------------------------------------------------------

static void test_nothing_is_sent_until_a_widget_asks_and_the_nt4_link_is_up(void) {
  http_advance_polling(poll, 20000, 1000);  // nobody asked
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  s_connected = false;
  hwmon_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  s_connected = true;
  poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_the_requests_go_to_port_4802_with_the_documented_text_usb_first_then_i2c(void) {
  struct tcp_pcb *pcb = start_request();
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(HWMON_PORT, port);
  ip4_addr_t expected;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(SERVER_IP_TEXT, &expected));
  TEST_ASSERT_EQUAL_UINT32(expected.addr, addr->addr);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_output_calls(pcb));
  http_take_request(pcb, s_request, sizeof s_request);
  assert_requested("/api/usb");
  fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
  fake_tcp_peer_close(pcb);

  advance_wanted(GAP_MS);  // the other page, 2 s after the first finished
  pcb = fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  fake_tcp_accept(pcb);
  http_take_request(pcb, s_request, sizeof s_request);
  assert_requested("/api/i2c");
  fake_tcp_deliver(pcb, s_i2c_response, s_i2c_response_len, 0);
  fake_tcp_peer_close(pcb);

  advance_wanted(GAP_MS);  // and back to usb
  pcb = fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT(3, fake_tcp_connect_attempts());
  fake_tcp_accept(pcb);
  http_take_request(pcb, s_request, sizeof s_request);
  assert_requested("/api/usb");
  fake_tcp_peer_close(pcb);
}

// The Robot-contact lock holds off new requests, but never breaks one already running.
static void test_no_new_request_while_the_robot_is_enabled_but_a_running_one_finishes(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  robot_contact::detail::g_locked = true;
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0));
  fake_tcp_peer_close(pcb);
  assert_the_usb_reading_arrived();  // the request in flight completed
  advance_wanted(10000);             // 5 gaps' worth of asks, all held back
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  robot_contact::detail::g_locked = false;
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

// ---- good answers -----------------------------------------------------------------------------

static void test_a_good_usb_answer_is_kept_once_the_service_closes(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0));
  assert_all_consumed(pcb);
  TEST_ASSERT_FALSE(have_usb());
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_the_usb_reading_arrived();
  TEST_ASSERT_FALSE(have_i2c());
}

static void test_the_usb_status_provider_wants_the_client_and_shows_the_ports_and_the_hub_fault(
    void) {
  channel_status_t status;
  s_usb_fault_known = false;
  TEST_ASSERT_FALSE(hwmon_provide_usb_status(&status));  // nothing read, no fault word
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_FAULT_UNKNOWN, status.fault);
  TEST_ASSERT_EQUAL_UINT8(4, status.count);  // the hub's four ports, none read yet
  const int attempts = fake_tcp_connect_attempts();
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(attempts + 1, fake_tcp_connect_attempts(),
                                "the read did not want the client");

  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
  fake_tcp_peer_close(pcb);
  s_usb_fault_known = true;
  s_usb_ok = false;
  TEST_ASSERT_TRUE(hwmon_provide_usb_status(&status));
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_FAULT_PRESENT, status.fault);
  TEST_ASSERT_EQUAL_UINT8(4, status.count);
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_ACTIVE, status.state[2]);
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_IDLE, status.state[0]);
  s_usb_ok = true;
  TEST_ASSERT_TRUE(hwmon_provide_usb_status(&status));
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_FAULT_NONE, status.fault);
}

static void test_the_i2c_status_provider_shows_one_channel_per_bus_and_no_fault_word(void) {
  channel_status_t status;
  TEST_ASSERT_FALSE(hwmon_provide_i2c_status(&status));
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_FAULT_NOT_REPORTED, status.fault);
  TEST_ASSERT_EQUAL_UINT8(2, status.count);  // the two I2C buses, none read yet

  struct tcp_pcb *pcb = connect_and_accept();  // usb first
  fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
  fake_tcp_peer_close(pcb);
  advance_wanted(GAP_MS);
  pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  fake_tcp_deliver(pcb, s_i2c_response, s_i2c_response_len, 0);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(hwmon_provide_i2c_status(&status));
  TEST_ASSERT_EQUAL_UINT8(2, status.count);
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_IDLE, status.state[0]);
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_ACTIVE, status.state[1]);
}

static void test_a_good_i2c_answer_is_kept(void) {
  struct tcp_pcb *pcb = connect_and_accept();  // usb first
  fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
  fake_tcp_peer_close(pcb);
  advance_wanted(GAP_MS);
  pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_i2c_response, s_i2c_response_len, 0));
  fake_tcp_peer_close(pcb);
  assert_the_i2c_reading_arrived();
  assert_the_usb_reading_arrived();
}

static void test_the_usb_answer_is_read_when_split_at_every_byte_boundary(void) {
  for (size_t segment = 1; segment <= s_usb_response_len; ++segment) {
    restart_clean();
    struct tcp_pcb *pcb = connect_and_accept();
    TEST_ASSERT_EQUAL_INT8(ERR_OK,
                           fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, segment));
    fake_tcp_peer_close(pcb);
    char msg[64];
    (void)snprintf(msg, sizeof msg, "segment size %u", (unsigned)segment);
    TEST_ASSERT_TRUE_MESSAGE(have_usb(), msg);
    assert_the_usb_reading_arrived();
    assert_all_consumed(pcb);
  }
}

static void test_the_i2c_answer_is_read_when_split_at_every_byte_boundary(void) {
  for (size_t segment = 1; segment <= s_i2c_response_len; ++segment) {
    restart_clean();
    struct tcp_pcb *pcb = connect_and_accept();  // usb first: give it a plain answer
    fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
    fake_tcp_peer_close(pcb);
    advance_wanted(GAP_MS);
    pcb = fake_tcp_last_pcb();
    fake_tcp_accept(pcb);
    TEST_ASSERT_EQUAL_INT8(ERR_OK,
                           fake_tcp_deliver(pcb, s_i2c_response, s_i2c_response_len, segment));
    fake_tcp_peer_close(pcb);
    char msg[64];
    (void)snprintf(msg, sizeof msg, "segment size %u", (unsigned)segment);
    TEST_ASSERT_TRUE_MESSAGE(have_i2c(), msg);
    assert_the_i2c_reading_arrived();
    assert_all_consumed(pcb);
  }
}

static void test_the_answer_is_read_when_each_segment_is_a_chain_of_small_nodes(void) {
  static const size_t kNodes[] = {1, 13, 256};
  for (size_t i = 0; i < sizeof kNodes / sizeof kNodes[0]; ++i) {
    restart_clean();
    struct tcp_pcb *pcb = connect_and_accept();
    TEST_ASSERT_EQUAL_INT8(
        ERR_OK, fake_tcp_deliver_chain(pcb, s_usb_response, s_usb_response_len, 128, kNodes[i]));
    fake_tcp_peer_close(pcb);
    assert_the_usb_reading_arrived();
    assert_all_consumed(pcb);
  }
}

static void test_body_bytes_in_the_same_segment_as_the_headers_are_read(void) {
  const char *body_start = strstr(s_usb_response, "\r\n\r\n") + 4;
  const size_t headers_len = (size_t)(body_start - s_usb_response);
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_usb_response, headers_len + 20, 0));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_usb_response + headers_len + 20,
                                                  s_usb_response_len - headers_len - 20, 0));
  fake_tcp_peer_close(pcb);
  assert_the_usb_reading_arrived();
  assert_all_consumed(pcb);
}

static void test_a_close_that_has_to_abort_returns_err_abrt(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0));
  fake_tcp_fail_next_close(ERR_MEM, 1);
  fake_tcp_peer_close(pcb);  // the fake fails the test unless the callback returned ERR_ABRT
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_the_usb_reading_arrived();
}

static void test_a_reading_is_trusted_for_12_seconds_and_no_longer(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
  fake_tcp_peer_close(pcb);
  fake_clock_advance_ms(STALE_AFTER_MS);
  TEST_ASSERT_TRUE(have_usb());
  fake_clock_advance_ms(1);
  TEST_ASSERT_FALSE(have_usb());
}

static void test_the_fetching_stops_when_nothing_has_asked_for_10_seconds(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
  fake_tcp_peer_close(pcb);
  http_advance_polling(poll, 60000, 1000);             // nobody asks again
  TEST_ASSERT_TRUE(fake_tcp_connect_attempts() <= 6);  // only the asks of the first 10 s
  const int attempts = fake_tcp_connect_attempts();
  http_advance_polling(poll, 60000, 1000);
  TEST_ASSERT_EQUAL_INT(attempts, fake_tcp_connect_attempts());
}

// ---- answers that are not a reading -----------------------------------------------------------

static void test_a_huge_answer_is_consumed_without_a_reading_and_without_growing(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  static char junk[4096];
  memset(junk, 'x', sizeof junk);
  static const char kHead[] = "HTTP/1.1 200 OK\r\n\r\n";
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, kHead, sizeof kHead - 1, 0));
  for (int i = 0; i < 64; ++i) {  // 256 KiB
    TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, junk, sizeof junk, 1460));
  }
  assert_all_consumed(pcb);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_FALSE(have_usb());
  assert_next_request_after(GAP_MS);
}

static void test_the_service_closing_before_the_headers_are_complete_gives_no_reading(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_usb_response, 20, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_usb());
  assert_all_consumed(pcb);
  assert_next_request_after(GAP_MS);
}

static void test_the_service_closing_without_a_byte_gives_no_reading(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_usb());
  assert_next_request_after(GAP_MS);
}

// ---- errors and timeouts ----------------------------------------------------------------------

static void test_connect_refused_frees_the_pcb_and_retries_in_2_seconds(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_refuse(pcb, ERR_RST);  // the err callback; lwIP has already freed the pcb
  TEST_ASSERT_FALSE(have_usb());
  assert_next_request_after(GAP_MS);
}

static void test_a_reset_in_the_middle_of_the_body_retries_without_touching_the_pcb(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len / 2, 0));
  fake_tcp_peer_reset(pcb);
  TEST_ASSERT_FALSE(have_usb());
  assert_next_request_after(GAP_MS);
}

static void test_no_answer_to_the_connect_times_out_at_3_seconds(void) {
  struct tcp_pcb *pcb = start_request();
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_next_request_after(GAP_MS);
}

static void test_no_answer_to_the_request_times_out_at_3_seconds(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_usb_response, 40, 0);  // some bytes, then silence
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_all_consumed(pcb);
  assert_next_request_after(GAP_MS);
}

static void test_a_timeout_whose_close_fails_aborts_the_pcb(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_fail_next_close(ERR_MEM, 1);
  advance_wanted(TIMEOUT_MS);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_the_nt4_link_dropping_mid_request_closes_the_pcb(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  s_connected = false;
  poll();
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  s_connected = true;
  hwmon_client_want();
  poll();  // a fresh request at once when it is back
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

static void test_no_free_pcb_retries_in_2_seconds_without_crashing(void) {
  fake_lwip_set_pcb_pool(0);
  hwmon_client_want();
  poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  fake_lwip_set_pcb_pool(10);
  assert_next_request_after(GAP_MS);
}

static void test_a_failing_tcp_connect_aborts_the_pcb_and_retries(void) {
  fake_tcp_set_connect_result(ERR_RTE);
  hwmon_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_TRUE(fake_tcp_closed(fake_tcp_last_pcb()));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_tcp_set_connect_result(ERR_OK);
  assert_next_request_after(GAP_MS);
}

static void test_a_request_that_cannot_be_written_closes_and_retries(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_usb());
  assert_next_request_after(GAP_MS);
}

static void test_a_tcp_output_error_after_a_good_write_does_not_abandon_the_request(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_FALSE_MESSAGE(fake_tcp_closed(pcb), "the queued request was abandoned");
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
  fake_tcp_peer_close(pcb);
  assert_the_usb_reading_arrived();
}

// ---- the clock --------------------------------------------------------------------------------

// The deadlines are uint32 milliseconds compared by signed difference. This case starts a request,
// then moves the clock so the retry delay and the next request's timeout straddle the 2^32 ms wrap.
static void test_the_schedule_and_the_timeout_survive_the_uint32_clock_wrap(void) {
  struct tcp_pcb *pcb = start_request();
  http_put_clock_before_wrap(3000);
  fake_tcp_refuse(pcb, ERR_RST);  // the retry is due 1 s before the wrap
  const int attempts = fake_tcp_connect_attempts();
  advance_wanted(GAP_MS - 1);
  TEST_ASSERT_EQUAL_INT(attempts, fake_tcp_connect_attempts());
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(attempts + 1, fake_tcp_connect_attempts());

  pcb = fake_tcp_last_pcb();  // now 1 s before the wrap: its 3 s timeout ends 2 s after it
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_next_request_after(GAP_MS);

  // A success 1 s before the wrap: the other page is requested 2 s later, across it, and the
  // reading is stale 12 s after it was taken.
  restart_clean();
  pcb = start_request();
  http_put_clock_before_wrap(1000);
  fake_tcp_accept(pcb);
  fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0);
  fake_tcp_peer_close(pcb);
  assert_next_request_after(GAP_MS);
  fake_tcp_peer_close(fake_tcp_last_pcb());
  fake_clock_advance_ms(STALE_AFTER_MS - GAP_MS);
  TEST_ASSERT_TRUE(have_usb());
  fake_clock_advance_ms(1);
  TEST_ASSERT_FALSE(have_usb());
}

// poll() compares "now - next_at" as a signed difference and init() sets next_at to 0: after 2^31 ms
// (24.8 days) of uptime that reads as "due in the future" and nothing starts until the 32-bit clock
// wraps, 24.8 days later.
static void test_a_request_still_starts_after_25_days_of_uptime(void) {
  fake_clock_set_us((uint64_t)25 * 24 * 3600 * 1000 * 1000);
  hwmon_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, fake_tcp_connect_attempts(), "no request after 25 days");
}

// A deadline that a finished request left in the future must not age into "the future" again while
// nothing asks for 2^31 ms.
static void test_a_deadline_left_by_a_finished_request_does_not_age_into_the_future(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_usb_response, s_usb_response_len, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  fake_clock_set_us((uint64_t)12 * 24 * 3600 * 1000 * 1000);
  poll();  // idle, nobody asking
  fake_clock_set_us((uint64_t)25 * 24 * 3600 * 1000 * 1000);
  hwmon_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, fake_tcp_connect_attempts(), "no request after 25 days idle");
}

// The wanted-until time is compared by signed difference: with nobody asking for 2^31 ms (24.8 days)
// it flips to "wanted" and starts requests nobody asked for.
static void test_nothing_starts_after_25_idle_days_with_nobody_asking(void) {
  s_connected = false;
  hwmon_client_want();
  http_advance_polling(poll, 25u * 24u * 3600u * 1000u, 3600u * 1000u);
  s_connected = true;
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_tcp_connect_attempts(), "request nobody asked for");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_sent_until_a_widget_asks_and_the_nt4_link_is_up);
  RUN_TEST(test_the_requests_go_to_port_4802_with_the_documented_text_usb_first_then_i2c);
  RUN_TEST(test_no_new_request_while_the_robot_is_enabled_but_a_running_one_finishes);
  RUN_TEST(test_a_good_usb_answer_is_kept_once_the_service_closes);
  RUN_TEST(test_a_good_i2c_answer_is_kept);
  RUN_TEST(test_the_usb_status_provider_wants_the_client_and_shows_the_ports_and_the_hub_fault);
  RUN_TEST(test_the_i2c_status_provider_shows_one_channel_per_bus_and_no_fault_word);
  RUN_TEST(test_the_usb_answer_is_read_when_split_at_every_byte_boundary);
  RUN_TEST(test_the_i2c_answer_is_read_when_split_at_every_byte_boundary);
  RUN_TEST(test_the_answer_is_read_when_each_segment_is_a_chain_of_small_nodes);
  RUN_TEST(test_body_bytes_in_the_same_segment_as_the_headers_are_read);
  RUN_TEST(test_a_close_that_has_to_abort_returns_err_abrt);
  RUN_TEST(test_a_reading_is_trusted_for_12_seconds_and_no_longer);
  RUN_TEST(test_the_fetching_stops_when_nothing_has_asked_for_10_seconds);
  RUN_TEST(test_a_huge_answer_is_consumed_without_a_reading_and_without_growing);
  RUN_TEST(test_the_service_closing_before_the_headers_are_complete_gives_no_reading);
  RUN_TEST(test_the_service_closing_without_a_byte_gives_no_reading);
  RUN_TEST(test_connect_refused_frees_the_pcb_and_retries_in_2_seconds);
  RUN_TEST(test_a_reset_in_the_middle_of_the_body_retries_without_touching_the_pcb);
  RUN_TEST(test_no_answer_to_the_connect_times_out_at_3_seconds);
  RUN_TEST(test_no_answer_to_the_request_times_out_at_3_seconds);
  RUN_TEST(test_a_timeout_whose_close_fails_aborts_the_pcb);
  RUN_TEST(test_the_nt4_link_dropping_mid_request_closes_the_pcb);
  RUN_TEST(test_no_free_pcb_retries_in_2_seconds_without_crashing);
  RUN_TEST(test_a_failing_tcp_connect_aborts_the_pcb_and_retries);
  RUN_TEST(test_a_request_that_cannot_be_written_closes_and_retries);
  RUN_TEST(test_a_tcp_output_error_after_a_good_write_does_not_abandon_the_request);
  RUN_TEST(test_the_schedule_and_the_timeout_survive_the_uint32_clock_wrap);
  RUN_TEST(test_a_request_still_starts_after_25_days_of_uptime);
  RUN_TEST(test_a_deadline_left_by_a_finished_request_does_not_age_into_the_future);
  RUN_TEST(test_nothing_starts_after_25_idle_days_with_nobody_asking);
  return UNITY_END();
}
