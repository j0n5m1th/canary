// src/systemcore_diag/systemcore_diag_client.cpp, the real file, through the fake lwIP: the Systemcore
// hub client (a second NT4-over-WebSocket client on port 6810), together with the alerts subscription (systemcore_diag_alerts.cpp), the package-alert publisher
// (systemcore_diag_pkg_alert.cpp) and the cold diagnostics logger (systemcore_diag_logging.cpp) its poll
// drives. The UDP phone-home half is in test_hub_phonehome.cpp (it needs a
// virgin start).
//
// Cases that can only pass once a plan 1 fix has landed are written against the fixed behavior and
// register themselves as ignored until the matching flag below is 1.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "alerts/alerts_table.h"
#include "robot_contact/robot_contact.h"
#include "debug_log.h"
#include "fake_clock.h"
#include "fake_lwip.h"
#include "fake_tusb.h"
#include "lwip/tcp.h"
#include "nt4/nt4_handshake.h"
#include "ws_session/ws_frame.h"
#include "ws_session/ws_session.h"
#include "nt4_peer_script.h"
#include "pkg_version/pkg_version.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "systemcore_diag/hub_link.h"
#include "systemcore_diag/systemcore_diag_alerts.h"
#include "systemcore_diag/systemcore_diag_pkg_alert.h"
#include "systemcore_diag/systemcore_diag_protocol.h"
#include "systemcore_diag/hub_demand.h"
#include "systemcore_diag/systemcore_diag_schedule.h"
#include "nt4_link_stub.h"
#include "unity.h"

// B6, hub half: hub_send() already ignores a tcp_output() error after a good tcp_write(), so this
// holds today and needs no flag (see test_output_err_mem_does_not_duplicate_a_subscribe).

#define HUB_PORT_NUMBER 6810
#define SERVER_IP_TEXT "10.0.0.2"

// ---- what the client links against ------------------------------------------------------------

static bool s_nt4_connected;

extern "C" {
bool nt4_is_connected(void) {
  nt4_stub_observe(s_nt4_connected);
  return s_nt4_connected;
}
uint32_t nt4_session_id(void) {
  return nt4_stub_session(s_nt4_connected);
}
// The robot counts as enabled except in the package-alert gate cases, so the phone-home query,
// whose UDP pcb is created once and never removed, stays out of every other case's fake world.
const char *nt4_server_ip(void) {
  return SERVER_IP_TEXT;
}
}

// ---- fixture ----------------------------------------------------------------------------------

static uint8_t
    s_wire[65536];  // what the client wrote since wire_reset(), after the upgrade request
static size_t s_wire_len;
static uint8_t s_request[1024];  // the upgrade request
static size_t s_request_len;
static peer_client_frame_t s_frames[512];
static int s_frame_count;

static char s_log[2048];  // what the client logged to the primary debug-log sink since setUp
static size_t s_log_len;

static void capture_log(const char *line) {
  const size_t n = strlen(line);
  if (s_log_len + n < sizeof s_log) {
    memcpy(s_log + s_log_len, line, n + 1);
    s_log_len += n;
  }
}

static void fail_hook(const char *msg) {
  TEST_FAIL_MESSAGE(msg);
}

static void wire_reset() {
  s_wire_len = 0;
  s_frame_count = 0;
}

static void drain_wire() {
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  if (pcb == nullptr || fake_tcp_closed(pcb)) {
    return;
  }
  s_wire_len += fake_tcp_take_written(pcb, s_wire + s_wire_len, sizeof s_wire - s_wire_len);
}

static void parse_wire() {
  drain_wire();
  s_frame_count = peer_parse_client_frames(s_wire, s_wire_len, s_frames, 512);
  TEST_ASSERT_TRUE_MESSAGE(s_frame_count >= 0,
                           "the client wrote something that is not whole frames");
}

static int count_text_frames_with(const char *needle) {
  int n = 0;
  for (int i = 0; i < s_frame_count; ++i) {
    if (s_frames[i].opcode == 0x1 && peer_contains(s_frames[i].payload, s_frames[i].len, needle)) {
      ++n;
    }
  }
  return n;
}

static int count_frames_with_opcode(uint8_t opcode) {
  int n = 0;
  for (int i = 0; i < s_frame_count; ++i) {
    n += s_frames[i].opcode == opcode;
  }
  return n;
}

static void assert_status(const char *expected) {
  TEST_ASSERT_EQUAL_STRING(expected, systemcore_diag_alerts_status());
}

// Moves the clock and polls the client in steps no longer than step_ms.
static void advance_polling(uint32_t total_ms, uint32_t step_ms) {
  while (total_ms > 0) {
    const uint32_t step = total_ms < step_ms ? total_ms : step_ms;
    fake_clock_advance_ms(step);
    systemcore_diag_client_poll();
    drain_wire();
    total_ms -= step;
  }
}

// Drops the NT4 link so the hub client closes its pcb and goes idle, then starts the fake world
// over with the link up again. The client's statics carry on from the idle state.
static void restart_clean() {
  s_nt4_connected = false;
  systemcore_diag_client_poll();
  assert_status("Idle");
  fake_lwip_reset();
  fake_tusb_reset();
  wire_reset();
  s_request_len = 0;
  s_nt4_connected = true;
}

void setUp(void) {
  robot_contact::detail::g_locked = true;
  fake_lwip_set_fail_hook(fail_hook);
  debug_log_set_sink(capture_log);
  s_log_len = 0;
  s_log[0] = '\0';
  restart_clean();
  systemcore_diag_client_init();
  s_log_len = 0;
  s_log[0] = '\0';
}

void tearDown(void) {
  robot_contact::detail::g_locked =
      true;  // a case may have lifted the gate: keep the phone-home query quiet
  s_nt4_connected = false;
  systemcore_diag_client_poll();
  debug_log_set_sink(nullptr);
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(nullptr);
}

// The first poll with the NT4 link up creates the pcb and connects.
static struct tcp_pcb *begin_connect() {
  systemcore_diag_client_poll();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  TEST_ASSERT_NOT_NULL(pcb);
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  assert_status("Connecting");
  return pcb;
}

// ... accepted: the client has written its upgrade request (kept in s_request, off the wire).
static struct tcp_pcb *connect_and_accept() {
  struct tcp_pcb *pcb = begin_connect();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  s_request_len = fake_tcp_take_written(pcb, s_request, sizeof s_request - 1);
  s_request[s_request_len] = '\0';
  TEST_ASSERT_TRUE(s_request_len > 0);
  return pcb;
}

// ... and answered: the link is open and the core subscribes are in the fake's send buffer.
static struct tcp_pcb *open_hub() {
  struct tcp_pcb *pcb = connect_and_accept();
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  TEST_ASSERT_TRUE(len > 0);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
  return pcb;
}

static void assert_all_consumed(struct tcp_pcb *pcb) {
  TEST_ASSERT_EQUAL_UINT(0, fake_tcp_unacked_delivered(pcb));
}

// ---- connecting and the upgrade ---------------------------------------------------------------

// BEHAVIOR: SYSDIAG-001
static void test_connects_only_while_the_main_nt4_link_is_up(void) {
  s_nt4_connected = false;
  systemcore_diag_client_poll();
  TEST_ASSERT_EQUAL_INT(0, fake_tcp_connect_attempts());
  assert_status("Idle");

  s_nt4_connected = true;
  struct tcp_pcb *pcb = begin_connect();
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
  uint16_t port = 0;
  const ip4_addr_t *addr = fake_tcp_connect_addr(pcb, &port);
  TEST_ASSERT_NOT_NULL(addr);
  TEST_ASSERT_EQUAL_UINT16(HUB_PORT_NUMBER, port);
  ip4_addr_t expected;
  TEST_ASSERT_EQUAL_INT(1, ip4addr_aton(SERVER_IP_TEXT, &expected));
  TEST_ASSERT_EQUAL_UINT32(expected.addr, addr->addr);

  s_nt4_connected = false;  // the main link dropped: the hub link goes with it
  systemcore_diag_client_poll();
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_status("Idle");
  TEST_ASSERT_FALSE(systemcore_diag_hub_open());
  advance_polling(10000, 100);
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_handshake_opens_the_link_and_subscribes_to_the_core_topics(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  static const char kRequestStart[] =
      "GET /nt/systemcore_diag HTTP/1.1\r\nHost: " SERVER_IP_TEXT ":6810\r\n";
  TEST_ASSERT_EQUAL_INT(0,
                        strncmp((const char *)s_request, kRequestStart, sizeof kRequestStart - 1));
  assert_status("Connecting");
  TEST_ASSERT_FALSE(systemcore_diag_hub_open());
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
  assert_all_consumed(pcb);
  parse_wire();
  TEST_ASSERT_EQUAL_INT((int)SYSDIAG_CORE_TOPIC_COUNT,
                        count_text_frames_with("\"method\":\"subscribe\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"/sys/cpu\""));
}

static void test_handshake_failure_closes_and_retries(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  uint8_t response[512];
  const size_t len =
      peer_http_response(response, sizeof response, "HTTP/1.1 101 Switching Protocols",
                         "AAAAAAAAAAAAAAAAAAAAAAAAAAA=", PEER_ACCEPT_MIDDLE);
  (void)fake_tcp_deliver(pcb, response, len, 0);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_status("Retrying");
  TEST_ASSERT_FALSE(systemcore_diag_hub_open());

  restart_clean();
  systemcore_diag_client_init();
  pcb = connect_and_accept();
  const size_t not_101 = peer_http_response(response, sizeof response, "HTTP/1.1 403 Forbidden",
                                            PEER_ACCEPT_VALUE, PEER_ACCEPT_MIDDLE);
  (void)fake_tcp_deliver(pcb, response, not_101, 0);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_status("Retrying");
}

// ---- tcp_output() errors (B6, hub half) -------------------------------------------------------

static void test_output_err_mem_does_not_duplicate_a_subscribe(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  fake_tcp_fail_next_output(ERR_MEM, 3);  // the first few subscribes
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
  advance_polling(1000, 10);
  parse_wire();
  // the core topics, one request each, and the alerts prefix, each exactly once
  TEST_ASSERT_EQUAL_INT((int)SYSDIAG_CORE_TOPIC_COUNT + 1,
                        count_text_frames_with("\"method\":\"subscribe\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"/sys/cpu\""));
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
}

// The mirror case: a tcp_output() error that is not transient says the pcb itself is in trouble,
// and hub_send() surfaces it -- the subscribe
// send fails and the link closes, exactly as it does for any other failed send.
static void test_a_hard_output_error_on_a_subscribe_closes_the_link(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  fake_tcp_fail_next_output(ERR_RST, 1);  // the first core subscribe, sent in the recv callback
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  TEST_ASSERT_FALSE_MESSAGE(systemcore_diag_hub_open(),
                            "a hard tcp_output() error left the hub connection open");
  assert_status("Retrying");
}

// ---- ERR_MEM on every write (the owed-send rule, ws_session.h) --------------------------------

static void pkg_alert_polling(uint32_t total_ms);

namespace {
// What one run of the hub's traffic put on the wire, and whether the link survived it.
struct HubRun {
  unsigned writes;  // tcp_write() calls, the refused ones included
  int subscribes, unsubscribes, publishes, binaries, pings;
  bool open;
  int connect_attempts;
};
}  // namespace

// One connection's whole traffic: the upgrade, the core subscribes, the alerts prefix, a widget's
// on-demand group, the package alert's clock ping and publish (all four sends), the group let go again,
// and a keepalive ping. With fail_at != 0 the tcp_write() with that number (the upgrade request is 1,
// and is not swept here) is refused with ERR_MEM, once.
static HubRun run_hub_traffic(unsigned fail_at) {
  restart_clean();
  systemcore_diag_client_init();
  struct tcp_pcb *pcb = connect_and_accept();
  if (fail_at != 0) {
    fake_tcp_fail_write_number(fail_at, ERR_MEM);
  }
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  readout_t out;
  for (int pass = 0; pass < 120; ++pass) {  // 6 s of a page reading the IMU
    (void)systemcore_diag_provide_imu_attitude(&out);
    advance_polling(50, 50);
  }
  systemcore_diag_set_package_alert(true, PKG_ALERT_LEVEL_MEDIUM, "page builder is newer");
  robot_contact::detail::g_locked = false;  // the robot is disabled: value sends may start
  pkg_alert_polling(2000);
  robot_contact::detail::g_locked = true;
  advance_polling(40000, 50);  // the page stopped reading: the group is let go; then the keepalive

  parse_wire();
  HubRun run{};
  run.writes = fake_tcp_write_calls(pcb);
  run.subscribes = count_text_frames_with("\"method\":\"subscribe\"");
  run.unsubscribes = count_text_frames_with("\"method\":\"unsubscribe\"");
  run.publishes = count_text_frames_with("\"method\":\"publish\"");
  run.binaries = count_frames_with_opcode(0x2);
  run.pings = count_frames_with_opcode(0x9);
  run.open = systemcore_diag_hub_open();
  run.connect_attempts = fake_tcp_connect_attempts();
  systemcore_diag_set_package_alert(false, 0,
                                    nullptr);  // the alerts table is shared with the other cases
  return run;
}

// A full send buffer is back-pressure, not a failure: whichever write of the hub's traffic is refused
// (the open burst, the alerts prefix, the on-demand subscribe and let-go, the package alert's ping and
// publish steps, the keepalive), the link stays open on its one connection and every message still goes
// out exactly once. Mirrors test_nt4_ws_tx.c's sweep.
// BEHAVIOR: SYSDIAG-012
static void test_each_hub_message_goes_out_once_whichever_write_is_refused(void) {
  const HubRun base = run_hub_traffic(0);
  TEST_ASSERT_TRUE(base.open);
  TEST_ASSERT_EQUAL_INT((int)SYSDIAG_CORE_TOPIC_COUNT + 2,
                        base.subscribes);  // + the alerts prefix, IMU
  TEST_ASSERT_EQUAL_INT(1, base.unsubscribes);
  TEST_ASSERT_EQUAL_INT(2, base.publishes);
  TEST_ASSERT_EQUAL_INT(3, base.binaries);  // the clock ping and the two values
  TEST_ASSERT_EQUAL_INT(1, base.pings);
  TEST_ASSERT_TRUE(base.writes > SYSDIAG_CORE_TOPIC_COUNT + 6);

  for (unsigned k = 2; k <= base.writes; ++k) {
    const HubRun run = run_hub_traffic(k);
    char msg[96];
    (void)snprintf(msg, sizeof msg, "write #%u refused with ERR_MEM", k);
    TEST_ASSERT_TRUE_MESSAGE(run.open, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, run.connect_attempts, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(base.subscribes, run.subscribes, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(base.unsubscribes, run.unsubscribes, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(base.publishes, run.publishes, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(base.binaries, run.binaries, msg);
    TEST_ASSERT_EQUAL_INT_MESSAGE(base.pings, run.pings, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(base.writes + 1, run.writes,
                                   msg);  // the refused write, once more
  }
}

// The upgrade request is the connection's first write and may be refused too: it is retried after the
// session's retry delay, not closed over; a hard error does close.
static void test_an_upgrade_request_that_hits_err_mem_is_retried(void) {
  struct tcp_pcb *pcb = begin_connect();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  assert_status("Connecting");
  advance_polling(WS_SESSION_SEND_RETRY_MS - 1, 1);
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));  // not earlier
  advance_polling(1, 1);
  TEST_ASSERT_EQUAL_UINT(2, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_INT(0,
                        strncmp((const char *)s_wire, "GET /nt/systemcore_diag HTTP/1.1\r\n", 33));
  wire_reset();
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
}

static void test_an_upgrade_request_that_fails_for_good_closes_the_link(void) {
  struct tcp_pcb *pcb = begin_connect();
  fake_tcp_fail_next_write(ERR_CONN, 1);
  (void)fake_tcp_accept(pcb);
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  assert_status("Retrying");
}

// ---- alerts through alerts_hub ----------------------------------------------------------------

// BEHAVIOR: ALERT-005
static void test_an_alert_announced_and_valued_on_the_hub_reaches_the_alerts_table(void) {
  struct tcp_pcb *pcb = open_hub();
  advance_polling(600, 10);  // the prefix subscribe goes out 500 ms after the core ones
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"prefix\":true"));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("/Netcomm/Alerts/"));

  static const char kAnnounce[] =
      "[{\"method\":\"announce\",\"params\":{\"id\":20,\"name\":"
      "\"\\/Netcomm\\/Alerts\\/Canary Test\\/1\\/hub-alert-1\\/text\",\"properties\":{},"
      "\"type\":\"string\"}},{\"method\":\"announce\",\"params\":{\"id\":21,\"name\":"
      "\"\\/Netcomm\\/Alerts\\/Canary Test\\/1\\/hub-alert-1\\/active\",\"properties\":{},"
      "\"type\":\"int\"}}]";
  uint8_t frame[512];
  size_t len = peer_text_frame(frame, sizeof frame, kAnnounce);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, frame, len, 7));
  // [20, 0, 4 (string), "Low fuel"] then [21, 0, 2 (int), 5]
  const uint8_t values[] = {0x94, 20,  0,   4,   0xa8, 'L', 'o', 'w', ' ',
                            'f',  'u', 'e', 'l', 0x94, 21,  0,   2,   5};
  len = peer_binary_frame(frame, sizeof frame, values, sizeof values);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, frame, len, 0));
  assert_status("Connecting");  // the snapshot is still being taken
  advance_polling(3000, 10);
  assert_status("Connected");
  TEST_ASSERT_EQUAL_UINT(1, alerts_table_count());
  TEST_ASSERT_EQUAL_UINT(1, alerts_table_active_count());
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("Canary Test", entry.group);
  TEST_ASSERT_EQUAL_STRING("hub-alert-1", entry.id);
  TEST_ASSERT_EQUAL_STRING("Low fuel", entry.text);
  TEST_ASSERT_EQUAL_INT(1, entry.level);
  TEST_ASSERT_TRUE(entry.active);
  assert_all_consumed(pcb);
}

// ---- the package alert's Robot-contact lock (systemcore_diag_pkg_alert.cpp) ----------------------

// The client's own frames containing the package alert's topic group. Only the publish frames
// carry it: the alerts prefix subscribe this board sends is the shorter "/Netcomm/Alerts/".
static int count_frames_containing(const char *needle) {
  int n = 0;
  for (int i = 0; i < s_frame_count; ++i) {
    if (peer_contains(s_frames[i].payload, s_frames[i].len, needle)) {
      ++n;
    }
  }
  return n;
}

// Drives only the package-alert poll: the main client poll would, once unlocked, create the
// phone-home UDP pcb that the client never removes -- which would poison the leak check and the
// fake world for every later case (test_hub_phonehome.cpp owns that query, from a virgin start).
static void pkg_alert_polling(uint32_t total_ms) {
  while (total_ms > 0) {
    const uint32_t step = total_ms < 100 ? total_ms : 100;
    fake_clock_advance_ms(step);
    systemcore_diag_pkg_alert_poll();
    drain_wire();
    total_ms -= step;
  }
}

// A hub link with the alert snapshot swept -- both waits in front of the publish plan, cleared.
// The main poll drives the package-alert poll too (systemcore_diag_client.cpp), so the hub time
// ping is already on the wire when this returns: the whole setup ran with the Robot-contact lock
// locked, which proves the ping itself is not gated -- it sends no values.
static void open_hub_with_swept_alerts(void) {
  struct tcp_pcb *pcb = open_hub();
  advance_polling(600, 10);  // the alerts prefix subscribe goes out 500 ms after the core ones
  static const char kAnnounce[] =
      "[{\"method\":\"announce\",\"params\":{\"id\":30,\"name\":"
      "\"\\/Netcomm\\/Alerts\\/Robot Test\\/1\\/r1\\/text\",\"properties\":{},"
      "\"type\":\"string\"}},{\"method\":\"announce\",\"params\":{\"id\":31,\"name\":"
      "\"\\/Netcomm\\/Alerts\\/Robot Test\\/1\\/r1\\/active\",\"properties\":{},"
      "\"type\":\"int\"}}]";
  uint8_t frame[512];
  size_t len = peer_text_frame(frame, sizeof frame, kAnnounce);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, frame, len, 7));
  // [30, 0, 4 (string), "Low fuel"] then [31, 0, 2 (int), 5]
  const uint8_t values[] = {0x94, 30,  0,   4,   0xa8, 'L', 'o', 'w', ' ',
                            'f',  'u', 'e', 'l', 0x94, 31,  0,   2,   5};
  len = peer_binary_frame(frame, sizeof frame, values, sizeof values);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, frame, len, 0));
  advance_polling(3000, 10);
  assert_status("Connected");  // snapshot swept
  parse_wire();
  TEST_ASSERT_TRUE_MESSAGE(count_frames_with_opcode(0x2) >= 1,
                           "the hub time ping stopped at the Robot-contact lock");
}

// The gate holds every value frame (the two announces and the two value writes) while the robot
// is enabled -- the plan is simply left unexecuted.
static void test_the_package_alert_publish_waits_while_the_robot_is_enabled(void) {
  open_hub_with_swept_alerts();
  systemcore_diag_set_package_alert(true, PKG_ALERT_LEVEL_MEDIUM, "page builder is old");
  wire_reset();
  pkg_alert_polling(3500);  // past the 3 s hub-clock wait: only the gate holds anything back
  parse_wire();
  TEST_ASSERT_EQUAL_INT(0, s_frame_count);
}

static void test_the_package_alert_publishes_while_the_lock_is_lifted(void) {
  open_hub_with_swept_alerts();
  systemcore_diag_set_package_alert(true, PKG_ALERT_LEVEL_MEDIUM, "page builder is newer");
  robot_contact::detail::g_locked = false;  // the robot is disabled: value sends may start
  wire_reset();
  pkg_alert_polling(3500);
  parse_wire();
  // the two announce frames name the topics; the two msgpack value frames carry only pubuids
  TEST_ASSERT_EQUAL_INT(2, count_frames_containing("/Netcomm/Alerts/Canary"));
  TEST_ASSERT_EQUAL_INT(2, count_frames_with_opcode(0x2));
  TEST_ASSERT_EQUAL_INT(4, s_frame_count);
}

// The pubuid a publish or unpublish frame names, -1 for any other frame.
static int pubuid_in(const peer_client_frame_t &frame) {
  char text[256];
  const size_t n = frame.len < sizeof text - 1 ? frame.len : sizeof text - 1;
  memcpy(text, frame.payload, n);
  text[n] = '\0';
  const char *at = frame.opcode == 0x1 ? strstr(text, "\"pubuid\":") : nullptr;
  return at != nullptr ? atoi(at + 9) : -1;
}

// A publish plan that has begun (a send of it was refused with ERR_MEM) finishes as planned even if the
// wanted alert changes meanwhile: the hub's copy then matches what the board knows is published, so the
// next plan unpublishes the old level's topics instead of leaking them until the connection ends.
// BEHAVIOR: SYSDIAG-012
static void test_a_package_alert_plan_that_has_begun_finishes_when_the_want_changes(void) {
  open_hub_with_swept_alerts();
  struct tcp_pcb *pcb = fake_tcp_last_pcb();
  systemcore_diag_set_package_alert(true, PKG_ALERT_LEVEL_MEDIUM, "first");
  robot_contact::detail::g_locked = false;
  wire_reset();
  fake_tcp_fail_write_number(fake_tcp_write_calls(pcb) + 3, ERR_MEM);  // the text value
  pkg_alert_polling(100);  // both publishes go out, the text value is refused
  systemcore_diag_set_package_alert(true, PKG_ALERT_LEVEL_LOW, "second");
  pkg_alert_polling(3000);
  parse_wire();
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());

  int published[8], unpublished[8], published_count = 0, unpublished_count = 0;
  for (int i = 0; i < s_frame_count; ++i) {
    const int id = pubuid_in(s_frames[i]);
    if (id < 0) {
      continue;
    }
    if (peer_contains(s_frames[i].payload, s_frames[i].len, "\"method\":\"publish\"")) {
      published[published_count++] = id;
    } else {
      unpublished[unpublished_count++] = id;
    }
  }
  // the first level's two topics, then (after unpublishing them) the second level's two
  TEST_ASSERT_EQUAL_INT(4, published_count);
  TEST_ASSERT_EQUAL_INT(2, unpublished_count);
  for (int i = 0; i < 2; ++i) {
    TEST_ASSERT_TRUE(unpublished[i] == published[0] || unpublished[i] == published[1]);
    TEST_ASSERT_TRUE(unpublished[i] != published[2] && unpublished[i] != published[3]);
  }
  systemcore_diag_set_package_alert(false, 0,
                                    nullptr);  // the alerts table is shared with the other cases
}

// ---- widget reads reaching the wire -----------------------------------------------------------

// The whole path from a widget's read to hub traffic, through the real client: a provider call asks for
// its topic group (hub_demand.h), the group is subscribed once however long the page keeps reading, and
// it is let go a grace period after the last read. test_hub_demand pins the policy alone; this pins
// that the client follows it on the wire.
// BEHAVIOR: SYSDIAG-008
static void test_a_widget_read_subscribes_its_group_once_and_lets_it_go_after_the_grace_period(
    void) {
  open_hub();
  advance_polling(1000, 100);  // the core subscribes and the alerts prefix go out
  parse_wire();
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, count_text_frames_with("\"/imu/data\""),
                                "a topic nobody reads was subscribed");

  // A page with an IMU readout asks every pass.
  wire_reset();
  readout_t out;
  for (int pass = 0; pass < 60; ++pass) {
    (void)systemcore_diag_provide_imu_attitude(&out);
    fake_clock_advance_ms(100);
    systemcore_diag_client_poll();
    drain_wire();
  }
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"/imu/data\""));
  TEST_ASSERT_EQUAL_INT(0, count_text_frames_with("\"method\":\"unsubscribe\""));

  // It stops asking: the group stays for the grace period and is let go after it, once.
  wire_reset();
  advance_polling(hub_demand::kWantedForMs - 200, 100);
  parse_wire();
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, count_text_frames_with("\"method\":\"unsubscribe\""),
                                "the group was let go before its grace period ended");
  advance_polling(400, 100);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"method\":\"unsubscribe\""));
}

// Every Provider that reads the hub claims the right Demand group by itself: the read of an on-demand topic
// is the claim (systemcore_diag_providers.cpp), so each call below, on a hub that has announced nothing,
// subscribes its group and no other, and a Provider of core topics subscribes none. A Provider that named
// the wrong group would leave its widget at "--" forever.
// BEHAVIOR: SYSDIAG-008
namespace {
struct ProviderCase {
  const char *name;
  systemcore_diag_group_t group;
  void (*call)();
};

template <typename T>
void call_with(bool (*provider)(T *)) {
  T out{};
  (void)provider(&out);
}
void call_text(bool (*provider)(char *, size_t)) {
  char out[64];
  (void)provider(out, sizeof out);
}
}  // namespace

#define CASE_OUT(fn, group, type) \
  {#fn, group, [] { call_with<type>(systemcore_diag_provide_##fn); }}
#define CASE_TEXT(fn, group) {#fn, group, [] { call_text(systemcore_diag_provide_##fn); }}

static void test_every_provider_claims_the_group_of_the_topics_it_reads(void) {
  static const ProviderCase kCases[] = {
      CASE_OUT(brownout_ok, SYSDIAG_GROUP_POWER, bool),
      CASE_TEXT(rail_3v3, SYSDIAG_GROUP_POWER),
      CASE_OUT(io_link_ok, SYSDIAG_GROUP_IO_LINK, bool),
      CASE_TEXT(io_rate, SYSDIAG_GROUP_IO_LINK),
      CASE_OUT(fault_counts, SYSDIAG_GROUP_FAULTS, readout_t),
      CASE_OUT(imu_attitude, SYSDIAG_GROUP_IMU, readout_t),
      CASE_OUT(imu_motion, SYSDIAG_GROUP_IMU, readout_t),
      CASE_OUT(net_wlan0, SYSDIAG_GROUP_NET, readout_t),
      CASE_OUT(net_eth0, SYSDIAG_GROUP_NET, readout_t),
      CASE_OUT(can_fps, SYSDIAG_GROUP_CAN_FPS, readout_t),
      {"canivore_status", SYSDIAG_GROUP_CANIVORE,
       [] {
         canivore_status_t out{};
         (void)systemcore_diag_provide_canivore_status("can5", &out);
       }},
      CASE_OUT(code_ready, SYSDIAG_GROUP_ROBOT, bool),
      CASE_OUT(watchdog_active, SYSDIAG_GROUP_ROBOT, bool),
      CASE_OUT(robot_info, SYSDIAG_GROUP_ROBOT, readout_t),
      CASE_TEXT(console_line, SYSDIAG_GROUP_CONSOLE),
      CASE_TEXT(console_error, SYSDIAG_GROUP_CONSOLE),
      CASE_TEXT(crash_info, SYSDIAG_GROUP_CONSOLE),
      CASE_OUT(mc_banks, SYSDIAG_GROUP_MC_BANKS, readout_t),
      // Core topics are always subscribed: reading them asks for nothing.
      CASE_TEXT(team, SYSDIAG_GROUP_CORE),
      CASE_OUT(battery_volts, SYSDIAG_GROUP_CORE, double),
      CASE_OUT(code_running, SYSDIAG_GROUP_CORE, bool),
      CASE_OUT(usb_ok, SYSDIAG_GROUP_CORE, bool),
      CASE_OUT(io_status, SYSDIAG_GROUP_CORE, channel_status_t),
      CASE_OUT(can_status, SYSDIAG_GROUP_CORE, can_status_t),
      CASE_TEXT(can_health, SYSDIAG_GROUP_CORE),
      CASE_TEXT(faults, SYSDIAG_GROUP_CORE),
      CASE_OUT(rsl_ok, SYSDIAG_GROUP_CORE, bool),
      CASE_OUT(io_ok, SYSDIAG_GROUP_CORE, bool),
      CASE_OUT(i2c_ok, SYSDIAG_GROUP_CORE, bool),
      CASE_OUT(display_ok, SYSDIAG_GROUP_CORE, bool),
      CASE_OUT(imu_ok, SYSDIAG_GROUP_CORE, bool),
      CASE_TEXT(canfd_active, SYSDIAG_GROUP_CORE),
      CASE_TEXT(cpu_percent, SYSDIAG_GROUP_CORE),
      CASE_TEXT(temp_celsius, SYSDIAG_GROUP_CORE),
      CASE_TEXT(storage_avail, SYSDIAG_GROUP_CORE),
      CASE_TEXT(ram_avail, SYSDIAG_GROUP_CORE),
      CASE_TEXT(emmc_status, SYSDIAG_GROUP_CORE),
      CASE_TEXT(osver, SYSDIAG_GROUP_CORE),
  };
  for (const ProviderCase &c : kCases) {
    if (&c != &kCases[0]) {
      tearDown();  // a fresh hub for each: the last case's claim has run out, nothing subscribed
      fake_clock_advance_ms(hub_demand::kWantedForMs + 1000);
      setUp();
    }
    open_hub();
    advance_polling(1000, 100);  // the core subscribes go out
    for (int pass = 0; pass < 60;
         ++pass) {  // a page asks every pass; 6 s fits the paced subscribes
      c.call();
      advance_polling(100, 100);
    }
    for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
      const bool expected = g == c.group;
      char message[96];
      snprintf(message, sizeof message, "%s: group %u %s", c.name, (unsigned)g,
               expected ? "was not subscribed" : "was subscribed but is not its group");
      TEST_ASSERT_EQUAL_INT_MESSAGE(
          expected, hub_link::demand_subscribed(static_cast<systemcore_diag_group_t>(g)), message);
    }
  }
}

// ---- failures and reconnects ------------------------------------------------------------------

// BEHAVIOR: SYSDIAG-001
static void test_reconnects_after_a_reset_following_the_retry_delay(void) {
  struct tcp_pcb *pcb = open_hub();
  fake_tcp_peer_reset(pcb);
  assert_status("Retrying");
  TEST_ASSERT_FALSE(systemcore_diag_hub_open());
  const int attempts = fake_tcp_connect_attempts();
  advance_polling(2999, 100);
  TEST_ASSERT_EQUAL_INT(attempts, fake_tcp_connect_attempts());
  advance_polling(1, 1);
  TEST_ASSERT_EQUAL_INT(attempts + 1, fake_tcp_connect_attempts());
  assert_status("Connecting");
  pcb = fake_tcp_last_pcb();
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_accept(pcb));
  drain_wire();
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, response, len, 0));
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
}

static void test_a_peer_close_retries(void) {
  struct tcp_pcb *pcb = open_hub();
  fake_tcp_peer_close(pcb);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

// A close's cause reaches the primary debug-log channel (the UART line, the UDP log and the NT4
// sink all come from debug_log_linef), like the sibling NT4 client's close_connection -- not the
// UDP-only trace channel, where only a UDP capture could ever see it.
static void test_a_close_reason_reaches_the_primary_debug_log_channel(void) {
  struct tcp_pcb *pcb = open_hub();
  s_log_len = 0;
  s_log[0] = '\0';
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_NOT_NULL(strstr(s_log, "[SystemcoreDiag] hub connection closed: remote closed"));
}

static void test_connect_refused_and_a_failing_tcp_connect_retry(void) {
  struct tcp_pcb *pcb = begin_connect();
  fake_tcp_refuse(pcb, ERR_RST);
  assert_status("Retrying");
  const int attempts = fake_tcp_connect_attempts();
  advance_polling(3000, 100);
  TEST_ASSERT_EQUAL_INT(attempts + 1, fake_tcp_connect_attempts());

  restart_clean();
  systemcore_diag_client_init();
  fake_tcp_set_connect_result(ERR_RTE);
  systemcore_diag_client_poll();
  assert_status("Retrying");
  fake_tcp_set_connect_result(ERR_OK);
}

static void test_no_free_pcb_retries_without_crashing(void) {
  fake_lwip_set_pcb_pool(0);
  systemcore_diag_client_poll();
  TEST_ASSERT_NULL(fake_tcp_last_pcb());
  assert_status("Retrying");
  fake_lwip_set_pcb_pool(10);
  advance_polling(3000, 100);
  TEST_ASSERT_NOT_NULL(fake_tcp_last_pcb());
  assert_status("Connecting");
}

// ---- liveness (H2) ----------------------------------------------------------------------------

static void test_a_hub_that_goes_silent_for_90_seconds_is_dropped(void) {
  open_hub();
  advance_polling(89000, 1000);
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
  advance_polling(2000, 1000);
  TEST_ASSERT_FALSE(systemcore_diag_hub_open());
  assert_status("Retrying");
}

// The client starts the session when the TCP connection opens: with no upgrade response the session's
// upgrade timeout (more than 10 s, as on the NT4 connection) drops the link and the client retries.
// Fails if hub_connected() does not call ws_session_begin().
static void test_a_hub_that_never_answers_the_upgrade_is_dropped_after_10_seconds(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  advance_polling(10000, 1000);
  assert_status("Connecting");
  advance_polling(1, 1);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

// A SYN that is never answered must not hold CONNECTING for lwIP's own give-up (about 85 s with the
// default TCP_SYNMAXRTX of 6): the client drops it 10 s after the connect began, then the normal retry.
static void test_a_connect_that_is_never_answered_is_dropped_after_10_seconds(void) {
  struct tcp_pcb *pcb = begin_connect();
  advance_polling(9000, 1000);
  assert_status("Connecting");
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  advance_polling(1000, 1000);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));

  const int attempts = fake_tcp_connect_attempts();
  advance_polling(2900, 100);
  TEST_ASSERT_EQUAL_INT(attempts, fake_tcp_connect_attempts());
  advance_polling(100, 100);
  TEST_ASSERT_EQUAL_INT(attempts + 1, fake_tcp_connect_attempts());
  assert_status("Connecting");
}

// The client pings every kHubPingIntervalMs while open; a peer that answers each ping stays
// connected. Runs `total_ms` of fake time in 1 s steps, answering every ping with a pong. Returns
// how many pings the client sent.
static int run_answering_pings(struct tcp_pcb *pcb, uint32_t total_ms) {
  int pings = 0;
  for (uint32_t t = 0; t < total_ms; t += 1000) {
    advance_polling(1000, 1000);
    parse_wire();
    const int sent = count_frames_with_opcode(0x9);
    wire_reset();  // parse_wire() unmasks in place: never parse the same bytes twice
    for (int i = 0; i < sent; ++i) {
      uint8_t pong[8];
      const size_t len = peer_ws_frame(pong, sizeof pong, 0xA, 1, nullptr, 0, 0);
      TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, pong, len, 0));
    }
    pings += sent;
    if (!systemcore_diag_hub_open()) {
      break;
    }
  }
  return pings;
}

static void test_a_peer_that_answers_the_keepalive_stays_connected_for_10_minutes(void) {
  struct tcp_pcb *pcb = open_hub();
  wire_reset();
  drain_wire();
  wire_reset();
  const int pings = run_answering_pings(pcb, 600000);
  TEST_ASSERT_TRUE_MESSAGE(systemcore_diag_hub_open(), "the hub link was dropped while answering");
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(20, pings);  // one per 30 s
}

// The ping goes out when kHubPingIntervalMs has passed since the last one (not before), is an
// empty masked ping, and the next is a full interval after that.
static void test_the_keepalive_ping_is_sent_at_the_planned_interval(void) {
  struct tcp_pcb *pcb = open_hub();
  wire_reset();
  drain_wire();
  wire_reset();
  const uint32_t interval = systemcore_diag_schedule::kHubPingIntervalMs;
  advance_polling(interval - 1000, 1000);
  advance_polling(999, 1);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(0, count_frames_with_opcode(0x9));
  wire_reset();
  advance_polling(1, 1);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_frames_with_opcode(0x9));
  for (int i = 0; i < s_frame_count; ++i) {
    if (s_frames[i].opcode == 0x9) {
      TEST_ASSERT_EQUAL_UINT(0, s_frames[i].len);
    }
  }
  wire_reset();
  uint8_t pong[8];
  const size_t len = peer_ws_frame(pong, sizeof pong, 0xA, 1, nullptr, 0, 0);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, pong, len, 0));
  advance_polling(interval - 1000, 1000);
  advance_polling(999, 1);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(0, count_frames_with_opcode(0x9));
  wire_reset();
  advance_polling(1, 1);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_frames_with_opcode(0x9));
}

// A keepalive that hits ERR_MEM is tried again, not skipped for a whole interval and not a close.
static void test_a_keepalive_ping_that_hits_err_mem_is_retried(void) {
  open_hub();
  wire_reset();
  drain_wire();
  wire_reset();
  advance_polling(systemcore_diag_schedule::kHubPingIntervalMs - 10, 1000);
  fake_tcp_fail_next_write(ERR_MEM, 1);
  advance_polling(10, 10);  // the ping is due in this poll, and its write fails
  parse_wire();
  TEST_ASSERT_EQUAL_INT(0, count_frames_with_opcode(0x9));
  wire_reset();
  advance_polling(100, 10);
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_frames_with_opcode(0x9));
}

// uptime_ms() is a uint32 of milliseconds: put the clock 45 s before it wraps, so a 90 s read
// timeout and a 30 s ping interval both straddle the wrap.
static void put_the_clock_just_before_the_uint32_wrap(void) {
  fake_clock_set_us((uint64_t(1) << 32) * 1000u - 45000u * 1000u);
}

static void test_the_keepalive_and_the_read_timeout_survive_the_uint32_clock_wrap(void) {
  put_the_clock_just_before_the_uint32_wrap();
  struct tcp_pcb *pcb = open_hub();
  wire_reset();
  drain_wire();
  wire_reset();
  const int pings = run_answering_pings(pcb, 130000);  // crosses the wrap at 45 s
  TEST_ASSERT_TRUE_MESSAGE(systemcore_diag_hub_open(), "the link closed across the clock wrap");
  TEST_ASSERT_EQUAL_INT(4, pings);

  restart_clean();  // a silent hub across the wrap: dropped at 90 s, not earlier and not at once
  systemcore_diag_client_init();
  put_the_clock_just_before_the_uint32_wrap();
  open_hub();
  advance_polling(89000, 1000);
  TEST_ASSERT_TRUE(systemcore_diag_hub_open());
  advance_polling(2000, 1000);
  TEST_ASSERT_FALSE(systemcore_diag_hub_open());
  assert_status("Retrying");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_connects_only_while_the_main_nt4_link_is_up);
  RUN_TEST(test_handshake_opens_the_link_and_subscribes_to_the_core_topics);
  RUN_TEST(test_handshake_failure_closes_and_retries);
  RUN_TEST(test_output_err_mem_does_not_duplicate_a_subscribe);
  RUN_TEST(test_a_hard_output_error_on_a_subscribe_closes_the_link);
  RUN_TEST(test_each_hub_message_goes_out_once_whichever_write_is_refused);
  RUN_TEST(test_an_upgrade_request_that_hits_err_mem_is_retried);
  RUN_TEST(test_an_upgrade_request_that_fails_for_good_closes_the_link);
  RUN_TEST(test_an_alert_announced_and_valued_on_the_hub_reaches_the_alerts_table);
  RUN_TEST(test_the_package_alert_publish_waits_while_the_robot_is_enabled);
  RUN_TEST(test_the_package_alert_publishes_while_the_lock_is_lifted);
  RUN_TEST(test_a_package_alert_plan_that_has_begun_finishes_when_the_want_changes);
  RUN_TEST(test_a_widget_read_subscribes_its_group_once_and_lets_it_go_after_the_grace_period);
  RUN_TEST(test_every_provider_claims_the_group_of_the_topics_it_reads);
  RUN_TEST(test_reconnects_after_a_reset_following_the_retry_delay);
  RUN_TEST(test_a_peer_close_retries);
  RUN_TEST(test_a_close_reason_reaches_the_primary_debug_log_channel);
  RUN_TEST(test_connect_refused_and_a_failing_tcp_connect_retry);
  RUN_TEST(test_no_free_pcb_retries_without_crashing);
  RUN_TEST(test_a_hub_that_goes_silent_for_90_seconds_is_dropped);
  RUN_TEST(test_a_hub_that_never_answers_the_upgrade_is_dropped_after_10_seconds);
  RUN_TEST(test_a_connect_that_is_never_answered_is_dropped_after_10_seconds);
  RUN_TEST(test_a_peer_that_answers_the_keepalive_stays_connected_for_10_minutes);
  RUN_TEST(test_the_keepalive_ping_is_sent_at_the_planned_interval);
  RUN_TEST(test_a_keepalive_ping_that_hits_err_mem_is_retried);
  RUN_TEST(test_the_keepalive_and_the_read_timeout_survive_the_uint32_clock_wrap);
  return UNITY_END();
}
