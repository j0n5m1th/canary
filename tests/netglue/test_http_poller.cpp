// src/network/http_poller.cpp, the real file, through the fake lwIP and a small client of its own:
// the rules every on-demand HTTP client shares (when a request may start, how long it is paced, what
// the NT4 link and the Robot-contact lock do to it). The clients' own tests (hwmon, wifi_ap,
// pkg_version, radio) keep what is particular to each service.

#include <cstdio>
#include <cstring>

#include "debug_log.h"
#include "robot_contact/robot_contact.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "http_client_fixture.h"
#include "lwip/ip4_addr.h"
#include "lwip/tcp.h"
#include "network/http_poller.h"
#include "network/http_request.h"
#include "unity.h"

#define PORT 8080
#define WANTED_FOR_MS 10000u
#define OK_GAP_MS 1000u
#define FAIL_GAP_MS 3000u
#define TIMEOUT_MS 3000u

static bool s_connected;
static bool s_prepare_ok;
static int s_prepare_calls;
static int s_done_count;
static int s_data_bytes;
static HttpGetResult s_done_result;

extern "C" {
bool nt4_is_connected(void) {
  return s_connected;
}
}

static bool prepare(ip4_addr_t *host) {
  ++s_prepare_calls;
  if (!s_prepare_ok) {
    return false;
  }
  return ip4addr_aton("10.0.0.2", host) == 1;
}

static const char *path() {
  return "/x";
}

static bool on_data(const uint8_t *, size_t len) {
  s_data_bytes += static_cast<int>(len);
  return true;
}

// A service that closed the connection after answering is a good exchange; anything else is not.
static bool on_done(HttpGetResult result, int) {
  ++s_done_count;
  s_done_result = result;
  return result == HttpGetResult::kPeerClosed;
}

static const HttpPollerClient kClient = {PORT,                 // port
                                         TIMEOUT_MS,           // timeout_ms
                                         WANTED_FOR_MS,        // wanted_for_ms
                                         OK_GAP_MS,            // ok_gap_ms
                                         FAIL_GAP_MS,          // fail_gap_ms
                                         false,                // always_wanted
                                         nullptr,              // extra_headers
                                         prepare,              // prepare
                                         path,                 // path
                                         on_data,              // on_data
                                         on_done};             // on_done
static const HttpPollerClient kAlwaysWanted = {PORT,           // port
                                               TIMEOUT_MS,     // timeout_ms
                                               WANTED_FOR_MS,  // wanted_for_ms
                                               OK_GAP_MS,      // ok_gap_ms
                                               FAIL_GAP_MS,    // fail_gap_ms
                                               true,           // always_wanted
                                               nullptr,        // extra_headers
                                               prepare,        // prepare
                                               path,           // path
                                               on_data,        // on_data
                                               on_done};       // on_done

static const HttpPollerClient kWithHeaders = {PORT,                                // port
                                              TIMEOUT_MS,                          // timeout_ms
                                              WANTED_FOR_MS,                       // wanted_for_ms
                                              OK_GAP_MS,                           // ok_gap_ms
                                              FAIL_GAP_MS,                         // fail_gap_ms
                                              false,                               // always_wanted
                                              "User-Agent: t\r\nAccept: */*\r\n",  // extra_headers
                                              prepare,                             // prepare
                                              path,                                // path
                                              on_data,                             // on_data
                                              on_done};                            // on_done

static const char *long_path() {
  static char path[256];  // longer than HttpGet's 192-byte request buffer
  memset(path, 'a', sizeof path - 1);
  path[0] = '/';
  return path;
}

static const HttpPollerClient kLongPath = {PORT,           // port
                                           TIMEOUT_MS,     // timeout_ms
                                           WANTED_FOR_MS,  // wanted_for_ms
                                           OK_GAP_MS,      // ok_gap_ms
                                           FAIL_GAP_MS,    // fail_gap_ms
                                           false,          // always_wanted
                                           nullptr,        // extra_headers
                                           prepare,        // prepare
                                           long_path,      // path
                                           on_data,        // on_data
                                           on_done};       // on_done

static char s_trace[512];

static void capture_trace(const char *line, size_t len) {
  const size_t used = strlen(s_trace);
  if (used + len < sizeof s_trace) {
    memcpy(s_trace + used, line, len + 1);
  }
}

static HttpPoller s_poller(&kClient);
static HttpPoller s_always(&kAlwaysWanted);
static HttpPoller s_with_headers(&kWithHeaders);

static void poll(void) {
  s_poller.poll();
}

static void always_poll(void) {
  s_always.poll();
}

static void wanted_poll(void) {
  s_poller.want();
  s_poller.poll();
}

static void advance_wanted(uint32_t total_ms) {
  http_advance_polling(wanted_poll, total_ms, 100);
}

// The service answers (a 200 with no body) and closes: the exchange HttpGet calls whole.
static void answer_and_close(struct tcp_pcb *pcb) {
  static const char kAnswer[] = "HTTP/1.1 200 OK\r\n\r\n";
  fake_tcp_deliver(pcb, kAnswer, sizeof(kAnswer) - 1, 0);
  fake_tcp_peer_close(pcb);
}

static void drop_the_link(void) {
  s_connected = false;
  poll();
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  fake_lwip_reset();
  s_connected = true;
  robot_contact::detail::g_locked = false;
  s_prepare_ok = true;
  s_prepare_calls = 0;
  s_done_count = 0;
  s_data_bytes = 0;
  s_done_result = HttpGetResult::kPeerClosed;
  s_poller.init();
  s_always.init();
  s_trace[0] = '\0';
  debug_log_set_transport(capture_trace);
}

void tearDown(void) {
  debug_log_set_transport(nullptr);
  drop_the_link();
  always_poll();  // the always-wanted poller sees the link down too, and lets go of its pcb
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

// Starts a request, accepts it and takes the request text; the exchange is still running.
static struct tcp_pcb *start_and_accept(void) {
  wanted_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  char request[128];
  TEST_ASSERT_TRUE(http_take_request(pcb, request, sizeof request) > 0);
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

// ---- when a request may start -----------------------------------------------------------------

static void test_nothing_is_sent_until_a_reader_asks_and_the_nt4_link_is_up(void) {
  http_advance_polling(poll, 20000, 1000);  // nobody asked
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  s_connected = false;
  s_poller.want();
  poll();
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());

  s_connected = true;
  poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_the_request_goes_to_the_clients_host_and_port(void) {
  wanted_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(PORT, port);
  ip4_addr_t expected;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton("10.0.0.2", &expected));
  TEST_ASSERT_EQUAL_UINT32(expected.addr, addr->addr);
  fake_tcp_accept(pcb);
  char request[128];
  http_take_request(pcb, request, sizeof request);
  TEST_ASSERT_EQUAL_STRING("GET /x HTTP/1.1\r\nHost: 10.0.0.2:8080\r\nConnection: close\r\n\r\n",
                           request);
  answer_and_close(pcb);
}

// Polls, and answers whatever request has just been opened, so each exchange is a good one.
static void serve_poll(void) {
  poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  if (pcb != nullptr && !fake_tcp_closed(pcb)) {
    fake_tcp_accept(pcb);
    answer_and_close(pcb);
  }
}

static void test_the_polling_stops_when_nothing_has_asked_for_the_wanted_time(void) {
  s_poller.want();  // one ask, at t = 0: the polling stays alive for WANTED_FOR_MS
  http_advance_polling(serve_poll, WANTED_FOR_MS + 2000, 100);
  const int while_wanted = fake_tcp_connect_attempts();
  TEST_ASSERT_TRUE(while_wanted >= 2);  // it kept polling at the OK gap while wanted
  http_advance_polling(serve_poll, 60000, 100);
  TEST_ASSERT_EQUAL_INT(while_wanted, fake_tcp_connect_attempts());  // and stopped once it expired
}

static void test_a_client_that_is_always_wanted_polls_without_any_ask(void) {
  always_poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  answer_and_close(pcb);
  http_advance_polling(always_poll, OK_GAP_MS - 1, 100);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  http_advance_polling(always_poll, 1, 1);
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  answer_and_close(pcb);
}

static void test_no_new_request_while_the_robot_contact_lock_is_on_but_a_running_one_finishes(
    void) {
  struct tcp_pcb *pcb = start_and_accept();
  robot_contact::detail::g_locked = true;
  answer_and_close(pcb);
  TEST_ASSERT_EQUAL_INT(1, s_done_count);  // the exchange in flight completed
  advance_wanted(10000);                   // many gaps' worth of asks, all held back
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  robot_contact::detail::g_locked = false;
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  struct tcp_pcb *second = fake_tcp_last_pcb();
  fake_tcp_accept(second);
  answer_and_close(second);
}

// ---- pacing -----------------------------------------------------------------------------------

static void test_a_good_exchange_is_followed_after_the_ok_gap(void) {
  struct tcp_pcb *pcb = start_and_accept();
  answer_and_close(pcb);
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  assert_next_request_after(OK_GAP_MS);
  struct tcp_pcb *second = fake_tcp_last_pcb();
  fake_tcp_accept(second);
  answer_and_close(second);
}

static void test_a_failed_exchange_is_followed_after_the_fail_gap(void) {
  wanted_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_refuse(pcb, ERR_RST);
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kRefused),
                          static_cast<unsigned>(s_done_result));
  assert_next_request_after(FAIL_GAP_MS);
  struct tcp_pcb *second = fake_tcp_last_pcb();
  fake_tcp_accept(second);
  answer_and_close(second);
}

// One rule for every client: an answer that is not 2xx is a failed exchange (fail gap), never a good
// one, and the client's on_done hears it as kHttpError. The body of the error page is not delivered.
static void test_an_answer_that_is_not_2xx_is_a_failed_exchange_followed_after_the_fail_gap(void) {
  struct tcp_pcb *pcb = start_and_accept();
  static const char kAnswer[] = "HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\n\r\nno";
  fake_tcp_deliver(pcb, kAnswer, sizeof(kAnswer) - 1, 0);
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kHttpError),
                          static_cast<unsigned>(s_done_result));
  TEST_ASSERT_EQUAL_INT(0, s_data_bytes);
  assert_next_request_after(FAIL_GAP_MS);
  struct tcp_pcb *second = fake_tcp_last_pcb();
  fake_tcp_accept(second);
  answer_and_close(second);
}

static void test_a_service_that_closes_without_answering_is_a_failed_exchange(void) {
  struct tcp_pcb *pcb = start_and_accept();
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kTruncated),
                          static_cast<unsigned>(s_done_result));
  assert_next_request_after(FAIL_GAP_MS);
  struct tcp_pcb *second = fake_tcp_last_pcb();
  fake_tcp_accept(second);
  answer_and_close(second);
}

static void test_an_exchange_with_no_answer_is_dropped_at_the_timeout_then_fails(void) {
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_EQUAL_INT(0, s_done_count);
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kTimeout),
                          static_cast<unsigned>(s_done_result));
  assert_next_request_after(FAIL_GAP_MS);
  struct tcp_pcb *second = fake_tcp_last_pcb();
  fake_tcp_accept(second);
  answer_and_close(second);
}

static void test_extra_header_lines_go_between_host_and_connection(void) {
  s_with_headers.init();
  s_with_headers.want();
  s_with_headers.poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  char request[160];
  http_take_request(pcb, request, sizeof request);
  TEST_ASSERT_EQUAL_STRING(
      "GET /x HTTP/1.1\r\nHost: 10.0.0.2:8080\r\nUser-Agent: t\r\nAccept: */*\r\n"
      "Connection: close\r\n\r\n",
      request);
  s_connected = false;  // the link drop aborts the exchange
  s_with_headers.poll();
  s_connected = true;
}

static void test_a_transport_failure_is_logged_once_with_the_port_and_still_reaches_the_client(
    void) {
  wanted_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_refuse(pcb, ERR_RST);
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kRefused),
                          static_cast<unsigned>(s_done_result));
  const char *line = strstr(s_trace, "port 8080: tcp_err");
  TEST_ASSERT_NOT_NULL(line);
  TEST_ASSERT_NULL(strstr(line + 1, "port 8080: tcp_err"));
}

// Only a transport failure is logged by the poller: every other result is the client's to judge.
static void test_only_a_transport_failure_is_logged_with_the_port(void) {
  static const struct {
    HttpGetResult result;
    bool logged;
  } kCases[] = {
      {HttpGetResult::kPeerClosed, false}, {HttpGetResult::kHttpError, false},
      {HttpGetResult::kTruncated, false},  {HttpGetResult::kStopped, false},
      {HttpGetResult::kTimeout, false},    {HttpGetResult::kRefused, true},
      {HttpGetResult::kTcpError, true},    {HttpGetResult::kConnectFailed, false},
      {HttpGetResult::kSendFailed, false}, {HttpGetResult::kRecvError, true},
  };
  for (const auto &c : kCases) {
    s_trace[0] = '\0';
    http_poller_log_transport_failure(c.result, 4802, -5);
    if (c.logged) {
      const char *line = strstr(s_trace, "[HttpPoller] port 4802: tcp_err -5");
      TEST_ASSERT_NOT_NULL(line);
      TEST_ASSERT_NULL(strstr(line + 1, "[HttpPoller]"));  // exactly once
    } else {
      TEST_ASSERT_EQUAL_STRING("", s_trace);
    }
  }
}

// A request that does not fit HttpGet's buffer is built as 0 bytes and ends as kSendFailed.
static void test_a_request_that_does_not_fit_ends_as_a_send_failure(void) {
  HttpPoller poller(&kLongPath);
  poller.init();
  poller.want();
  poller.poll();
  fake_tcp_accept(fake_tcp_last_pcb());
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kSendFailed),
                          static_cast<unsigned>(s_done_result));
  poller.init();
}

static void test_a_refused_prepare_starts_nothing_and_asks_again_after_the_fail_gap(void) {
  s_prepare_ok = false;
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(1, s_prepare_calls);
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  advance_wanted(FAIL_GAP_MS - 1);
  TEST_ASSERT_EQUAL_INT(1, s_prepare_calls);  // not asked again early
  s_prepare_ok = true;
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(2, s_prepare_calls);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  answer_and_close(pcb);
}

static void test_no_free_pcb_retries_after_the_fail_gap_without_crashing(void) {
  fake_lwip_set_pcb_pool(0);
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  TEST_ASSERT_NOT_NULL_MESSAGE(strstr(s_trace, "port 8080: request not started"),
                               "a request that could not start left no trace line");
  // The client hears of it as a failed connect, like one that failed later.
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kConnectFailed),
                          static_cast<unsigned>(s_done_result));
  fake_lwip_set_pcb_pool(8);
  advance_wanted(FAIL_GAP_MS - 1);
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  answer_and_close(pcb);
}

static void test_a_failing_tcp_connect_aborts_the_pcb_and_retries_after_the_fail_gap(void) {
  fake_tcp_set_connect_result(ERR_RTE);
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_TRUE(fake_tcp_closed(fake_tcp_last_pcb()));
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kConnectFailed),
                          static_cast<unsigned>(s_done_result));
  fake_tcp_set_connect_result(ERR_OK);
  advance_wanted(FAIL_GAP_MS - 1);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  answer_and_close(pcb);
}

// ---- the NT4 link ----------------------------------------------------------------------------------

static void test_the_link_dropping_aborts_a_running_exchange_and_clears_the_pacing(void) {
  struct tcp_pcb *pcb = start_and_accept();
  drop_the_link();
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_done_count);  // an abort is not an exchange result

  // A pacing deadline that was running is not carried across the loss: the next request is due as
  // soon as the link is back, however the lost exchange was paced.
  s_connected = true;
  fake_clock_advance_ms(10);
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  struct tcp_pcb *second = fake_tcp_last_pcb();
  fake_tcp_accept(second);
  answer_and_close(second);
}

static void test_the_pacing_after_a_finished_exchange_does_not_survive_a_link_loss(void) {
  struct tcp_pcb *pcb = start_and_accept();
  answer_and_close(pcb);  // next request due in OK_GAP_MS
  drop_the_link();
  s_connected = true;
  fake_clock_advance_ms(10);  // far short of the gap
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
  struct tcp_pcb *second = fake_tcp_last_pcb();
  fake_tcp_accept(second);
  answer_and_close(second);
}

// ---- the clock -------------------------------------------------------------------------------------

static void test_the_pacing_survives_the_uint32_clock_wrap(void) {
  http_put_clock_before_wrap(500);
  struct tcp_pcb *pcb = start_and_accept();
  answer_and_close(pcb);  // next request due at +1000 ms, 500 ms after the clock wraps
  assert_next_request_after(OK_GAP_MS);
  pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  answer_and_close(pcb);
}

static void test_the_timeout_survives_the_uint32_clock_wrap(void) {
  http_put_clock_before_wrap(1000);
  wanted_poll();  // starts a request that nobody answers, 1 s before the wrap
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  advance_wanted(TIMEOUT_MS - 1);
  TEST_ASSERT_EQUAL_INT(0, s_done_count);
  advance_wanted(1);
  TEST_ASSERT_EQUAL_INT(1, s_done_count);
  TEST_ASSERT_EQUAL_UINT8(static_cast<unsigned>(HttpGetResult::kTimeout),
                          static_cast<unsigned>(s_done_result));
}

static void test_a_request_still_starts_after_25_days_of_uptime(void) {
  fake_clock_advance_ms(25u * 24u * 3600u * 1000u);
  wanted_poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  fake_tcp_accept(pcb);
  answer_and_close(pcb);
}

static void test_nothing_starts_after_25_idle_days_with_nobody_asking(void) {
  struct tcp_pcb *pcb = start_and_accept();
  answer_and_close(pcb);
  const int attempts = fake_tcp_connect_attempts();
  // Nobody asks again; polling goes on every pass for 25 days, as the main loop does.
  const uint32_t step = 60u * 1000u;
  for (uint32_t t = 0; t < 25u * 24u * 3600u * 1000u; t += step) {
    fake_clock_advance_ms(step);
    poll();
  }
  TEST_ASSERT_EQUAL_INT(attempts, fake_tcp_connect_attempts());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_sent_until_a_reader_asks_and_the_nt4_link_is_up);
  RUN_TEST(test_the_request_goes_to_the_clients_host_and_port);
  RUN_TEST(test_the_polling_stops_when_nothing_has_asked_for_the_wanted_time);
  RUN_TEST(test_a_client_that_is_always_wanted_polls_without_any_ask);
  RUN_TEST(test_no_new_request_while_the_robot_contact_lock_is_on_but_a_running_one_finishes);
  RUN_TEST(test_a_good_exchange_is_followed_after_the_ok_gap);
  RUN_TEST(test_a_failed_exchange_is_followed_after_the_fail_gap);
  RUN_TEST(test_an_answer_that_is_not_2xx_is_a_failed_exchange_followed_after_the_fail_gap);
  RUN_TEST(test_a_service_that_closes_without_answering_is_a_failed_exchange);
  RUN_TEST(test_an_exchange_with_no_answer_is_dropped_at_the_timeout_then_fails);
  RUN_TEST(test_a_refused_prepare_starts_nothing_and_asks_again_after_the_fail_gap);
  RUN_TEST(test_no_free_pcb_retries_after_the_fail_gap_without_crashing);
  RUN_TEST(test_a_failing_tcp_connect_aborts_the_pcb_and_retries_after_the_fail_gap);
  RUN_TEST(test_the_link_dropping_aborts_a_running_exchange_and_clears_the_pacing);
  RUN_TEST(test_extra_header_lines_go_between_host_and_connection);
  RUN_TEST(test_a_transport_failure_is_logged_once_with_the_port_and_still_reaches_the_client);
  RUN_TEST(test_only_a_transport_failure_is_logged_with_the_port);
  RUN_TEST(test_a_request_that_does_not_fit_ends_as_a_send_failure);
  RUN_TEST(test_the_pacing_after_a_finished_exchange_does_not_survive_a_link_loss);
  RUN_TEST(test_the_pacing_survives_the_uint32_clock_wrap);
  RUN_TEST(test_the_timeout_survives_the_uint32_clock_wrap);
  RUN_TEST(test_a_request_still_starts_after_25_days_of_uptime);
  RUN_TEST(test_nothing_starts_after_25_idle_days_with_nobody_asking);
  return UNITY_END();
}
