// src/systemcore_status/wifi_ap_client.cpp, the real file, through the fake lwIP: the one-shot
// "GET /api/wifi" client.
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
#include "systemcore_status/wifi_ap_client.h"
#include "systemcore_status/wifi_ap_parse.h"
#include "nt4_link_stub.h"
#include "unity.h"

#define SERVER_IP_TEXT "10.0.0.2"
#define WIFI_AP_PORT 4800
#define REFRESH_MS 30000u
#define RETRY_MS 3000u
#define TIMEOUT_MS 3000u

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

// The WiFi IP the Hub client's phone-home would report (the provider below asks for it).
static bool s_have_wifi_ip;
bool systemcore_diag_provide_wifi_ip(char *out, size_t out_size) {
  if (!s_have_wifi_ip) {
    return false;
  }
  snprintf(out, out_size, "%s", "172.30.0.1");
  return true;
}

static const char kBody[] =
    "{\"channel\":0,\"passphrase\":\"1c3a4103\",\"ssid\":\"SYSTEMCORE-9C306A2A\","
    "\"ssid_suffix\":\"9C306A2A\"}";
static const char kRequest[] =
    "GET /api/wifi HTTP/1.1\r\nHost: " SERVER_IP_TEXT ":4800\r\nConnection: close\r\n\r\n";

static char s_response[512];
static size_t s_response_len;
static char s_request[256];

static void poll(void) {
  wifi_ap_client_poll();
}

// Drops the NT4 link so the client closes its pcb and forgets, then starts the fake world over.
static void restart_clean(void) {
  s_connected = false;
  poll();
  fake_lwip_reset();
  fake_tusb_reset();
  s_connected = true;
  robot_contact::detail::g_locked = false;
  wifi_ap_client_init();
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  restart_clean();
  s_response_len = http_response(s_response, sizeof s_response, "HTTP/1.1 200 OK", kBody);
}

void tearDown(void) {
  s_connected = false;
  poll();
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

static bool have_reading(void) {
  char suffix[WIFI_AP_SUFFIX_MAX], password[WIFI_AP_PASSWORD_MAX];
  return wifi_ap_client_get(suffix, sizeof suffix, password, sizeof password);
}

// A widget asks, the next poll connects.
static struct tcp_pcb *start_request(void) {
  wifi_ap_client_want();
  poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  return pcb;
}

// ... and the connection is accepted: the request is read off the fake (into s_request).
static struct tcp_pcb *connect_and_accept(void) {
  struct tcp_pcb *pcb = start_request();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_TRUE(http_take_request(pcb, s_request, sizeof s_request) > 0);
  return pcb;
}

// Re-asks every step so the demand never lapses while time passes.
static void wanted_poll(void) {
  wifi_ap_client_want();
  wifi_ap_client_poll();
}

static void advance_wanted(uint32_t total_ms) {
  http_advance_polling(wanted_poll, total_ms, 100);
}

// After a failure: nothing for delay_ms - 1 ms, then exactly one new request.
static void assert_retry_after_delay(uint32_t delay_ms) {
  const int attempts = fake_tcp_connect_attempts();
  advance_wanted(delay_ms - 1);
  TEST_ASSERT_EQUAL_INT_MESSAGE(attempts, fake_tcp_connect_attempts(), "retried too early");
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT_MESSAGE(attempts + 1, fake_tcp_connect_attempts(), "did not retry on time");
}

static void assert_all_consumed(struct tcp_pcb *pcb) {
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
}

static void assert_the_reading_arrived(void) {
  char suffix[WIFI_AP_SUFFIX_MAX], password[WIFI_AP_PASSWORD_MAX];
  TEST_ASSERT_TRUE(wifi_ap_client_get(suffix, sizeof suffix, password, sizeof password));
  TEST_ASSERT_EQUAL_STRING("9C306A2A", suffix);
  TEST_ASSERT_EQUAL_STRING("1c3a4103", password);
}

// ---- starting a request -----------------------------------------------------------------------

static void test_nothing_is_sent_until_a_widget_asks_and_the_nt4_link_is_up(void) {
  http_advance_polling(poll, 20000, 1000);  // nobody asked
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  s_connected = false;
  wifi_ap_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  s_connected = true;
  poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_the_request_goes_to_the_server_on_port_4800_with_the_documented_text(void) {
  struct tcp_pcb *pcb = start_request();
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(WIFI_AP_PORT, port);
  ip4_addr_t expected;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(SERVER_IP_TEXT, &expected));
  TEST_ASSERT_EQUAL_UINT32(expected.addr, addr->addr);

  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_output_calls(pcb));
  http_take_request(pcb, s_request, sizeof s_request);
  TEST_ASSERT_EQUAL_STRING(kRequest, s_request);
}

// The Robot-contact lock holds off new requests, but never breaks one already running.
static void test_no_new_request_while_the_robot_is_enabled_but_a_running_one_finishes(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  robot_contact::detail::g_locked = true;
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  fake_tcp_peer_close(pcb);
  assert_the_reading_arrived();        // the request in flight completed
  advance_wanted(REFRESH_MS + 10000);  // past the refresh, with an ask every step, all held back
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  robot_contact::detail::g_locked = false;
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

// ---- a good answer ----------------------------------------------------------------------------

static void test_a_good_answer_is_kept_and_the_connection_closed(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  assert_all_consumed(pcb);
  TEST_ASSERT_FALSE(have_reading());  // not until the service closes: the response is complete then
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_the_reading_arrived();
}

static void test_the_summary_provider_wants_the_client_and_shows_whatever_is_known(void) {
  char text[96];
  s_have_wifi_ip = false;
  TEST_ASSERT_FALSE(wifi_ap_provide_summary(text, sizeof text));  // nothing known yet
  const int attempts = fake_tcp_connect_attempts();
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(attempts + 1, fake_tcp_connect_attempts(),
                                "the read did not want the client");

  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  fake_tcp_deliver(pcb, s_response, s_response_len, 0);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(wifi_ap_provide_summary(text, sizeof text));  // the AP, without the IP
  TEST_ASSERT_EQUAL_STRING("SSID 9C306A2A\nPW 1c3a4103", text);
  s_have_wifi_ip = true;
  TEST_ASSERT_TRUE(wifi_ap_provide_summary(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("IP 172.30.0.1\nSSID 9C306A2A\nPW 1c3a4103", text);
}

static void test_the_answer_is_read_when_split_at_every_byte_boundary(void) {
  for (size_t segment = 1; segment <= s_response_len; ++segment) {
    restart_clean();
    struct tcp_pcb *pcb = connect_and_accept();
    TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, segment));
    fake_tcp_peer_close(pcb);
    char msg[64];
    (void)snprintf(msg, sizeof msg, "segment size %u", (unsigned)segment);
    TEST_ASSERT_TRUE_MESSAGE(have_reading(), msg);
    assert_the_reading_arrived();
    assert_all_consumed(pcb);
  }
}

static void test_the_answer_is_read_when_each_segment_is_a_chain_of_small_nodes(void) {
  static const size_t kNodes[] = {1, 13, 256};
  for (size_t i = 0; i < sizeof kNodes / sizeof kNodes[0]; ++i) {
    restart_clean();
    struct tcp_pcb *pcb = connect_and_accept();
    TEST_ASSERT_EQUAL_INT8(ERR_OK,
                           fake_tcp_deliver_chain(pcb, s_response, s_response_len, 0, kNodes[i]));
    fake_tcp_peer_close(pcb);
    TEST_ASSERT_TRUE(have_reading());
    assert_the_reading_arrived();
    assert_all_consumed(pcb);
  }
}

static void test_body_bytes_in_the_same_segment_as_the_headers_are_read(void) {
  const char *body_start = strstr(s_response, "\r\n\r\n") + 4;
  const size_t headers_len = (size_t)(body_start - s_response);
  struct tcp_pcb *pcb = connect_and_accept();
  // The headers plus the first 20 body bytes in one segment, the rest in the next.
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, headers_len + 20, 0));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response + headers_len + 20,
                                                  s_response_len - headers_len - 20, 0));
  fake_tcp_peer_close(pcb);
  assert_the_reading_arrived();
  assert_all_consumed(pcb);
}

static void test_a_close_that_has_to_abort_returns_err_abrt(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  fake_tcp_fail_next_close(ERR_MEM, 1);
  fake_tcp_peer_close(pcb);  // the fake fails the test unless the callback returned ERR_ABRT
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_the_reading_arrived();
}

static void test_a_fresh_reading_is_asked_for_again_after_30_seconds_only_while_wanted(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_response, s_response_len, 0);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());

  advance_wanted(REFRESH_MS - 1);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  assert_the_reading_arrived();  // the old reading stays until a new fetch succeeds
}

static void test_the_fetching_stops_when_nothing_has_asked_for_10_seconds(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_response, s_response_len, 0);
  fake_tcp_peer_close(pcb);
  http_advance_polling(poll, REFRESH_MS + 20000, 1000);  // nobody asks again
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  wifi_ap_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

static void test_the_reading_is_dropped_when_the_nt4_link_drops(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_response, s_response_len, 0);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(have_reading());
  s_connected = false;
  poll();
  TEST_ASSERT_FALSE(have_reading());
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
  TEST_ASSERT_FALSE(have_reading());
  assert_retry_after_delay(RETRY_MS);
}

static void test_a_value_longer_than_the_buffer_gives_no_reading(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  char body[400];
  char long_password[200];
  memset(long_password, 'p', sizeof long_password - 1);
  long_password[sizeof long_password - 1] = '\0';
  (void)snprintf(body, sizeof body, "{\"passphrase\":\"%s\",\"ssid_suffix\":\"9C306A2A\"}",
                 long_password);
  char response[512];
  const size_t len = http_response(response, sizeof response, "HTTP/1.1 200 OK", body);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_FALSE(have_reading());
  assert_all_consumed(pcb);
}

static void test_the_service_closing_before_the_headers_are_complete_gives_no_reading(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, 20, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_reading());
  assert_all_consumed(pcb);
  assert_retry_after_delay(RETRY_MS);
}

static void test_the_service_closing_without_a_byte_gives_no_reading(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_reading());
  assert_retry_after_delay(RETRY_MS);
}

static void test_a_failed_fetch_keeps_the_previous_reading(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_response, s_response_len, 0);
  fake_tcp_peer_close(pcb);
  advance_wanted(REFRESH_MS);
  pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  fake_tcp_peer_close(pcb);  // nothing came
  assert_the_reading_arrived();
}

// ---- errors and timeouts ----------------------------------------------------------------------

static void test_connect_refused_frees_the_pcb_and_retries_in_3_seconds(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_refuse(pcb, ERR_RST);  // the err callback; lwIP has already freed the pcb
  TEST_ASSERT_FALSE(have_reading());
  assert_retry_after_delay(RETRY_MS);
}

static void test_a_reset_in_the_middle_of_the_body_retries_without_touching_the_pcb(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len / 2, 0));
  fake_tcp_peer_reset(pcb);
  TEST_ASSERT_FALSE(have_reading());
  assert_retry_after_delay(RETRY_MS);
}

static void test_an_abort_error_from_lwip_retries(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_peer_abort_err(pcb, ERR_ABRT);
  assert_retry_after_delay(RETRY_MS);
}

static void test_no_answer_to_the_connect_times_out_at_3_seconds(void) {
  struct tcp_pcb *pcb = start_request();
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_retry_after_delay(RETRY_MS);
}

static void test_no_answer_to_the_request_times_out_at_3_seconds(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_response, 40, 0);  // some bytes, then silence
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_all_consumed(pcb);
  assert_retry_after_delay(RETRY_MS);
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
  wifi_ap_client_want();
  poll();  // and starts a fresh request at once when it is back
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

static void test_no_free_pcb_retries_in_3_seconds_without_crashing(void) {
  fake_lwip_set_pcb_pool(0);
  wifi_ap_client_want();
  poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  fake_lwip_set_pcb_pool(10);
  assert_retry_after_delay(RETRY_MS);
}

static void test_a_failing_tcp_connect_aborts_the_pcb_and_retries(void) {
  fake_tcp_set_connect_result(ERR_RTE);
  wifi_ap_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_TRUE(fake_tcp_closed(fake_tcp_last_pcb()));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_tcp_set_connect_result(ERR_OK);
  assert_retry_after_delay(RETRY_MS);
}

static void test_a_request_that_cannot_be_written_closes_and_retries(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_reading());
  assert_retry_after_delay(RETRY_MS);
}

static void test_a_tcp_output_error_after_a_good_write_does_not_abandon_the_request(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_FALSE_MESSAGE(fake_tcp_closed(pcb), "the queued request was abandoned");
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  fake_tcp_deliver(pcb, s_response, s_response_len, 0);
  fake_tcp_peer_close(pcb);
  assert_the_reading_arrived();
}

// ---- the clock --------------------------------------------------------------------------------

// The deadlines are uint32 milliseconds compared by signed difference, so a deadline must be
// refreshed within 24.8 days of its use. This case starts a request, then moves the clock so the
// retry delay and the next request's timeout both straddle the 2^32 ms wrap.
static void test_the_schedule_and_the_timeout_survive_the_uint32_clock_wrap(void) {
  struct tcp_pcb *pcb = start_request();
  http_put_clock_before_wrap(4000);
  fake_tcp_refuse(pcb, ERR_RST);  // the retry is due 1 s before the wrap
  const int attempts = fake_tcp_connect_attempts();
  advance_wanted(RETRY_MS - 1);
  TEST_ASSERT_EQUAL_INT(attempts, fake_tcp_connect_attempts());
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(attempts + 1, fake_tcp_connect_attempts());

  pcb = fake_tcp_last_pcb();  // now 1 s before the wrap: its 3 s timeout ends 2 s after it
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_retry_after_delay(RETRY_MS);

  // A success 1 s before the wrap is refreshed 30 s later, across it.
  restart_clean();
  pcb = start_request();
  http_put_clock_before_wrap(1000);
  fake_tcp_accept(pcb);
  fake_tcp_deliver(pcb, s_response, s_response_len, 0);
  fake_tcp_peer_close(pcb);
  const int fetches = fake_tcp_connect_attempts();
  advance_wanted(REFRESH_MS - 1);
  TEST_ASSERT_EQUAL_INT(fetches, fake_tcp_connect_attempts());
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(fetches + 1, fake_tcp_connect_attempts());
}

// poll() compares "now - next_at" as a signed difference and init() (and an NT4 drop) set next_at
// to 0: after 2^31 ms (24.8 days) of uptime that reads as "due in the future" and nothing starts
// until the 32-bit clock wraps, 24.8 days later.
static void test_a_request_still_starts_after_25_days_of_uptime(void) {
  http_advance_polling(poll, 1, 1);
  fake_clock_set_us((uint64_t)25 * 24 * 3600 * 1000 * 1000);
  wifi_ap_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, fake_tcp_connect_attempts(), "no request after 25 days");

  restart_clean();  // the same after an NT4 reconnect, which also sets the deadline to 0
  fake_clock_set_us((uint64_t)25 * 24 * 3600 * 1000 * 1000);
  s_connected = false;
  poll();
  s_connected = true;
  wifi_ap_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, fake_tcp_connect_attempts(), "no request after a reconnect");
}

// A deadline that a finished request left in the future must not age into "the future" again while
// nothing asks for 2^31 ms.
static void test_a_deadline_left_by_a_finished_request_does_not_age_into_the_future(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  fake_clock_set_us((uint64_t)12 * 24 * 3600 * 1000 * 1000);
  poll();  // idle, nobody asking
  fake_clock_set_us((uint64_t)25 * 24 * 3600 * 1000 * 1000);
  wifi_ap_client_want();
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, fake_tcp_connect_attempts(), "no request after 25 days idle");
}

// The wanted-until time is compared by signed difference: with nobody asking for 2^31 ms (24.8 days)
// it flips to "wanted" and starts requests nobody asked for.
static void test_nothing_starts_after_25_idle_days_with_nobody_asking(void) {
  s_connected = false;
  wifi_ap_client_want();
  http_advance_polling(poll, 25u * 24u * 3600u * 1000u, 3600u * 1000u);
  s_connected = true;
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_tcp_connect_attempts(), "request nobody asked for");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_sent_until_a_widget_asks_and_the_nt4_link_is_up);
  RUN_TEST(test_the_request_goes_to_the_server_on_port_4800_with_the_documented_text);
  RUN_TEST(test_no_new_request_while_the_robot_is_enabled_but_a_running_one_finishes);
  RUN_TEST(test_a_good_answer_is_kept_and_the_connection_closed);
  RUN_TEST(test_the_summary_provider_wants_the_client_and_shows_whatever_is_known);
  RUN_TEST(test_the_answer_is_read_when_split_at_every_byte_boundary);
  RUN_TEST(test_the_answer_is_read_when_each_segment_is_a_chain_of_small_nodes);
  RUN_TEST(test_body_bytes_in_the_same_segment_as_the_headers_are_read);
  RUN_TEST(test_a_close_that_has_to_abort_returns_err_abrt);
  RUN_TEST(test_a_fresh_reading_is_asked_for_again_after_30_seconds_only_while_wanted);
  RUN_TEST(test_the_fetching_stops_when_nothing_has_asked_for_10_seconds);
  RUN_TEST(test_the_reading_is_dropped_when_the_nt4_link_drops);
  RUN_TEST(test_a_huge_answer_is_consumed_without_a_reading_and_without_growing);
  RUN_TEST(test_a_value_longer_than_the_buffer_gives_no_reading);
  RUN_TEST(test_the_service_closing_before_the_headers_are_complete_gives_no_reading);
  RUN_TEST(test_the_service_closing_without_a_byte_gives_no_reading);
  RUN_TEST(test_a_failed_fetch_keeps_the_previous_reading);
  RUN_TEST(test_connect_refused_frees_the_pcb_and_retries_in_3_seconds);
  RUN_TEST(test_a_reset_in_the_middle_of_the_body_retries_without_touching_the_pcb);
  RUN_TEST(test_an_abort_error_from_lwip_retries);
  RUN_TEST(test_no_answer_to_the_connect_times_out_at_3_seconds);
  RUN_TEST(test_no_answer_to_the_request_times_out_at_3_seconds);
  RUN_TEST(test_a_timeout_whose_close_fails_aborts_the_pcb);
  RUN_TEST(test_the_nt4_link_dropping_mid_request_closes_the_pcb);
  RUN_TEST(test_no_free_pcb_retries_in_3_seconds_without_crashing);
  RUN_TEST(test_a_failing_tcp_connect_aborts_the_pcb_and_retries);
  RUN_TEST(test_a_request_that_cannot_be_written_closes_and_retries);
  RUN_TEST(test_a_tcp_output_error_after_a_good_write_does_not_abandon_the_request);
  RUN_TEST(test_the_schedule_and_the_timeout_survive_the_uint32_clock_wrap);
  RUN_TEST(test_a_request_still_starts_after_25_days_of_uptime);
  RUN_TEST(test_nothing_starts_after_25_idle_days_with_nobody_asking);
  RUN_TEST(test_a_deadline_left_by_a_finished_request_does_not_age_into_the_future);
  return UNITY_END();
}
