#include <string.h>

#include "unity.h"

#include "wifi_ap_parse.h"

void setUp(void) {}
void tearDown(void) {}

// The body of a real /api/wifi response from a Systemcore (limelightosr-2027.0.0-alpha14). The password
// here is a made-up one.
static const char kResponse[] =
    "{\"auth_algs\":1,\"channel\":0,\"country_code\":\"US\",\"driver\":\"nl80211\","
    "\"interface\":\"wlan0\",\"killed_by_fms\":false,\"max_num_sta\":10,"
    "\"passphrase\":\"abcd1234\",\"rsn_pairwise\":\"CCMP\",\"ssid\":\"SYSTEMCORE-9C306A2A\","
    "\"ssid_prefix\":\"SYSTEMCORE\",\"ssid_prefix_max\":23,\"ssid_suffix\":\"9C306A2A\","
    "\"timestamp\":1760373862864,\"wpa\":2}";

static void feed_in_pieces(wifi_ap_scan_t *scan, const char *text, size_t piece) {
  const size_t len = strlen(text);
  for (size_t i = 0; i < len; i += piece) {
    const size_t n = len - i < piece ? len - i : piece;
    wifi_ap_scan_feed(scan, text + i, n);
  }
}

static void test_reads_the_suffix_and_the_password(void) {
  wifi_ap_scan_t scan;
  wifi_ap_scan_init(&scan);
  wifi_ap_scan_feed(&scan, kResponse, strlen(kResponse));
  char suffix[WIFI_AP_SUFFIX_MAX], password[WIFI_AP_PASSWORD_MAX];
  TEST_ASSERT_TRUE(wifi_ap_scan_result(&scan, suffix, sizeof(suffix), password, sizeof(password)));
  TEST_ASSERT_EQUAL_STRING("9C306A2A", suffix);
  TEST_ASSERT_EQUAL_STRING("abcd1234", password);
}

static void test_result_does_not_depend_on_how_tcp_splits_the_response(void) {
  for (size_t piece = 1; piece <= 9; ++piece) {
    wifi_ap_scan_t scan;
    wifi_ap_scan_init(&scan);
    feed_in_pieces(&scan, kResponse, piece);
    char suffix[WIFI_AP_SUFFIX_MAX], password[WIFI_AP_PASSWORD_MAX];
    TEST_ASSERT_TRUE(
        wifi_ap_scan_result(&scan, suffix, sizeof(suffix), password, sizeof(password)));
    TEST_ASSERT_EQUAL_STRING("9C306A2A", suffix);
    TEST_ASSERT_EQUAL_STRING("abcd1234", password);
  }
}

static void test_a_response_missing_either_value_is_not_a_result(void) {
  wifi_ap_scan_t scan;
  wifi_ap_scan_init(&scan);
  const char only_suffix[] = "{\"ssid_suffix\":\"9C306A2A\"}";
  wifi_ap_scan_feed(&scan, only_suffix, strlen(only_suffix));
  TEST_ASSERT_FALSE(wifi_ap_scan_result(&scan, NULL, 0, NULL, 0));

  wifi_ap_scan_init(&scan);
  const char only_password[] = "{\"passphrase\":\"abcd1234\"}";
  wifi_ap_scan_feed(&scan, only_password, strlen(only_password));
  TEST_ASSERT_FALSE(wifi_ap_scan_result(&scan, NULL, 0, NULL, 0));
}

static void test_a_value_cut_off_by_the_connection_is_not_a_result(void) {
  wifi_ap_scan_t scan;
  wifi_ap_scan_init(&scan);
  const char cut[] = "{\"ssid_suffix\":\"9C306A2A\",\"passphrase\":\"abcd12";
  wifi_ap_scan_feed(&scan, cut, strlen(cut));
  TEST_ASSERT_FALSE(wifi_ap_scan_result(&scan, NULL, 0, NULL, 0));
}

static void test_escaped_characters_in_the_password_are_unescaped(void) {
  wifi_ap_scan_t scan;
  wifi_ap_scan_init(&scan);
  const char body[] = "{\"passphrase\":\"a\\\"b\\\\c\",\"ssid_suffix\":\"X1\"}";
  wifi_ap_scan_feed(&scan, body, strlen(body));
  char password[WIFI_AP_PASSWORD_MAX];
  TEST_ASSERT_TRUE(wifi_ap_scan_result(&scan, NULL, 0, password, sizeof(password)));
  TEST_ASSERT_EQUAL_STRING("a\"b\\c", password);
}

static void test_an_overlong_suffix_is_dropped_not_cut(void) {
  wifi_ap_scan_t scan;
  wifi_ap_scan_init(&scan);
  const char body[] =
      "{\"ssid_suffix\":\"0123456789012345678901234567890\",\"passphrase\":\"abcd1234\"}";
  wifi_ap_scan_feed(&scan, body, strlen(body));
  TEST_ASSERT_FALSE(wifi_ap_scan_result(&scan, NULL, 0, NULL, 0));
}

static void test_an_overlong_password_is_dropped_not_cut(void) {
  wifi_ap_scan_t scan;
  wifi_ap_scan_init(&scan);
  char body[200];
  memset(body, 'x', sizeof(body));
  const char head[] = "{\"ssid_suffix\":\"AB\",\"passphrase\":\"";
  memcpy(body, head, sizeof(head) - 1);
  memcpy(body + 120, "\"}", 3);
  wifi_ap_scan_feed(&scan, body, strlen(body));
  TEST_ASSERT_FALSE(wifi_ap_scan_result(&scan, NULL, 0, NULL, 0));
}

static void test_output_buffers_are_never_overrun(void) {
  wifi_ap_scan_t scan;
  wifi_ap_scan_init(&scan);
  wifi_ap_scan_feed(&scan, kResponse, strlen(kResponse));
  char suffix[4], password[5];
  TEST_ASSERT_TRUE(wifi_ap_scan_result(&scan, suffix, sizeof(suffix), password, sizeof(password)));
  TEST_ASSERT_EQUAL_STRING("9C3", suffix);
  TEST_ASSERT_EQUAL_STRING("abcd", password);
}

static void test_format_joins_whatever_is_known(void) {
  char out[64];
  TEST_ASSERT_TRUE(wifi_ap_format("172.30.0.1", "9C306A2A", "abcd1234", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("IP 172.30.0.1\nSSID 9C306A2A\nPW abcd1234", out);
  TEST_ASSERT_TRUE(wifi_ap_format("172.30.0.1", NULL, NULL, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("IP 172.30.0.1", out);
  TEST_ASSERT_TRUE(wifi_ap_format(NULL, "9C306A2A", "abcd1234", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("SSID 9C306A2A\nPW abcd1234", out);
  TEST_ASSERT_TRUE(wifi_ap_format("", "", "abcd1234", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("PW abcd1234", out);
}

static void test_format_with_nothing_known_is_false(void) {
  char out[16] = "untouched";
  TEST_ASSERT_FALSE(wifi_ap_format(NULL, "", NULL, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
}

static void test_format_never_overruns_a_small_buffer(void) {
  char out[20];
  TEST_ASSERT_TRUE(wifi_ap_format("172.30.0.1", "9C306A2A", "abcd1234", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("IP 172.30.0.1",
                           out);  // the SSID part does not fit whole, so it is left out
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_reads_the_suffix_and_the_password);
  RUN_TEST(test_result_does_not_depend_on_how_tcp_splits_the_response);
  RUN_TEST(test_a_response_missing_either_value_is_not_a_result);
  RUN_TEST(test_a_value_cut_off_by_the_connection_is_not_a_result);
  RUN_TEST(test_escaped_characters_in_the_password_are_unescaped);
  RUN_TEST(test_an_overlong_suffix_is_dropped_not_cut);
  RUN_TEST(test_an_overlong_password_is_dropped_not_cut);
  RUN_TEST(test_output_buffers_are_never_overrun);
  RUN_TEST(test_format_joins_whatever_is_known);
  RUN_TEST(test_format_with_nothing_known_is_false);
  RUN_TEST(test_format_never_overruns_a_small_buffer);
  return UNITY_END();
}
