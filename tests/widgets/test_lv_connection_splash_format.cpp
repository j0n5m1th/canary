// What the "Connecting" page says, as pure functions of the splash model
// (LVConnectionSplashModel, lv_connection_splash_format.h): the
// title (first connection vs a re-connect), the detail line, which server rows are shown
// and which one is marked, and the attempt line. No LVGL, no clock.
//
// (BEHAVIOR tags are on each case; see docs/internals/behavior.md section 3a.)

#include "widgets/lv_connection_splash_format.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

using namespace lv_connection_splash;

void setUp(void) {}
void tearDown(void) {}

// Three candidates, the board on the second one, four attempts in, the USB link up.
static LVConnectionSplashModel looking() {
  LVConnectionSplashModel s = {};
  s.usb_ready = true;
  s.candidate_count = 3;
  s.current = 1;
  s.attempt = 4;
  s.seconds_left = 5;
  s.state = LVConnectionSplashState::kRetrying;
  s.candidates[0].label = "systemcore-usb0";
  std::strcpy(s.candidates[0].ip, "172.27.0.1");
  s.candidates[1].label = "systemcore-usb1";
  std::strcpy(s.candidates[1].ip, "172.26.0.1");
  s.candidates[2].label = "dev-host-dhcp";
  std::strcpy(s.candidates[2].ip, "192.168.7.2");
  return s;
}

// BEHAVIOR: CONN-002
static void test_the_title_says_connecting_until_a_connection_has_been_up_then_reconnecting(void) {
  LVConnectionSplashModel s = looking();
  TEST_ASSERT_EQUAL_STRING("Connecting", title(s));
  s.reconnecting = true;
  TEST_ASSERT_EQUAL_STRING("Reconnecting", title(s));
}

// BEHAVIOR: CONN-002
static void test_the_detail_line_says_why_nothing_is_connected_yet(void) {
  char text[kDetailMax];
  LVConnectionSplashModel s = looking();

  s.state = LVConnectionSplashState::kConnecting;
  detail(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Looking for the robot", text);

  s.state = LVConnectionSplashState::kWaitingHttp;
  detail(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Server is answering", text);

  s.state = LVConnectionSplashState::kRetrying;
  detail(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("No answer, retrying", text);

  // No USB link beats every other reason: nothing can be tried without it.
  s.usb_ready = false;
  detail(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Waiting for the USB link", text);
  s.reconnecting = true;
  detail(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Waiting for the USB link", text);

  // A dropped connection that is not yet being retried says what happened.
  s.usb_ready = true;
  s.state = LVConnectionSplashState::kIdle;
  detail(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Lost the robot connection", text);

  // Every wording fits its buffer, including the phase the splash never really
  // lingers in (a connection on its way to opening).
  s.state = LVConnectionSplashState::kConnected;
  detail(s, text, sizeof(text));
  TEST_ASSERT_TRUE(std::strlen(text) < kDetailMax);
}

// BEHAVIOR: CONN-003
static void test_only_the_server_being_tried_is_shown(void) {
  LVConnectionSplashModel s = looking();  // on the second of three candidates
  TEST_ASSERT_EQUAL_UINT(1, row_count(s));
  TEST_ASSERT_EQUAL_UINT(1, row_candidate(s, 0));
  TEST_ASSERT_TRUE(row_is_current(s, 0));
  char name[kRowTextMax];
  char address[kRowTextMax];
  row_label(s, 0, name, sizeof(name));
  row_address(s, 0, address, sizeof(address));
  TEST_ASSERT_EQUAL_STRING("systemcore-usb1", name);
  TEST_ASSERT_EQUAL_STRING("172.26.0.1", address);

  // The rotation moves on: the row follows it.
  s.current = 2;
  row_label(s, 0, name, sizeof(name));
  row_address(s, 0, address, sizeof(address));
  TEST_ASSERT_EQUAL_STRING("dev-host-dhcp", name);
  TEST_ASSERT_EQUAL_STRING("192.168.7.2", address);
}

// Before the USB link is up nothing is being tried, so no server is marked.
// BEHAVIOR: CONN-003
static void test_no_server_is_marked_before_the_usb_link_is_up(void) {
  LVConnectionSplashModel s = looking();
  s.usb_ready = false;
  TEST_ASSERT_FALSE(row_is_current(s, 0));
  s.reconnecting = true;
  TEST_ASSERT_FALSE(row_is_current(s, 0));
  s.usb_ready = true;
  TEST_ASSERT_TRUE(row_is_current(s, 0));
}

// BEHAVIOR: CONN-004
static void test_while_reconnecting_the_server_that_connection_used_is_shown(void) {
  LVConnectionSplashModel s = looking();
  s.reconnecting = true;
  s.current = 2;
  s.seconds_left = 0;
  TEST_ASSERT_EQUAL_UINT(1, row_count(s));
  TEST_ASSERT_EQUAL_UINT(2, row_candidate(s, 0));
  TEST_ASSERT_TRUE(row_is_current(s, 0));
  char name[kRowTextMax];
  row_label(s, 0, name, sizeof(name));
  TEST_ASSERT_EQUAL_STRING("dev-host-dhcp", name);
}

// BEHAVIOR: CONN-003
static void test_a_snapshot_with_no_candidates_or_a_bad_index_never_reads_out_of_range(void) {
  LVConnectionSplashModel s = looking();
  s.candidate_count = 0;
  TEST_ASSERT_EQUAL_UINT(0, row_count(s));
  s = looking();
  s.current = 9;
  s.reconnecting = true;
  char name[kRowTextMax];
  char address[kRowTextMax];
  row_label(s, 0, name, sizeof(name));
  row_address(s, 0, address, sizeof(address));
  TEST_ASSERT_EQUAL_STRING("?", name);
  TEST_ASSERT_EQUAL_STRING("", address);
  s.candidates[0].label = nullptr;
  s.reconnecting = false;
  row_label(s, 0, name, sizeof(name));
  TEST_ASSERT_EQUAL_STRING("?", name);
}

// BEHAVIOR: CONN-005
static void test_the_attempt_line_counts_attempts_and_the_countdown_to_the_next_server(void) {
  char text[kAttemptMax];
  LVConnectionSplashModel s = looking();
  attempt_line(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Attempt 4 - next server in 5 s", text);

  s.seconds_left = 0;  // about to rotate: no countdown to show
  attempt_line(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Attempt 4", text);

  // A re-connect only ever retries the one server, so there is no "next server".
  s = looking();
  s.reconnecting = true;
  s.attempt = 12;
  attempt_line(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Attempt 12", text);

  // One candidate: nothing to rotate to either.
  s = looking();
  s.candidate_count = 1;
  attempt_line(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Attempt 4", text);
}

// BEHAVIOR: CONN-005
static void test_the_attempt_line_is_empty_before_the_usb_link_and_starting_before_the_first_try(
    void) {
  char text[kAttemptMax];
  LVConnectionSplashModel s = looking();
  s.usb_ready = false;
  s.attempt = 0;
  attempt_line(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("", text);

  s.usb_ready = true;
  attempt_line(s, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("Starting", text);
}

// BEHAVIOR: CONN-005
static void test_the_longest_attempt_line_fits_its_buffer(void) {
  char text[kAttemptMax];
  LVConnectionSplashModel s = looking();
  s.attempt = 4294967295u;
  s.seconds_left = 4294967295u;
  attempt_line(s, text, sizeof(text));
  TEST_ASSERT_TRUE(std::strlen(text) < kAttemptMax - 1);
  TEST_ASSERT_EQUAL_STRING("Attempt 4294967295 - next server in 4294967295 s", text);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_the_title_says_connecting_until_a_connection_has_been_up_then_reconnecting);
  RUN_TEST(test_the_detail_line_says_why_nothing_is_connected_yet);
  RUN_TEST(test_only_the_server_being_tried_is_shown);
  RUN_TEST(test_no_server_is_marked_before_the_usb_link_is_up);
  RUN_TEST(test_while_reconnecting_the_server_that_connection_used_is_shown);
  RUN_TEST(test_a_snapshot_with_no_candidates_or_a_bad_index_never_reads_out_of_range);
  RUN_TEST(test_the_attempt_line_counts_attempts_and_the_countdown_to_the_next_server);
  RUN_TEST(test_the_attempt_line_is_empty_before_the_usb_link_and_starting_before_the_first_try);
  RUN_TEST(test_the_longest_attempt_line_fits_its_buffer);
  return UNITY_END();
}
