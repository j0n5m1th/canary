// BEHAVIOR: NT4-LAYER-003 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)
//
// The NT4 client built with no application code at all: the transport and the publishers alone,
// with a publisher client written here. That this links is half the point -- nothing under src/nt4
// may need a symbol from Canary's modules -- and nothing it sends may name one of Canary's topics.

#define NT4_GLUE_WITHOUT_CANARY
#include "nt4_glue_fixture.h"

#include "nt4/nt4_publish.h"
#include "nt4/nt4_publisher_client.h"
#include "nt4/nt4_publishers.h"

#define APP_PUBUID NT4_CLIENT_PUBUID_FIRST

static int s_opened, s_closed, s_declares, s_polls, s_logs;
static bool s_declared;
static bool s_value_owed;
static bool s_cannot_declare;

static void app_opened(void) {
  ++s_opened;
  s_declared = false;
}

static void app_closed(void) {
  ++s_closed;
}

static bool app_declare(void) {
  ++s_declares;
  if (s_cannot_declare) {
    return true;
  }
  if (!s_declared) {
    s_declared = nt4_pub_settled(nt4_publisher_declare("/app/version", APP_PUBUID, "string"));
  }
  return !s_declared;
}

static bool app_poll(void) {
  ++s_polls;
  if (s_value_owed && nt4_publisher_send_string(APP_PUBUID, "1.2")) {
    s_value_owed = false;
  }
  return s_value_owed;
}

static bool app_log(const char *message) {
  (void)message;
  ++s_logs;
  return true;
}

static const nt4_publisher_client_t kApp = {app_opened, app_closed, app_declare, app_poll, app_log};

void setUp(void) {
  fake_lwip_set_fail_hook(fail_hook);
  fake_lwip_reset();
  fake_tusb_reset();
  nt4_clock_sync_reset();
  nt4_subscriptions_reset();
  nt4_topics_reset();
  silence_debug_sink();
  nt4_publisher_client_set(&kApp);
  s_opened = s_closed = s_declares = s_polls = s_logs = 0;
  s_declared = false;
  s_value_owed = false;
  s_cannot_declare = false;
  wire_reset();
}

void tearDown(void) {
  arm_client();  // closes the client's pcb, before the next case resets the fake
  nt4_publisher_client_set(NULL);
}

static void settle(void) {
  advance_polling(200, 10);
}

static void test_the_client_is_told_of_the_session_and_declares_under_its_own_id(void) {
  (void)open_connection();
  settle();
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, s_opened);
  TEST_ASSERT_EQUAL_INT(
      1, count_text_frames_with("\"name\":\"/app/version\",\"pubuid\":100,\"type\":\"string\""));
}

static void test_the_client_is_polled_until_it_has_nothing_more_to_send(void) {
  (void)open_connection();
  settle();
  const int idle = s_polls;
  settle();
  TEST_ASSERT_EQUAL_INT(idle, s_polls);  // nothing owed: not polled every pass
  wire_reset();
  s_value_owed = true;
  nt4_publisher_wake();
  settle();
  TEST_ASSERT_FALSE(s_value_owed);
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_frames_with_opcode(0x2));
}

static void test_a_log_line_goes_to_the_client_and_a_close_is_reported(void) {
  struct tcp_pcb *pcb = open_connection();
  settle();
  const int before = s_logs;  // the transport's own lines reach the client too
  TEST_ASSERT_TRUE(nt4_publishers_debug_log("hello"));
  TEST_ASSERT_EQUAL_INT(before + 1, s_logs);
  fake_tcp_peer_close(pcb);
  TEST_ASSERT_EQUAL_INT(1, s_closed);
  arm_client();  // a restart with no session open reports nothing
  TEST_ASSERT_EQUAL_INT(1, s_closed);
}

static void test_names_are_watched_under_the_prefixes_given(void) {
  (void)open_connection();
  settle();
  wire_reset();
  static const char *const kPrefixes[] = {"/app/peers/", "/app/other/"};
  TEST_ASSERT_TRUE(nt4_subscribe_names(3, kPrefixes, 2));
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("[\"/app/peers/\",\"/app/other/\"]"));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"topicsonly\":true"));
}

// These go into a JSON message as they are, so what would break it is refused, not sent.
static void test_a_name_type_or_prefix_that_would_break_the_message_is_not_sent(void) {
  (void)open_connection();
  settle();
  wire_reset();
  TEST_ASSERT_EQUAL_INT(NT4_PUB_FAILED, nt4_publisher_declare("/app/a\"b", APP_PUBUID, "string"));
  TEST_ASSERT_EQUAL_INT(NT4_PUB_FAILED, nt4_publisher_declare("/app/a", APP_PUBUID, "str\\ing"));
  TEST_ASSERT_EQUAL_INT(NT4_PUB_FAILED, nt4_publisher_declare("", APP_PUBUID, "string"));
  static const char *const kPrefixes[] = {"/app/peers/", "/app/a\nb/"};
  TEST_ASSERT_FALSE(nt4_subscribe_names(3, kPrefixes, 2));
  parse_wire();
  TEST_ASSERT_EQUAL_INT(0, count_frames_with_opcode(0x1));
}

// A client still trying to declare holds back nothing of the pool's: each publisher needs only its
// own
// declaration.
static void test_a_widget_writes_while_the_client_cannot_declare(void) {
  s_cannot_declare = true;
  (void)open_connection();
  const uint32_t pubuid = nt4_publish_string_start("/app/choice");
  settle();
  wire_reset();
  TEST_ASSERT_TRUE(nt4_publish_string_set(pubuid, "left"));
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_frames_with_opcode(0x2));
  nt4_publish_string_stop(pubuid);
}

static void test_without_a_client_only_the_widgets_publishers_go_out(void) {
  nt4_publisher_client_set(NULL);
  (void)open_connection();
  TEST_ASSERT_NOT_EQUAL_UINT32(NT4_INVALID_PUBUID, nt4_publish_bool_start("/app/flag"));
  settle();
  parse_wire();
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"method\":\"publish\""));
  TEST_ASSERT_EQUAL_INT(1, count_text_frames_with("\"name\":\"/app/flag\",\"pubuid\":111"));
  TEST_ASSERT_EQUAL_INT(0, count_text_frames_with("/Canary"));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_client_is_told_of_the_session_and_declares_under_its_own_id);
  RUN_TEST(test_the_client_is_polled_until_it_has_nothing_more_to_send);
  RUN_TEST(test_a_log_line_goes_to_the_client_and_a_close_is_reported);
  RUN_TEST(test_names_are_watched_under_the_prefixes_given);
  RUN_TEST(test_a_name_type_or_prefix_that_would_break_the_message_is_not_sent);
  RUN_TEST(test_a_widget_writes_while_the_client_cannot_declare);
  RUN_TEST(test_without_a_client_only_the_widgets_publishers_go_out);
  return UNITY_END();
}
