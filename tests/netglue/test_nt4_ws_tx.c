// src/nt4/networktables_ws.c, the real file, through the fake lwIP: what the client transmits and
// what it does when lwIP cannot queue a write (ERR_MEM): the upgrade request, subscribes, pongs,
// publisher declarations and releases, and value writes.
//
// Not covered: a frame larger than NT4_TX_BUF cannot be built through the public API (every payload
// is bounded below the buffer), so the only reachable ERR_VAL is a subscribe payload over
// NT4_SUBSCRIBE_PAYLOAD_MAX, tested below. The dynamic-publisher pool-full case is not here.

#include "canary_nt4/nt4_canary_publishers.h"
#include "nt4_glue_fixture.h"

#include "nt4/nt4_publish.h"

// The retry delay is the WebSocket session's (ws_session.h), for the pong and for every owed send: the
// session's own rules are tested in test_ws_session.c, these pin the NT4 client's use of them.
#define SEND_RETRY_MS WS_SESSION_SEND_RETRY_MS

static uint32_t s_dyn[16];  // dynamic publishers a case started; tearDown() stops them
static int s_dyn_count;
static int s_log_lines;

static void discard_log(const char *line) {
  (void)line;
  ++s_log_lines;
}

void setUp(void) {
  fake_lwip_set_fail_hook(fail_hook);
  fake_lwip_reset();
  fake_tusb_reset();
  nt4_clock_sync_reset();
  nt4_subscriptions_reset();
  nt4_topics_reset();
  wire_reset();
  s_dyn_count = 0;
  s_log_lines = 0;
}

void tearDown(void) {
  arm_client();  // closes the client's pcb, so stopping a publisher below sends nothing
  for (int i = 0; i < s_dyn_count; ++i) {
    nt4_publish_bool_stop(s_dyn[i]);
    nt4_publish_double_stop(s_dyn[i]);
  }
  debug_log_set_sink(NULL);
  nt4_subscriptions_reset();
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
  fake_lwip_set_fail_hook(NULL);
}

// open_connection() with a sink that only counts: nt4_start() installs the NT4 sink, whose DebugLog
// records would add writes and move the numbers fake_tcp_fail_write_number() counts.
static struct tcp_pcb *open_quiet(void) {
  struct tcp_pcb *pcb = connect_and_accept();
  debug_log_set_sink(discard_log);
  drain_wire();
  wire_reset();
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  TEST_ASSERT_TRUE(len > 0);
  deliver_response(pcb, response, len, 0);
  assert_status("Connected");
  return pcb;
}

static uint32_t start_bool(const char *topic) {
  const uint32_t id = nt4_publish_bool_start(topic);
  TEST_ASSERT_NOT_EQUAL_UINT32(NT4_INVALID_PUBUID, id);
  s_dyn[s_dyn_count++] = id;
  return id;
}

static uint32_t start_double(const char *topic) {
  const uint32_t id = nt4_publish_double_start(topic);
  TEST_ASSERT_NOT_EQUAL_UINT32(NT4_INVALID_PUBUID, id);
  s_dyn[s_dyn_count++] = id;
  return id;
}

// Takes what the client has written so far as the whole wire.
static void settle(void) {
  drain_wire();
  wire_reset();
}

// Every value record names a declared publisher, and the declaration came first (the server drops
// a value for a pubuid it has not been told about).
static void assert_values_follow_declarations(void) {
  for (int i = 0; i < s_frame_count; ++i) {
    const peer_client_frame_t *f = &s_frames[i];
    if (f->opcode != 0x2 || f->len < 2 || f->payload[0] != 0x94 || f->payload[1] >= 128) {
      continue;  // not a value record (the clock-sync ping's id is -1)
    }
    char needle[40];
    (void)snprintf(needle, sizeof needle, "\"pubuid\":%u,", (unsigned)f->payload[1]);
    const int declared_at = first_text_frame_with(needle);
    char msg[96];
    (void)snprintf(msg, sizeof msg, "value for pubuid %u sent with no declaration before it",
                   (unsigned)f->payload[1]);
    TEST_ASSERT_TRUE_MESSAGE(declared_at >= 0 && declared_at < i, msg);
  }
}

static int count_value_records_for(uint32_t pubuid) {
  int n = 0;
  for (int i = 0; i < s_frame_count; ++i) {
    const peer_client_frame_t *f = &s_frames[i];
    n += f->opcode == 0x2 && f->len >= 2 && f->payload[0] == 0x94 && f->payload[1] == pubuid;
  }
  return n;
}

// ---- upgrade request --------------------------------------------------------------------------

static void test_upgrade_request_err_mem_is_retried_after_the_delay(void) {
  struct tcp_pcb *pcb = begin_connect();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  (void)fake_tcp_accept(pcb);
  assert_status("Waiting HTTP");  // not closed
  TEST_ASSERT_FALSE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));

  advance_polling(SEND_RETRY_MS - 1, SEND_RETRY_MS);
  TEST_ASSERT_EQUAL_UINT(1, fake_tcp_write_calls(pcb));  // not earlier
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);
  advance_polling(1, 1);
  TEST_ASSERT_EQUAL_UINT(2, fake_tcp_write_calls(pcb));
  TEST_ASSERT_EQUAL_INT(0,
                        strncmp((const char *)s_wire, "GET /nt/" CLIENT_NAME " HTTP/1.1\r\n", 25));
  advance_polling(1000, 10);
  TEST_ASSERT_EQUAL_UINT(2, fake_tcp_write_calls(pcb));  // sent once, not again
  wire_reset();

  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  deliver_response(pcb, response, len, 0);
  assert_status("Connected");
}

static void test_upgrade_request_hard_error_closes(void) {
  struct tcp_pcb *pcb = begin_connect();
  fake_tcp_fail_next_write(ERR_CONN, 1);
  (void)fake_tcp_accept(pcb);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
  TEST_ASSERT_EQUAL_INT(0, fake_lwip_leaks());
}

// ---- the other Boards' topic names --------------------------------------------------------------

// BEHAVIOR: NT4-CONN-017
// Asked for only when a save first needs it (log_store/log_turn.h): names without values, once per
// session, and again after a reconnect.
static void test_the_device_topic_names_are_asked_for_once_a_session(void) {
  TEST_ASSERT_FALSE(nt4_watch_devices());  // not connected
  (void)open_quiet();
  settle();
  TEST_ASSERT_TRUE(nt4_watch_devices());
  TEST_ASSERT_TRUE(nt4_watch_devices());
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"topicsonly\":true"));
  // The common status names too: a lone board publishes them, and the server sends no unannounce for
  // a topic a client only published (NT4-CONN-017).
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("[\"/Canary/Devices/\",\"/Canary/Status/\"]"));
}

// A page may hold a publisher per widget (9), and a save started over it needs two more for its turn
// signals (log_store/log_turn.h): without one, another Board would not know to wait.
#define PAGE_WIDGETS 9  // PAGE_MAX_WIDGETS (pages/page.h, C++)
static void test_a_full_page_of_publishers_still_leaves_room_for_the_save_signals(void) {
  (void)open_quiet();
  char name[32];
  for (int i = 0; i < PAGE_WIDGETS; ++i) {
    (void)snprintf(name, sizeof name, "/Test/Widget%d", i);
    (void)start_bool(name);
  }
  (void)start_bool("/Test/SaveWaiting");
  (void)start_bool("/Test/Saving");
}

// ---- a lone Board's plain topics (canary_nt4/nt4_solo.h) ----------------------------------------

static void test_a_board_publishes_no_common_topic_until_told_it_is_alone(void) {
  (void)open_quiet();
  advance_polling(1000, 10);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(0, count_text_frames_with("\"name\":\"/Canary/Status/"));
  TEST_ASSERT_EQUAL_INT(0, count_text_frames_with("\"name\":\"/Canary/ActivePage\""));
  // Nor its own ActivePage: that one is the robot program's to write.
  TEST_ASSERT_EQUAL_INT(0, count_text_frames_with("/ActivePage\",\"pubuid\""));
}

// BEHAVIOR: NT4-CONN-015
static void test_told_it_is_alone_it_publishes_the_plain_topics_and_withdraws_them(void) {
  (void)open_quiet();
  settle();
  nt4_set_plain_topics(true);
  advance_polling(1000, 10);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"name\":\"/Canary/Status/Info\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"name\":\"/Canary/Status/CurrentPage\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"name\":\"/Canary/Status/PageKeys\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"name\":\"/Canary/Status/Pages\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"name\":\"/Canary/ActivePage\""));
  wire_reset();
  nt4_set_plain_topics(false);
  advance_polling(1000, 10);
  parse_wire();
  TEST_ASSERT_TRUE(count_text_frames_with("\"method\":\"unpublish\"") >= 5);
}

// ---- subscribe --------------------------------------------------------------------------------

static void test_subscribe_err_mem_is_retried_once_after_the_delay(void) {
  TEST_ASSERT_TRUE(nt4_subscribe_permanent("/Canary/"));
  struct tcp_pcb *pcb = connect_and_accept();  // write 1 is the upgrade request
  debug_log_set_sink(discard_log);
  settle();
  fake_tcp_fail_write_number(2, ERR_MEM);  // the subscribe frame
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  deliver_response(pcb, response, len, 0);
  assert_status("Connected");
  drain_wire();
  parse_wire();
  TEST_ASSERT_EQUAL_INT(0, count_text_frames_with("\"method\":\"subscribe\""));

  advance_polling(SEND_RETRY_MS - 1, SEND_RETRY_MS);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(0, count_text_frames_with("\"method\":\"subscribe\""));
  advance_polling(1, 1);
  advance_polling(1000, 10);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"method\":\"subscribe\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"/Canary/\""));
  assert_status("Connected");
}

static void test_subscribe_hard_error_closes(void) {
  TEST_ASSERT_TRUE(nt4_subscribe_permanent("/Canary/"));
  struct tcp_pcb *pcb = connect_and_accept();
  debug_log_set_sink(discard_log);
  settle();
  fake_tcp_fail_write_number(2, ERR_CONN);
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  (void)fake_tcp_deliver(pcb, response, len, 0);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

// A subscribe payload over NT4_SUBSCRIBE_PAYLOAD_MAX is ERR_VAL (it never will fit): the connection
// is closed, not parked as a retry that can never succeed.
static void test_subscribe_payload_too_large_is_not_retried_as_err_mem(void) {
  char name[NT4_SUBSCRIPTION_NAME_MAX];
  for (int i = 0; i < NT4_MAX_SUBSCRIPTIONS; ++i) {
    memset(name, 'a', sizeof name - 1);
    name[sizeof name - 1] = '\0';
    name[0] = '/';
    name[1] = (char)('a' + i);
    TEST_ASSERT_TRUE(nt4_subscribe_permanent(name));
  }
  struct tcp_pcb *pcb = connect_and_accept();
  debug_log_set_sink(discard_log);
  settle();
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  (void)fake_tcp_deliver(pcb, response, len, 0);
  assert_status("Retrying");
  TEST_ASSERT_TRUE(fake_tcp_closed(pcb));
}

// ---- pong -------------------------------------------------------------------------------------
// The session's own pong rules (payload echo, queueing, retry delay, failures) are tested in
// test_ws_session.c; these two pin the NT4 client's side: its poll drives the session's queued pong,
// and its send path (tcp_queue_request) treats a transient tcp_output() error as a sent pong.

// The first retry is the next poll (nothing has stamped the retry time yet): the pong is queued,
// sent once, and the connection stays open.
static void test_pong_err_mem_is_queued_and_sent_once(void) {
  struct tcp_pcb *pcb = open_quiet();
  settle();
  uint8_t ping[16];
  const size_t len = peer_ping_frame(ping, sizeof ping, "abc", 3);
  fake_tcp_fail_next_write(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, ping, len, 0));
  drain_wire();
  TEST_ASSERT_EQUAL_size_t(0, s_wire_len);
  advance_polling(1, 1);
  advance_polling(500, 10);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_frames_with_opcode(0xA));
  assert_status("Connected");
}

// ---- publisher declarations (B2) --------------------------------------------------------------

static void assert_each_declared_once(unsigned failed_write) {
  // The board's own topics, under the device ID an uninitialized identity has.
  static const char *const names[] = {"\"/Canary/Devices/000000/Status/DebugLog\"",
                                      "\"/Canary/Devices/000000/Status/Info\"",
                                      "\"/Canary/Devices/000000/Status/CurrentPage\"",
                                      "\"/Canary/Devices/000000/Status/PageKeys\"",
                                      "\"/Canary/Devices/000000/Status/Pages\"",
                                      "\"/Test/Flag\"",
                                      "\"/Test/Gain\""};
  for (size_t i = 0; i < sizeof names / sizeof names[0]; ++i) {
    char needle[96];
    (void)snprintf(needle, sizeof needle, "%s,\"pubuid\"", names[i]);
    char msg[160];
    (void)snprintf(msg, sizeof msg, "after ERR_MEM at write #%u (0: a burst): %s declared %d times",
                   failed_write, names[i], count_text_frames_with(needle));
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, count_text_frames_with(needle), msg);
  }
  char msg[96];
  (void)snprintf(msg, sizeof msg,
                 "after ERR_MEM at write #%u (0: a burst): %d publish frames in all", failed_write,
                 count_text_frames_with("\"method\":\"publish\""));
  TEST_ASSERT_EQUAL_INT_MESSAGE(7, count_text_frames_with("\"method\":\"publish\""), msg);
}

// One write of the connect burst fails with ERR_MEM, for each write in turn (the subscribe, the
// DebugLog and status declarations, a bool and a double publisher, the ping): once the
// fault is gone every publisher has been declared exactly once, on the one connection.
// BEHAVIOR: NT4-CONN-013
static void test_each_publisher_is_declared_once_whichever_write_fails(void) {
  TEST_ASSERT_TRUE(nt4_subscribe_permanent("/Canary/"));
  const uint32_t flag = start_bool("/Test/Flag");
  const uint32_t gain = start_double("/Test/Gain");

  restart_clean();
  struct tcp_pcb *pcb = open_quiet();
  const unsigned burst = fake_tcp_write_calls(pcb);  // the upgrade request included
  TEST_ASSERT_EQUAL_UINT(11, burst);  // request, subscribe, unsubscribe, 5 + 2 declarations, ping

  for (unsigned k = 2; k <= burst; ++k) {
    restart_clean();
    fake_tcp_fail_write_number(k, ERR_MEM);
    pcb = open_quiet();
    advance_polling(2000, 10);
    char msg[96];
    (void)snprintf(msg, sizeof msg, "write #%u failed with ERR_MEM: the client reconnected", k);
    TEST_ASSERT_EQUAL_INT_MESSAGE(1, fake_tcp_connect_attempts(), msg);
    (void)snprintf(msg, sizeof msg, "write #%u failed with ERR_MEM: a value was refused", k);
    TEST_ASSERT_TRUE_MESSAGE(nt4_publish_bool_set(flag, true), msg);
    TEST_ASSERT_TRUE_MESSAGE(nt4_publish_double_set(gain, 1.5), msg);
    parse_wire();
    assert_each_declared_once(k);
    assert_values_follow_declarations();
    TEST_ASSERT_EQUAL_INT(1, count_value_records_for(flag));
    TEST_ASSERT_EQUAL_INT(1, count_value_records_for(gain));
    assert_status("Connected");
  }
}

// Every write of the burst fails for a while (a flooded send buffer): the retries go through
// without the connection dropping, and each publisher still ends up declared once.
// BEHAVIOR: NT4-CONN-013
static void test_declarations_survive_a_burst_of_failures(void) {
  TEST_ASSERT_TRUE(nt4_subscribe_permanent("/Canary/"));
  start_bool("/Test/Flag");
  start_double("/Test/Gain");
  struct tcp_pcb *pcb = connect_and_accept();
  debug_log_set_sink(discard_log);
  settle();
  fake_tcp_fail_next_write(ERR_MEM, 25);
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  deliver_response(pcb, response, len, 0);
  assert_status("Connected");
  advance_polling(5000, 10);
  parse_wire();
  assert_each_declared_once(0);
  assert_values_follow_declarations();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"method\":\"subscribe\""));
  assert_status("Connected");
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

// BEHAVIOR: NT4-CONN-013
static void test_unpublish_err_mem_is_retried(void) {
  const uint32_t flag = start_bool("/Test/Flag");
  open_quiet();
  settle();
  fake_tcp_fail_next_write(ERR_MEM, 1);
  nt4_publish_bool_stop(flag);
  advance_polling(1000, 10);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"method\":\"unpublish\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"pubuid\":111"));
  assert_status("Connected");
}

// ---- tcp_output() errors (B6) -----------------------------------------------------------------

// tcp_write() queued the data, so a tcp_output() ERR_MEM is not a failed send: lwIP sends the queue
// from its timers, and a caller that retried on ERR_MEM would put the message on the wire twice.
static void test_subscribe_with_output_err_mem_goes_out_once(void) {
  TEST_ASSERT_TRUE(nt4_subscribe_permanent("/Canary/"));
  struct tcp_pcb *pcb = connect_and_accept();
  debug_log_set_sink(discard_log);
  settle();
  fake_tcp_fail_next_output(ERR_MEM, 1);  // the first send after the upgrade: the subscribe
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  deliver_response(pcb, response, len, 0);
  advance_polling(2000, 10);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"method\":\"subscribe\""));
  assert_status("Connected");
}

static void test_pong_with_output_err_mem_goes_out_once(void) {
  struct tcp_pcb *pcb = open_quiet();
  settle();
  uint8_t ping[16];
  const size_t len = peer_ping_frame(ping, sizeof ping, "abc", 3);
  fake_tcp_fail_next_output(ERR_MEM, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, ping, len, 0));
  advance_polling(500, 10);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_frames_with_opcode(0xA));
  assert_status("Connected");
}

// BEHAVIOR: NT4-CONN-013
static void test_publisher_declarations_with_output_err_mem_go_out_once(void) {
  TEST_ASSERT_TRUE(nt4_subscribe_permanent("/Canary/"));
  start_bool("/Test/Flag");
  start_double("/Test/Gain");
  struct tcp_pcb *pcb = connect_and_accept();
  debug_log_set_sink(discard_log);
  settle();
  fake_tcp_fail_next_output(ERR_MEM, 6);  // a burst of the connect traffic
  uint8_t response[512];
  const size_t len = peer_handshake_ok(response, sizeof response);
  deliver_response(pcb, response, len, 0);
  advance_polling(2000, 10);
  parse_wire();
  assert_each_declared_once(0);
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"method\":\"subscribe\""));
  assert_status("Connected");
  TEST_ASSERT_EQUAL_INT(1, fake_tcp_connect_attempts());
}

static void test_output_err_rte_is_not_a_failed_send_either(void) {
  struct tcp_pcb *pcb = open_quiet();
  settle();
  uint8_t ping[16];
  const size_t len = peer_ping_frame(ping, sizeof ping, "abc", 3);
  fake_tcp_fail_next_output(ERR_RTE, 1);
  TEST_ASSERT_EQUAL_INT8(ERR_OK, fake_tcp_deliver(pcb, ping, len, 0));
  advance_polling(500, 10);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_frames_with_opcode(0xA));
  assert_status("Connected");
}

// ---- values -----

// A full send buffer refuses the write, closes nothing and queues nothing: the buffer never grows
// past what lwIP offered, and the latest value goes out once there is room.
static void test_value_flood_is_bounded_and_the_latest_value_gets_through(void) {
  const uint32_t flag = start_bool("/Test/Flag");
  open_quiet();
  advance_polling(1, 1);
  settle();
  fake_lwip_set_sndbuf(4096);
  int refused_at = -1;
  for (int i = 0; i < 2000; ++i) {
    if (!nt4_publish_bool_set(flag, (i & 1) != 0)) {
      refused_at = i;
      break;
    }
  }
  TEST_ASSERT_TRUE(refused_at > 0);
  assert_status("Connected");
  TEST_ASSERT_TRUE(fake_tcp_written_len(fake_tcp_last_pcb()) <= 4096);

  drain_wire();  // the peer acknowledged: room again
  TEST_ASSERT_TRUE(nt4_publish_bool_set(flag, true));
  parse_wire();
  TEST_ASSERT_TRUE(count_value_records_for(flag) > 0);
  TEST_ASSERT_TRUE(count_value_records_for(flag) <= 4096 / 8);
  const peer_client_frame_t *last = &s_frames[s_frame_count - 1];
  TEST_ASSERT_EQUAL_UINT8(0x2, last->opcode);
  TEST_ASSERT_EQUAL_UINT8(flag, last->payload[1]);
  TEST_ASSERT_EQUAL_UINT8(0xc3, last->payload[last->len - 1]);  // true: the latest value
  TEST_ASSERT_EQUAL_UINT8(0x00, last->payload[last->len - 2]);  // type boolean
}

// A lone board's swipe is written to the common topic, as a single Canary always has; a board that is
// not alone writes no request at all.
// BEHAVIOR: NT4-CONN-005
static void test_only_a_lone_board_writes_the_common_active_page(void) {
  open_quiet();
  advance_polling(1000, 10);
  nt4_set_active_page("FMS");  // not told it is alone
  char value[16] = "";
  TEST_ASSERT_FALSE(nt4_get_string("/Canary/ActivePage", value, sizeof value));
  nt4_set_plain_topics(true);
  advance_polling(1000, 10);
  TEST_ASSERT_TRUE(nt4_get_string("/Canary/ActivePage", value, sizeof value));
  TEST_ASSERT_EQUAL_STRING("", value);  // initialized, so clients can see and edit it
  nt4_set_active_page("FMS");
  TEST_ASSERT_TRUE(nt4_get_string("/Canary/ActivePage", value, sizeof value));
  TEST_ASSERT_EQUAL_STRING("FMS", value);
  nt4_set_plain_topics(false);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_upgrade_request_err_mem_is_retried_after_the_delay);
  RUN_TEST(test_upgrade_request_hard_error_closes);
  RUN_TEST(test_the_device_topic_names_are_asked_for_once_a_session);
  RUN_TEST(test_a_full_page_of_publishers_still_leaves_room_for_the_save_signals);
  RUN_TEST(test_a_board_publishes_no_common_topic_until_told_it_is_alone);
  RUN_TEST(test_told_it_is_alone_it_publishes_the_plain_topics_and_withdraws_them);
  RUN_TEST(test_subscribe_err_mem_is_retried_once_after_the_delay);
  RUN_TEST(test_subscribe_hard_error_closes);
  RUN_TEST(test_subscribe_payload_too_large_is_not_retried_as_err_mem);
  RUN_TEST(test_pong_err_mem_is_queued_and_sent_once);
  RUN_TEST(test_each_publisher_is_declared_once_whichever_write_fails);
  RUN_TEST(test_declarations_survive_a_burst_of_failures);
  RUN_TEST(test_unpublish_err_mem_is_retried);
  RUN_TEST(test_subscribe_with_output_err_mem_goes_out_once);
  RUN_TEST(test_pong_with_output_err_mem_goes_out_once);
  RUN_TEST(test_publisher_declarations_with_output_err_mem_go_out_once);
  RUN_TEST(test_output_err_rte_is_not_a_failed_send_either);
  RUN_TEST(test_value_flood_is_bounded_and_the_latest_value_gets_through);
  RUN_TEST(test_only_a_lone_board_writes_the_common_active_page);
  return UNITY_END();
}
