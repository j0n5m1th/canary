// src/radio/radio_client.cpp, the real file, through the fake lwIP: the ~1 Hz "GET /status" poll of
// the FRC radio and the readings it exposes.
//
// A case that exposes a firmware bug is written against the correct behavior and is ignored until
// the flag below is 1.

#include <cstdio>
#include <cstring>
#include <initializer_list>

#include "fake_clock.h"
#include "robot_contact/robot_contact.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "http_client_fixture.h"
#include "lwip/tcp.h"
#include "radio/radio_client.h"
#include "radio/radio_client_schedule.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "nt4_link_stub.h"
#include "unity.h"

#define RADIO_IP_TEXT "10.12.34.1"
#define POLL_MS radio_client_schedule::kPollIntervalMs
#define BACKOFF_MS radio_client_schedule::kRetryBackoffMs
#define TIMEOUT_MS radio_client_schedule::kRequestTimeoutMs
#define WANTED_FOR_MS 5000u
#define BODY_CAP 1536u

static bool s_connected;
static bool s_eth_known;

extern "C" {
bool nt4_is_connected(void) {
  nt4_stub_observe(s_connected);
  return s_connected;
}
uint32_t nt4_session_id(void) {
  return nt4_stub_session(s_connected);
}
}

// C++ linkage, as declared in systemcore_diag_client.h: the Systemcore's eth0 address learned over
// phone-home, from which the radio's address is derived.
bool systemcore_diag_provide_eth_ip(char *out, size_t out_size) {
  if (!s_eth_known) {
    return false;
  }
  snprintf(out, out_size, "%s", "10.12.34.2");
  return true;
}

static const char kBody[] =
    "{\"status\":\"ACTIVE\",\"version\":\"VH-109_2.0.1\",\"teamNumber\":1234,"
    "\"networkStatus24\":{\"ssid\":\"FRC-TEAM-test\",\"isLinked\":true,"
    "\"signalDbm\":-47,\"noiseDbm\":-92,\"signalNoiseRatio\":45,"
    "\"rxRateMbps\":54.0,\"txRateMbps\":72.25,\"bandwidthUsedMbps\":3.5,"
    "\"dataAgeMs\":120},"
    "\"networkStatus6\":{\"isLinked\":false,\"bandwidthUsedMbps\":0.0}}";
static const char kRequest[] =
    "GET /status HTTP/1.1\r\nHost: " RADIO_IP_TEXT
    "\r\nUser-Agent: canary\r\nAccept: application/json\r\nConnection: close\r\n\r\n";

static char s_response[4096];
static size_t s_response_len;
static char s_request[256];

// Every provider call marks the radio wanted, as a widget polling it does.
static void ask(void) {
  char text[32];
  (void)radio_provide_reachable(text, sizeof text);
}

static void wanted_poll(void) {
  ask();
  radio_client_poll();
}

static void restart_clean(void) {
  s_connected = false;
  radio_client_poll();
  fake_lwip_reset();
  fake_tusb_reset();
  s_connected = true;
  robot_contact::detail::g_locked = false;
  s_eth_known = true;
  radio_client_init();
}

static void make_response(const char *status_line, const char *body) {
  s_response_len = http_response(s_response, sizeof s_response, status_line, body);
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  restart_clean();
  make_response("HTTP/1.1 200 OK", kBody);
}

void tearDown(void) {
  s_connected = false;
  radio_client_poll();
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

static void advance_wanted(uint32_t total_ms) {
  http_advance_polling(wanted_poll, total_ms, 100);
}

static struct tcp_pcb *start_request(void) {
  wanted_poll();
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

// Nothing for delay_ms - 1 ms, then exactly one new request.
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

static void assert_reachable(const char *expected) {
  char text[16];
  TEST_ASSERT_TRUE_MESSAGE(radio_provide_reachable(text, sizeof text), "an empty Reachable row");
  TEST_ASSERT_EQUAL_STRING(expected, text);
}

static bool have_status(void) {
  char text[48];
  TEST_ASSERT_TRUE(radio_provide_status(text, sizeof text));
  return strcmp(text, "--") != 0;
}

// Every row but Reachable says "--", and the bandwidth bar has nothing: no old reading stays up.
static void assert_no_reading_shown(void) {
  char text[48];
  for (auto row :
       {radio_provide_status, radio_provide_version, radio_provide_band, radio_provide_ssid,
        radio_provide_signal, radio_provide_snr, radio_provide_trip}) {
    TEST_ASSERT_TRUE(row(text, sizeof text));
    TEST_ASSERT_EQUAL_STRING("--", text);
  }
  double mbps = 0;
  TEST_ASSERT_FALSE(radio_provide_bandwidth_mbps(&mbps));
}

static void assert_the_reading_arrived(void) {
  char text[48];
  TEST_ASSERT_TRUE(radio_provide_status(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("ACTIVE", text);
  TEST_ASSERT_TRUE(radio_provide_version(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("VH-109_2.0.1", text);
  TEST_ASSERT_TRUE(radio_provide_ssid(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("FRC-TEAM-test", text);
  TEST_ASSERT_TRUE(radio_provide_signal(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("-47 dBm", text);
  TEST_ASSERT_TRUE(radio_provide_snr(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("45 dB", text);
  double mbps = 0;
  TEST_ASSERT_TRUE(radio_provide_bandwidth_mbps(&mbps));
  TEST_ASSERT_EQUAL_DOUBLE(3.5, mbps);
  assert_reachable("Yes");
}

// The radio answered: the body delivered and the connection closed.
static void answer(struct tcp_pcb *pcb) {
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  fake_tcp_peer_close(pcb);
}

// ---- starting a request -----------------------------------------------------------------------

static void test_nothing_is_sent_until_a_widget_asks_and_the_nt4_link_is_up(void) {
  http_advance_polling(radio_client_poll, 20000, 1000);  // nobody asked
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  s_connected = false;
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  s_connected = true;
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_the_request_goes_to_the_radio_on_port_80_with_the_documented_text(void) {
  struct tcp_pcb *pcb = start_request();
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(80, port);
  ip4_addr_t expected;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(RADIO_IP_TEXT, &expected));
  TEST_ASSERT_EQUAL_UINT32(expected.addr, addr->addr);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_output_calls(pcb));
  http_take_request(pcb, s_request, sizeof s_request);
  TEST_ASSERT_EQUAL_STRING(kRequest, s_request);
}

static void
test_no_request_until_the_systemcore_eth0_address_is_known_then_it_is_asked_again_in_2_seconds(
    void) {
  s_eth_known = false;
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  s_eth_known = true;
  // A missing address is a failed attempt like any other: the poller asks again after the back-off.
  advance_wanted(BACKOFF_MS - 1);
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

// BEHAVIOR: RADIO-SHOW-001
static void test_no_new_request_while_the_robot_is_enabled_but_a_running_one_finishes(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  robot_contact::detail::g_locked = true;
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  fake_tcp_peer_close(pcb);
  assert_the_reading_arrived();  // the request in flight completed
  http_advance_polling(wanted_poll, 10000, 100);
  assert_the_reading_arrived();  // and stays up while nothing is asked
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  robot_contact::detail::g_locked = false;
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

static void test_the_polling_stops_when_nothing_has_asked_for_5_seconds(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  answer(pcb);
  http_advance_polling(radio_client_poll, WANTED_FOR_MS + 10000, 100);  // nobody asks again
  const int attempts = fake_tcp_connect_attempts();
  TEST_ASSERT_TRUE(attempts <= 6);
  http_advance_polling(radio_client_poll, 20000, 100);
  TEST_ASSERT_EQUAL_INT(attempts, fake_tcp_connect_attempts());
  if (fake_tcp_last_pcb() != nullptr && !fake_tcp_closed(fake_tcp_last_pcb())) {
    fake_tcp_peer_close(fake_tcp_last_pcb());  // a request still open at the stop
  }
}

// ---- a good answer ----------------------------------------------------------------------------

static void test_a_good_answer_is_kept_once_the_radio_closes_and_the_next_poll_is_in_1_second(
    void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  assert_all_consumed(pcb);
  TEST_ASSERT_FALSE(have_status());  // the response is complete only at the close
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_the_reading_arrived();
  assert_next_request_after(POLL_MS);
}

static void test_the_answer_is_read_when_split_at_every_byte_boundary(void) {
  for (size_t segment = 1; segment <= s_response_len; ++segment) {
    restart_clean();
    struct tcp_pcb *pcb = connect_and_accept();
    TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, segment));
    fake_tcp_peer_close(pcb);
    char msg[64];
    (void)snprintf(msg, sizeof msg, "segment size %u", (unsigned)segment);
    TEST_ASSERT_TRUE_MESSAGE(have_status(), msg);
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
                           fake_tcp_deliver_chain(pcb, s_response, s_response_len, 128, kNodes[i]));
    fake_tcp_peer_close(pcb);
    assert_the_reading_arrived();
    assert_all_consumed(pcb);
  }
}

static void test_body_bytes_in_the_same_segment_as_the_headers_are_read(void) {
  const char *body_start = strstr(s_response, "\r\n\r\n") + 4;
  const size_t headers_len = (size_t)(body_start - s_response);
  struct tcp_pcb *pcb = connect_and_accept();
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

static void test_the_trip_time_covers_the_connect_and_the_exchange_and_survives_the_71_minute_wrap(
    void) {
  fake_clock_set_us((((uint64_t)1) << 32) - 5000u);  // time_us_32() wraps 5 ms into the request
  struct tcp_pcb *pcb = start_request();
  fake_clock_advance_ms(12);
  fake_tcp_accept(pcb);
  http_take_request(pcb, s_request, sizeof s_request);
  answer(pcb);
  char text[32];
  TEST_ASSERT_TRUE(radio_provide_trip(text, sizeof text));
  TEST_ASSERT_EQUAL_STRING("12.0 ms", text);
}

// BEHAVIOR: RADIO-SHOW-001
static void test_a_failed_poll_reports_the_radio_unreachable_and_shows_no_old_values(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  answer(pcb);
  assert_next_request_after(POLL_MS);
  pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  fake_tcp_peer_close(pcb);  // nothing came
  assert_reachable("No");
  assert_no_reading_shown();
}

// BEHAVIOR: RADIO-SHOW-001
static void test_reachable_says_no_until_the_radio_has_answered(void) {
  s_eth_known = false;
  assert_reachable("No");  // not even an address to ask
  s_eth_known = true;
  advance_wanted(BACKOFF_MS);
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  fake_tcp_refuse(pcb, ERR_RST);
  assert_reachable("No");
}

// BEHAVIOR: RADIO-SHOW-001
static void test_reachable_says_no_again_once_the_session_of_the_reading_is_over(void) {
  answer(connect_and_accept());
  assert_reachable("Yes");
  s_connected = false;
  radio_client_poll();
  assert_reachable("No");
  s_connected = true;
  assert_reachable("No");  // a new session has not heard from the radio yet
}

// BEHAVIOR: RADIO-SHOW-001
static void test_a_reading_is_dropped_once_nothing_has_asked_for_it_for_5_seconds(void) {
  answer(connect_and_accept());
  assert_reachable("Yes");
  fake_clock_advance_ms(WANTED_FOR_MS + 1);  // another page is up: nothing asks, no poll fails
  assert_reachable("No");
  assert_no_reading_shown();
}

// BEHAVIOR: RADIO-SHOW-001
static void test_a_request_that_cannot_be_written_drops_the_last_reading(void) {
  answer(connect_and_accept());
  assert_next_request_after(POLL_MS);
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(fake_tcp_last_pcb()));
  assert_reachable("No");
}

// ---- answers that are not a reading -----------------------------------------------------------

static void test_an_answer_with_no_json_gives_no_reading_and_backs_off_2_seconds(void) {
  make_response("HTTP/1.1 200 OK", "<html>not the radio</html>");
  struct tcp_pcb *pcb = connect_and_accept();
  answer(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_status());
  assert_all_consumed(pcb);
  assert_next_request_after(BACKOFF_MS);
}

// The request is HTTP/1.1, so the radio may answer chunked: a chunk-size line comes before the JSON.
static void test_a_chunk_size_line_before_the_json_is_skipped(void) {
  s_response_len =
      (size_t)snprintf(s_response, sizeof s_response,
                       "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1a3\r\n%s", kBody);
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(have_status());
  assert_all_consumed(pcb);
}

static void test_a_body_cut_off_mid_value_gives_no_reading(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len - 40, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_FALSE(have_status());
  assert_all_consumed(pcb);
  assert_next_request_after(BACKOFF_MS);
}

static void test_a_status_body_that_fills_the_buffer_exactly_is_read(void) {
  // The body is the buffer's size: it is parsed at once, without waiting for the close.
  char pad[BODY_CAP + 1];
  const size_t body_len = BODY_CAP;
  const int n = snprintf(pad, sizeof pad, "{\"status\":\"ACTIVE\",\"pad\":\"");
  memset(pad + n, 'x', body_len - (size_t)n - 2);
  pad[body_len - 2] = '"';
  pad[body_len - 1] = '}';
  pad[body_len] = 0;
  make_response("HTTP/1.1 200 OK", pad);
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_all_consumed(pcb);
  TEST_ASSERT_TRUE(have_status());
}

static void test_a_status_body_longer_than_the_buffer_is_read_from_what_fits(void) {
  // The fields the page reads come first, then 2 KB of something new.
  char body[3000];
  const int n = snprintf(body, sizeof body,
                         "{\"status\":\"ACTIVE\",\"version\":\"VH-109_2.0.1\",\"future\":\"");
  memset(body + n, 'x', 2000);
  memcpy(body + n + 2000, "\"}", 3);
  make_response("HTTP/1.1 200 OK", body);
  TEST_ASSERT_TRUE(s_response_len > BODY_CAP);
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 1460));
  assert_all_consumed(pcb);
  TEST_ASSERT_TRUE_MESSAGE(have_status(), "the fields at the front were not used");
}

static void test_a_huge_answer_is_consumed_without_overrunning_the_buffer(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  static char junk[4096];
  memset(junk, 'x', sizeof junk);
  // A 200 head, then body bytes: the radio client closes at 1536 of them, so the second segment ends it.
  static const char kHead[] = "HTTP/1.1 200 OK\r\n\r\n";
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, kHead, sizeof kHead - 1, 0));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, junk, 1460, 0));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, junk, 1460, 0));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_all_consumed(pcb);
  TEST_ASSERT_FALSE(have_status());
  assert_next_request_after(BACKOFF_MS);
}

static void test_the_radio_closing_without_a_byte_gives_no_reading(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_status());
  assert_next_request_after(BACKOFF_MS);
}

// ---- errors and timeouts ----------------------------------------------------------------------

static void test_connect_refused_frees_the_pcb_and_backs_off_2_seconds(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_refuse(pcb, ERR_RST);  // the err callback; lwIP has already freed the pcb
  TEST_ASSERT_FALSE(have_status());
  assert_next_request_after(BACKOFF_MS);
}

static void test_a_reset_in_the_middle_of_the_body_backs_off_without_touching_the_pcb(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len / 2, 0));
  fake_tcp_peer_reset(pcb);
  TEST_ASSERT_FALSE(have_status());
  assert_next_request_after(BACKOFF_MS);
}

static void test_an_abort_error_from_lwip_backs_off(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_peer_abort_err(pcb, ERR_ABRT);
  assert_next_request_after(BACKOFF_MS);
}

static void test_no_answer_to_the_connect_times_out_at_2_seconds(void) {
  struct tcp_pcb *pcb = start_request();
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_next_request_after(BACKOFF_MS);
}

static void test_no_answer_to_the_request_times_out_at_2_seconds(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_response, 40, 0);  // some bytes, then silence
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_all_consumed(pcb);
  assert_next_request_after(BACKOFF_MS);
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
  radio_client_poll();
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  s_connected = true;
  wanted_poll();  // a fresh request at once when it is back
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

static void test_no_free_pcb_backs_off_2_seconds_without_crashing(void) {
  fake_lwip_set_pcb_pool(0);
  wanted_poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  fake_lwip_set_pcb_pool(10);
  assert_next_request_after(BACKOFF_MS);
}

static void test_a_failing_tcp_connect_aborts_the_pcb_and_backs_off(void) {
  fake_tcp_set_connect_result(ERR_RTE);
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_TRUE(fake_tcp_closed(fake_tcp_last_pcb()));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_tcp_set_connect_result(ERR_OK);
  assert_next_request_after(BACKOFF_MS);
}

static void test_a_request_that_cannot_be_written_closes_and_backs_off(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_FALSE(have_status());
  assert_next_request_after(BACKOFF_MS);
}

static void test_a_tcp_output_error_after_a_good_write_does_not_abandon_the_request(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_FALSE_MESSAGE(fake_tcp_closed(pcb), "the queued request was abandoned");
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  answer(pcb);
  assert_the_reading_arrived();
}

// ---- the clock --------------------------------------------------------------------------------

// The retry delay is a 64-bit time and the timeout an unsigned 32-bit difference. These cases move
// the clock so both straddle the 2^32 ms wrap.
static void test_the_schedule_and_the_timeout_survive_the_uint32_clock_wrap(void) {
  struct tcp_pcb *pcb = start_request();
  http_put_clock_before_wrap(3000);
  fake_tcp_refuse(pcb, ERR_RST);  // the retry is due 1 s before the wrap
  assert_next_request_after(BACKOFF_MS);

  pcb = fake_tcp_last_pcb();  // started 1 s before the wrap: its 2 s timeout ends at the wrap
  fake_tcp_accept(pcb);
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_wanted(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_next_request_after(BACKOFF_MS);
}

static void test_a_request_starts_after_25_days_of_uptime(void) {
  fake_clock_set_us((uint64_t)25 * 24 * 3600 * 1000 * 1000);
  s_connected = false;
  radio_client_poll();
  s_connected = true;
  radio_client_init();
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

// The wanted-until time is compared by signed difference: with nobody asking for 2^31 ms (24.8 days)
// it flips to "wanted" and starts requests nobody asked for.
static void test_nothing_starts_after_25_idle_days_with_nobody_asking(void) {
  s_connected = false;
  ask();
  http_advance_polling(radio_client_poll, 25u * 24u * 3600u * 1000u, 3600u * 1000u);
  s_connected = true;
  radio_client_poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_tcp_connect_attempts(), "request nobody asked for");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_sent_until_a_widget_asks_and_the_nt4_link_is_up);
  RUN_TEST(test_the_request_goes_to_the_radio_on_port_80_with_the_documented_text);
  RUN_TEST(
      test_no_request_until_the_systemcore_eth0_address_is_known_then_it_is_asked_again_in_2_seconds);
  RUN_TEST(test_no_new_request_while_the_robot_is_enabled_but_a_running_one_finishes);
  RUN_TEST(test_the_polling_stops_when_nothing_has_asked_for_5_seconds);
  RUN_TEST(test_a_good_answer_is_kept_once_the_radio_closes_and_the_next_poll_is_in_1_second);
  RUN_TEST(test_the_answer_is_read_when_split_at_every_byte_boundary);
  RUN_TEST(test_the_answer_is_read_when_each_segment_is_a_chain_of_small_nodes);
  RUN_TEST(test_body_bytes_in_the_same_segment_as_the_headers_are_read);
  RUN_TEST(test_a_close_that_has_to_abort_returns_err_abrt);
  RUN_TEST(test_the_trip_time_covers_the_connect_and_the_exchange_and_survives_the_71_minute_wrap);
  RUN_TEST(test_a_failed_poll_reports_the_radio_unreachable_and_shows_no_old_values);
  RUN_TEST(test_reachable_says_no_until_the_radio_has_answered);
  RUN_TEST(test_reachable_says_no_again_once_the_session_of_the_reading_is_over);
  RUN_TEST(test_a_reading_is_dropped_once_nothing_has_asked_for_it_for_5_seconds);
  RUN_TEST(test_a_request_that_cannot_be_written_drops_the_last_reading);
  RUN_TEST(test_an_answer_with_no_json_gives_no_reading_and_backs_off_2_seconds);
  RUN_TEST(test_a_chunk_size_line_before_the_json_is_skipped);
  RUN_TEST(test_a_body_cut_off_mid_value_gives_no_reading);
  RUN_TEST(test_a_status_body_that_fills_the_buffer_exactly_is_read);
  RUN_TEST(test_a_status_body_longer_than_the_buffer_is_read_from_what_fits);
  RUN_TEST(test_a_huge_answer_is_consumed_without_overrunning_the_buffer);
  RUN_TEST(test_the_radio_closing_without_a_byte_gives_no_reading);
  RUN_TEST(test_connect_refused_frees_the_pcb_and_backs_off_2_seconds);
  RUN_TEST(test_a_reset_in_the_middle_of_the_body_backs_off_without_touching_the_pcb);
  RUN_TEST(test_an_abort_error_from_lwip_backs_off);
  RUN_TEST(test_no_answer_to_the_connect_times_out_at_2_seconds);
  RUN_TEST(test_no_answer_to_the_request_times_out_at_2_seconds);
  RUN_TEST(test_a_timeout_whose_close_fails_aborts_the_pcb);
  RUN_TEST(test_the_nt4_link_dropping_mid_request_closes_the_pcb);
  RUN_TEST(test_no_free_pcb_backs_off_2_seconds_without_crashing);
  RUN_TEST(test_a_failing_tcp_connect_aborts_the_pcb_and_backs_off);
  RUN_TEST(test_a_request_that_cannot_be_written_closes_and_backs_off);
  RUN_TEST(test_a_tcp_output_error_after_a_good_write_does_not_abandon_the_request);
  RUN_TEST(test_the_schedule_and_the_timeout_survive_the_uint32_clock_wrap);
  RUN_TEST(test_a_request_starts_after_25_days_of_uptime);
  RUN_TEST(test_nothing_starts_after_25_idle_days_with_nobody_asking);
  return UNITY_END();
}
