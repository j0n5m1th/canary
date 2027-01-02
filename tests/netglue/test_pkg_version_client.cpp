// src/pkg_version/pkg_version_client.cpp, the real file, through the fake lwIP: the 15 s poll of
// the page builder package's /version.json and the alert it drives.
//
// A case that exposes a firmware bug is written against the correct behavior and is ignored until
// the flag below is 1.

#include <cstdio>
#include <cstring>

#include "fake_clock.h"
#include "robot_contact/robot_contact.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "firmware_version.h"
#include "http_client_fixture.h"
#include "lwip/tcp.h"
#include "pkg_version/pkg_version.h"
#include "pkg_version/pkg_version_client.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "unity.h"

#define SERVER_IP_TEXT "10.0.0.2"
#define POLL_MS 15000u
#define TIMEOUT_MS 3000u
#define FIRMWARE_VERSION_TEXT "0.4.1"
#define BODY_MAX 512  // kBodyMax in the client

static bool s_connected;

// What the client told the hub client: every set_package_alert() call.
static int s_alert_calls;
static bool s_alert_active;
static int s_alert_level;
static char s_alert_text[PKG_ALERT_TEXT_MAX];

extern "C" {
bool nt4_is_connected(void) {
  return s_connected;
}
const char *nt4_server_ip(void) {
  return SERVER_IP_TEXT;
}
const char *firmware_version(void) {
  return FIRMWARE_VERSION_TEXT;
}
}

// C++ linkage, as declared in systemcore_diag_client.h.
void systemcore_diag_set_package_alert(bool active, int level, const char *text) {
  ++s_alert_calls;
  s_alert_active = active;
  s_alert_level = level;
  snprintf(s_alert_text, sizeof s_alert_text, "%s", text != nullptr ? text : "");
}

static const char kRequest[] =
    "GET /version.json HTTP/1.1\r\nHost: " SERVER_IP_TEXT ":5804\r\nConnection: close\r\n\r\n";

static char s_response[BODY_MAX * 8];
static size_t s_response_len;
static char s_request[256];

static void poll(void) {
  pkg_version_client_poll();
}

static void restart_clean(void) {
  s_connected = false;
  poll();
  fake_lwip_reset();
  fake_tusb_reset();
  robot_contact::detail::g_locked = false;
  s_connected = true;
  pkg_version_client_init();
  s_alert_calls = 0;
  s_alert_active = false;
  s_alert_level = -1;
  s_alert_text[0] = '\0';
}

static void make_response(const char *status_line, const char *body) {
  s_response_len = http_response(s_response, sizeof s_response, status_line, body);
}

void setUp(void) {
  fake_lwip_set_fail_hook(http_fail_hook);
  restart_clean();
  make_response("HTTP/1.1 200 OK", "{\"package\": \"canary\", \"version\": \"0.4.1\"}");
}

void tearDown(void) {
  s_connected = false;
  poll();
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

// The next poll connects (the check is due at boot).
static struct tcp_pcb *start_request(void) {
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

static void advance(uint32_t total_ms) {
  http_advance_polling(poll, total_ms, 100);
}

// Nothing for delay_ms - 1 ms, then exactly one new request.
static void assert_next_request_after(uint32_t delay_ms) {
  const int attempts = fake_tcp_connect_attempts();
  advance(delay_ms - 1);
  TEST_ASSERT_EQUAL_INT_MESSAGE(attempts, fake_tcp_connect_attempts(), "requested too early");
  advance(1);
  TEST_ASSERT_EQUAL_INT_MESSAGE(attempts + 1, fake_tcp_connect_attempts(),
                                "did not request on time");
}

static void assert_all_consumed(struct tcp_pcb *pcb) {
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
}

// The package answered with its version, delivered and closed.
static void answer_with(struct tcp_pcb *pcb) {
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  fake_tcp_peer_close(pcb);
}

// ---- starting a request -----------------------------------------------------------------------

static void test_nothing_is_sent_until_the_nt4_link_is_up_then_the_check_is_immediate(void) {
  s_connected = false;
  http_advance_polling(poll, 20000, 1000);
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  s_connected = true;
  poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_the_request_goes_to_port_5804_with_the_documented_text(void) {
  struct tcp_pcb *pcb = start_request();
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(PKG_VERSION_PORT, port);
  ip4_addr_t expected;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(SERVER_IP_TEXT, &expected));
  TEST_ASSERT_EQUAL_UINT32(expected.addr, addr->addr);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_output_calls(pcb));
  http_take_request(pcb, s_request, sizeof s_request);
  TEST_ASSERT_EQUAL_STRING(kRequest, s_request);
}

// ---- the verdicts -----------------------------------------------------------------------------

static void test_a_matching_version_clears_the_alert_once_the_service_closes(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  assert_all_consumed(pcb);
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);  // the response is complete only at the close
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(1, s_alert_calls);
  TEST_ASSERT_FALSE(s_alert_active);
}

static void test_a_different_minor_version_raises_a_low_alert_and_a_major_one_a_medium_alert(void) {
  make_response("HTTP/1.1 200 OK", "{\"version\": \"0.5.0\"}");
  answer_with(connect_and_accept());
  TEST_ASSERT_EQUAL_INT(1, s_alert_calls);
  TEST_ASSERT_TRUE(s_alert_active);
  TEST_ASSERT_EQUAL_INT(PKG_ALERT_LEVEL_LOW, s_alert_level);
  TEST_ASSERT_TRUE(strstr(s_alert_text, "0.5.0") != nullptr);

  restart_clean();
  make_response("HTTP/1.1 200 OK", "{\"version\": \"1.0.0\"}");
  answer_with(connect_and_accept());
  TEST_ASSERT_TRUE(s_alert_active);
  TEST_ASSERT_EQUAL_INT(PKG_ALERT_LEVEL_MEDIUM, s_alert_level);
}

static void test_the_answer_is_read_when_split_at_every_byte_boundary(void) {
  make_response("HTTP/1.1 200 OK", "{\"version\": \"0.5.0\"}");
  for (size_t segment = 1; segment <= s_response_len; ++segment) {
    restart_clean();
    struct tcp_pcb *pcb = connect_and_accept();
    TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, segment));
    fake_tcp_peer_close(pcb);
    char msg[64];
    (void)snprintf(msg, sizeof msg, "segment size %u", (unsigned)segment);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, s_alert_calls, msg);
    TEST_ASSERT_TRUE_MESSAGE(s_alert_active, msg);
    assert_all_consumed(pcb);
  }
}

static void test_the_answer_is_read_when_each_segment_is_a_chain_of_small_nodes(void) {
  make_response("HTTP/1.1 200 OK", "{\"version\": \"0.5.0\"}");
  static const size_t kNodes[] = {1, 13, 256};
  for (size_t i = 0; i < sizeof kNodes / sizeof kNodes[0]; ++i) {
    restart_clean();
    struct tcp_pcb *pcb = connect_and_accept();
    TEST_ASSERT_EQUAL_INT8(ERR_OK,
                           fake_tcp_deliver_chain(pcb, s_response, s_response_len, 0, kNodes[i]));
    fake_tcp_peer_close(pcb);
    TEST_ASSERT_TRUE(s_alert_active);
    assert_all_consumed(pcb);
  }
}

static void test_body_bytes_in_the_same_segment_as_the_headers_are_read(void) {
  make_response("HTTP/1.1 200 OK", "{\"version\": \"0.5.0\"}");
  const char *body_start = strstr(s_response, "\r\n\r\n") + 4;
  const size_t headers_len = (size_t)(body_start - s_response);
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, headers_len + 5, 0));
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response + headers_len + 5,
                                                  s_response_len - headers_len - 5, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(s_alert_active);
  assert_all_consumed(pcb);
}

static void test_a_close_that_has_to_abort_returns_err_abrt(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 0));
  fake_tcp_fail_next_close(ERR_MEM, 1);
  fake_tcp_peer_close(pcb);  // the fake fails the test unless the callback returned ERR_ABRT
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(1, s_alert_calls);
}

// BEHAVIOR: PKGVER-002
static void test_a_complete_answer_that_is_not_the_package_clears_the_alert(void) {
  make_response("HTTP/1.1 404 Not Found", "<html>not here</html>");
  struct tcp_pcb *pcb = connect_and_accept();
  answer_with(pcb);
  TEST_ASSERT_EQUAL_INT(1, s_alert_calls);
  TEST_ASSERT_FALSE(s_alert_active);
  assert_all_consumed(pcb);
}

// Bytes that are not an HTTP answer (kHttpError with status 0) do not say "something else answers":
// the alert stays as it was, as it did when the whole raw response was classified.
static void test_bytes_that_are_not_http_change_nothing(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  static const char kJunk[] = "SSH-2.0-OpenSSH_9.2\r\n";
  (void)fake_tcp_deliver(pcb, kJunk, sizeof(kJunk) - 1, 0);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  assert_next_request_after(POLL_MS);
}

// A chunked answer cannot be told whole (its framing reaches the body and can split JSON keys): even
// one that reads as "not the package" changes nothing.
static void test_a_chunked_answer_changes_nothing(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  static const char kResponse[] =
      "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n10\r\n{\"hello\": 1}\r\n0\r\n\r\n";
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, kResponse, sizeof(kResponse) - 1, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  assert_all_consumed(pcb);
}

static void test_the_version_is_found_in_an_answer_that_is_longer_than_the_buffer(void) {
  char body[3000];
  const int n = snprintf(body, sizeof body, "{\"version\": \"0.5.0\", \"pad\": \"");
  memset(body + n, 'x', 2000);
  memcpy(body + n + 2000, "\"}", 3);
  make_response("HTTP/1.1 200 OK", body);
  TEST_ASSERT_TRUE(s_response_len > BODY_MAX);
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 1460));
  assert_all_consumed(pcb);  // what did not fit was still acknowledged
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(s_alert_active);
}

// BEHAVIOR: PKGVER-002
static void test_a_not_the_package_answer_that_fills_the_buffer_changes_nothing(void) {
  char body[3000];
  memset(body, 'x', 2500);
  body[2500] = '\0';
  make_response("HTTP/1.1 200 OK", body);
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len, 1460));
  assert_all_consumed(pcb);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_alert_calls, "a cut-short answer must not clear the alert");
}

// BEHAVIOR: PKGVER-002
// HttpGet reports a body shorter than its Content-Length as truncated, whatever the body holds so far.
static void test_a_body_shorter_than_its_content_length_changes_nothing(void) {
  make_response("HTTP/1.1 200 OK", "{\"package\": \"x\"}");
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len - 3, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  assert_all_consumed(pcb);
}

// BEHAVIOR: PKGVER-002
static void test_the_service_closing_before_the_answer_is_complete_changes_nothing(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, 20, 0));
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  assert_all_consumed(pcb);
  assert_next_request_after(POLL_MS);
}

static void test_the_service_closing_without_a_byte_changes_nothing(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  assert_next_request_after(POLL_MS);
}

// BEHAVIOR: PAGE-057
static void test_the_package_counts_as_installed_only_once_it_has_answered(void) {
  TEST_ASSERT_FALSE(pkg_version_client_package_installed());  // nothing heard yet
  answer_with(connect_and_accept());
  TEST_ASSERT_TRUE(pkg_version_client_package_installed());

  advance(POLL_MS);  // a check that times out says nothing
  advance(TIMEOUT_MS);
  TEST_ASSERT_TRUE(pkg_version_client_package_installed());

  s_connected = false;  // nor does a dropped link (a robot code restart)
  poll();
  TEST_ASSERT_TRUE(pkg_version_client_package_installed());

  s_connected = true;
  poll();
  fake_tcp_refuse(fake_tcp_last_pcb(), ERR_RST);  // the package was removed
  TEST_ASSERT_FALSE(pkg_version_client_package_installed());
}

// ---- errors and timeouts ----------------------------------------------------------------------

static void test_a_refused_connection_means_no_package_and_clears_the_alert(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_refuse(pcb, ERR_RST);  // the err callback; lwIP has already freed the pcb
  TEST_ASSERT_EQUAL_INT(1, s_alert_calls);
  TEST_ASSERT_FALSE(s_alert_active);
  assert_next_request_after(POLL_MS);
}

static void test_other_connect_errors_change_nothing(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_refuse(pcb, ERR_ABRT);
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  assert_next_request_after(POLL_MS);

  pcb = fake_tcp_last_pcb();
  fake_tcp_refuse(pcb, ERR_TIMEOUT);
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
}

static void test_a_reset_in_the_middle_of_the_answer_changes_nothing(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, s_response, s_response_len / 2, 0));
  fake_tcp_peer_reset(pcb);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_alert_calls, "a reset after the connect is not 'refused'");
  assert_next_request_after(POLL_MS);
}

static void test_no_answer_to_the_connect_times_out_at_3_seconds_and_changes_nothing(void) {
  struct tcp_pcb *pcb = start_request();
  advance(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_next_request_after(POLL_MS);
}

static void test_no_answer_to_the_request_times_out_at_3_seconds_and_changes_nothing(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_deliver(pcb, s_response, 40, 0);  // some bytes, then silence
  advance(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  assert_all_consumed(pcb);
  assert_next_request_after(POLL_MS);
}

static void test_a_timeout_whose_close_fails_aborts_the_pcb(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_tcp_fail_next_close(ERR_MEM, 1);
  advance(TIMEOUT_MS);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

static void test_the_nt4_link_dropping_mid_request_closes_the_pcb_and_the_next_link_asks_at_once(
    void) {
  struct tcp_pcb *pcb = connect_and_accept();
  s_connected = false;
  poll();
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  s_connected = true;
  poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

static void test_no_free_pcb_retries_in_15_seconds_without_crashing(void) {
  fake_lwip_set_pcb_pool(0);
  poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  fake_lwip_set_pcb_pool(10);
  assert_next_request_after(POLL_MS);
}

static void test_a_failing_tcp_connect_aborts_the_pcb_and_retries(void) {
  fake_tcp_set_connect_result(ERR_RTE);
  poll();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  TEST_ASSERT_TRUE(fake_tcp_closed(fake_tcp_last_pcb()));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_tcp_set_connect_result(ERR_OK);
  assert_next_request_after(POLL_MS);
}

static void test_a_request_that_cannot_be_written_closes_and_changes_nothing(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  assert_next_request_after(POLL_MS);
}

static void test_a_tcp_output_error_after_a_good_write_does_not_abandon_the_request(void) {
  struct tcp_pcb *pcb = start_request();
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_FALSE_MESSAGE(fake_tcp_closed(pcb), "the queued request was abandoned");
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));
  answer_with(pcb);
  TEST_ASSERT_EQUAL_INT(1, s_alert_calls);
}

// ---- the schedule and the clock ---------------------------------------------------------------

static void test_the_next_check_is_15_seconds_after_the_answer_not_after_the_start(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  fake_clock_advance_ms(2000);  // a slow answer
  answer_with(pcb);
  assert_next_request_after(POLL_MS);
}

// The deadlines are uint32 milliseconds compared by signed difference. These cases move the clock
// so the next check, the request's timeout and the 15 s refresh each straddle the 2^32 ms wrap.
static void test_the_schedule_and_the_timeout_survive_the_uint32_clock_wrap(void) {
  struct tcp_pcb *pcb = start_request();
  http_put_clock_before_wrap(16000);
  fake_tcp_refuse(pcb, ERR_ABRT);  // the next check is due 1 s before the wrap
  assert_next_request_after(POLL_MS);

  pcb = fake_tcp_last_pcb();  // started 1 s before the wrap: its 3 s timeout ends 2 s after it
  fake_tcp_accept(pcb);
  advance(TIMEOUT_MS - 1);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_next_request_after(POLL_MS);

  restart_clean();  // an answer 5 s before the wrap: the next check is 10 s after it
  pcb = start_request();
  http_put_clock_before_wrap(5000);
  fake_tcp_accept(pcb);
  answer_with(pcb);
  assert_next_request_after(POLL_MS);
}

// poll() compares "now - next_at" as a signed difference and init() (and an NT4 drop) set next_at
// to 0: after 2^31 ms (24.8 days) of uptime that reads as "due in the future" and nothing starts
// until the 32-bit clock wraps, 24.8 days later.
static void test_a_check_still_starts_after_25_days_of_uptime(void) {
  fake_clock_set_us((uint64_t)25 * 24 * 3600 * 1000 * 1000);
  s_connected = false;  // an NT4 reconnect, which sets the deadline to 0
  poll();
  s_connected = true;
  poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, fake_tcp_connect_attempts(), "no check after 25 days");
}

// ---- the Robot-contact lock -------------------------------------------------------------------------

// While the Robot-contact lock is held (the robot is enabled or cannot be told apart from enabled), the
// board sends the Systemcore nothing beyond protocol obligations: no new request starts, one already
// running is let finish, and the check stays due so it fires the moment the lock lifts.

static void test_nothing_is_sent_while_the_robot_is_enabled_and_the_check_fires_at_once_after(
    void) {
  robot_contact::detail::g_locked = true;
  advance(POLL_MS + 5000);  // the boot deadline passes while the lock is held
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  robot_contact::detail::g_locked = false;
  poll();  // the pending check is still due: no waiting another 15 s
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_a_request_started_before_the_lock_finishes_and_the_next_is_due_at_once_after(
    void) {
  struct tcp_pcb *pcb = connect_and_accept();
  robot_contact::detail::g_locked = true;
  advance(TIMEOUT_MS - 1);  // the running exchange is still polled while the lock is held...
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  answer_with(pcb);  // ...and it completes: the hold-off is about starting, not about finishing
  TEST_ASSERT_EQUAL_INT(1, s_alert_calls);
  advance(POLL_MS + 1000);  // the next deadline passes while the lock is still held
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  robot_contact::detail::g_locked = false;
  poll();
  TEST_ASSERT_EQUAL_INT(2, fake_tcp_connect_attempts());
}

static void test_a_request_started_before_the_lock_still_times_out_while_locked(void) {
  struct tcp_pcb *pcb = start_request();
  robot_contact::detail::g_locked = true;
  advance(TIMEOUT_MS - 1);  // the timeout runs on the polling, which the hold-off must not stop
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance(1);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, s_alert_calls);
  robot_contact::detail::g_locked = false;
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_nothing_is_sent_until_the_nt4_link_is_up_then_the_check_is_immediate);
  RUN_TEST(test_the_request_goes_to_port_5804_with_the_documented_text);
  RUN_TEST(test_a_matching_version_clears_the_alert_once_the_service_closes);
  RUN_TEST(test_a_different_minor_version_raises_a_low_alert_and_a_major_one_a_medium_alert);
  RUN_TEST(test_the_answer_is_read_when_split_at_every_byte_boundary);
  RUN_TEST(test_the_answer_is_read_when_each_segment_is_a_chain_of_small_nodes);
  RUN_TEST(test_body_bytes_in_the_same_segment_as_the_headers_are_read);
  RUN_TEST(test_a_close_that_has_to_abort_returns_err_abrt);
  RUN_TEST(test_a_complete_answer_that_is_not_the_package_clears_the_alert);
  RUN_TEST(test_bytes_that_are_not_http_change_nothing);
  RUN_TEST(test_a_chunked_answer_changes_nothing);
  RUN_TEST(test_the_version_is_found_in_an_answer_that_is_longer_than_the_buffer);
  RUN_TEST(test_a_not_the_package_answer_that_fills_the_buffer_changes_nothing);
  RUN_TEST(test_a_body_shorter_than_its_content_length_changes_nothing);
  RUN_TEST(test_the_service_closing_before_the_answer_is_complete_changes_nothing);
  RUN_TEST(test_the_service_closing_without_a_byte_changes_nothing);
  RUN_TEST(test_the_package_counts_as_installed_only_once_it_has_answered);
  RUN_TEST(test_a_refused_connection_means_no_package_and_clears_the_alert);
  RUN_TEST(test_other_connect_errors_change_nothing);
  RUN_TEST(test_a_reset_in_the_middle_of_the_answer_changes_nothing);
  RUN_TEST(test_no_answer_to_the_connect_times_out_at_3_seconds_and_changes_nothing);
  RUN_TEST(test_no_answer_to_the_request_times_out_at_3_seconds_and_changes_nothing);
  RUN_TEST(test_a_timeout_whose_close_fails_aborts_the_pcb);
  RUN_TEST(test_the_nt4_link_dropping_mid_request_closes_the_pcb_and_the_next_link_asks_at_once);
  RUN_TEST(test_no_free_pcb_retries_in_15_seconds_without_crashing);
  RUN_TEST(test_a_failing_tcp_connect_aborts_the_pcb_and_retries);
  RUN_TEST(test_a_request_that_cannot_be_written_closes_and_changes_nothing);
  RUN_TEST(test_a_tcp_output_error_after_a_good_write_does_not_abandon_the_request);
  RUN_TEST(test_the_next_check_is_15_seconds_after_the_answer_not_after_the_start);
  RUN_TEST(test_the_schedule_and_the_timeout_survive_the_uint32_clock_wrap);
  RUN_TEST(test_a_check_still_starts_after_25_days_of_uptime);
  RUN_TEST(test_nothing_is_sent_while_the_robot_is_enabled_and_the_check_fires_at_once_after);
  RUN_TEST(test_a_request_started_before_the_lock_finishes_and_the_next_is_due_at_once_after);
  RUN_TEST(test_a_request_started_before_the_lock_still_times_out_while_locked);
  return UNITY_END();
}
