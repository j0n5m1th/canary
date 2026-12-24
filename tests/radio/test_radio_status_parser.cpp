// Host-side tests for the pure radio /status logic
// (src/radio/radio_status_parser.c) -- the only place the VH-109's JSON
// shape is understood. Exercises the parser against the real captured body, the field-absent and malformed
// cases, the eth0->radio address derivation, and the active-band tiebreak
// the "Radio" page's widgets read through (radio_status_active_band()/
// _label(), moved here from radio_client.cpp so it's testable without the
// lwIP transport). No lwIP/NT4/LVGL, same pure-logic/host-test split as
// test_page_def_json.c.

#include <stdio.h>
#include <string.h>

#include "radio_status_parser.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

// The real captured VH-109 body (team 1234 bench, firmware
// VH-109_2.0.1-02062026), trimmed of nothing that matters. Both bands are
// present; 2.4 is the one with the SSID.
static const char kRealBody[] =
    "{\"mode\":\"TEAM_ROBOT_RADIO\",\"channel\":\"\",\"teamNumber\":1234,"
    "\"ssidSuffix\":\"test\","
    "\"networkStatus24\":{\"ssid\":\"FRC-TEAM-test\",\"isEnabled\":true,"
    "\"hashedWpaKey\":\"abc==\",\"wpaKeySalt\":\"xyz\",\"isLinked\":false,"
    "\"macAddress\":\"\",\"dataAgeMs\":1000,\"signalDbm\":0,\"noiseDbm\":0,"
    "\"signalNoiseRatio\":0,\"rxRateMbps\":0,\"rxPackets\":0,\"rxBytes\":0,"
    "\"txRateMbps\":0,\"txPackets\":0,\"txBytes\":8371,\"bandwidthUsedMbps\":0,"
    "\"connectionQuality\":\"\"},"
    "\"networkStatus6\":{\"ssid\":\"FRC-TEAM-test\",\"isEnabled\":true,"
    "\"isLinked\":false,\"dataAgeMs\":1000,\"signalDbm\":0,\"noiseDbm\":0,"
    "\"signalNoiseRatio\":0,\"rxRateMbps\":0,\"txRateMbps\":0,"
    "\"bandwidthUsedMbps\":0},"
    "\"status\":\"ACTIVE\",\"version\":\"VH-109_2.0.1-02062026\","
    "\"sixGhzBypassed\":false,\"qosEnabled\":true,\"systemcoreEnabled\":true}";

// BEHAVIOR: RADIO-PARSE-001
static void test_real_body_top_level_fields(void) {
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK,
                        radio_status_parse(kRealBody, strlen(kRealBody), &st));
  TEST_ASSERT_TRUE(st.have_status);
  TEST_ASSERT_EQUAL_STRING("ACTIVE", st.status);
  TEST_ASSERT_TRUE(st.have_version);
  TEST_ASSERT_EQUAL_STRING("VH-109_2.0.1-02062026", st.version);
  TEST_ASSERT_TRUE(st.have_team_number);
  TEST_ASSERT_EQUAL_INT32(1234, st.team_number);
}

// BEHAVIOR: RADIO-PARSE-002
static void test_real_body_band24(void) {
  radio_status_t st;
  radio_status_parse(kRealBody, strlen(kRealBody), &st);
  TEST_ASSERT_TRUE(st.have_band24);
  TEST_ASSERT_TRUE(st.band24.present);
  TEST_ASSERT_TRUE(st.band24.have_ssid);
  TEST_ASSERT_EQUAL_STRING("FRC-TEAM-test", st.band24.ssid);
  TEST_ASSERT_TRUE(st.band24.have_is_linked);
  TEST_ASSERT_FALSE(st.band24.is_linked);
  TEST_ASSERT_TRUE(st.band24.have_data_age);
  TEST_ASSERT_EQUAL_INT32(1000, st.band24.data_age_ms);
  TEST_ASSERT_TRUE(st.band24.have_bandwidth);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, st.band24.bandwidth_used_mbps);
}

// BEHAVIOR: RADIO-PARSE-003
static void test_real_body_band6_present(void) {
  radio_status_t st;
  radio_status_parse(kRealBody, strlen(kRealBody), &st);
  TEST_ASSERT_TRUE(st.have_band6);
  TEST_ASSERT_TRUE(st.band6.present);
}

// A linked band with real signal/rate readings, to prove the numeric
// fields parse to their real values (not just the zeros the bench capture
// happened to have).
static const char kLinkedBody[] =
    "{\"status\":\"ACTIVE\",\"version\":\"VH-109_2.0.1\",\"teamNumber\":118,"
    "\"networkStatus24\":{\"ssid\":\"FRC-118\",\"isLinked\":true,"
    "\"signalDbm\":-47,\"noiseDbm\":-92,\"signalNoiseRatio\":45,"
    "\"rxRateMbps\":54.0,\"txRateMbps\":72.25,\"bandwidthUsedMbps\":3.5,"
    "\"dataAgeMs\":120},"
    "\"networkStatus6\":{\"isLinked\":false,\"bandwidthUsedMbps\":0.0}}";

// BEHAVIOR: RADIO-PARSE-004
static void test_linked_band_numeric_fields(void) {
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK,
                        radio_status_parse(kLinkedBody, strlen(kLinkedBody), &st));
  TEST_ASSERT_TRUE(st.band24.is_linked);
  TEST_ASSERT_EQUAL_INT32(-47, st.band24.signal_dbm);
  TEST_ASSERT_EQUAL_INT32(-92, st.band24.noise_dbm);
  TEST_ASSERT_EQUAL_INT32(45, st.band24.signal_noise_ratio);
  TEST_ASSERT_EQUAL_DOUBLE(54.0, st.band24.rx_rate_mbps);
  TEST_ASSERT_EQUAL_DOUBLE(72.25, st.band24.tx_rate_mbps);
  TEST_ASSERT_EQUAL_DOUBLE(3.5, st.band24.bandwidth_used_mbps);
  TEST_ASSERT_EQUAL_INT32(120, st.band24.data_age_ms);
}

// bandwidthUsedMbps is the field the page's bar widget reads -- confirm it
// survives on the 6 GHz band too, and that a value above the widget's 5
// Mbps ceiling is preserved (clamping is the widget's job, not the
// parser's).
// BEHAVIOR: RADIO-PARSE-005
static void test_bandwidth_on_both_bands(void) {
  const char body[] =
      "{\"networkStatus24\":{\"bandwidthUsedMbps\":1.25},"
      "\"networkStatus6\":{\"bandwidthUsedMbps\":8.75}}";
  radio_status_t st;
  radio_status_parse(body, strlen(body), &st);
  TEST_ASSERT_EQUAL_DOUBLE(1.25, st.band24.bandwidth_used_mbps);
  TEST_ASSERT_EQUAL_DOUBLE(8.75, st.band6.bandwidth_used_mbps);
}

// BEHAVIOR: RADIO-PARSE-006
static void test_empty_object_is_ok_with_nothing_present(void) {
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse("{}", 2, &st));
  TEST_ASSERT_FALSE(st.have_status);
  TEST_ASSERT_FALSE(st.have_band24);
  TEST_ASSERT_FALSE(st.have_band6);
}

// BEHAVIOR: RADIO-PARSE-007
static void test_whitespace_tolerated(void) {
  const char body[] = "  {\n  \"status\" : \"ACTIVE\" ,\n \"teamNumber\" : 42 \n}\t";
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(body, strlen(body), &st));
  TEST_ASSERT_EQUAL_STRING("ACTIVE", st.status);
  TEST_ASSERT_EQUAL_INT32(42, st.team_number);
}

// A field this firmware doesn't know (or a secret it must never surface)
// must be skipped without corrupting the fields around it.
// BEHAVIOR: RADIO-PARSE-008
static void test_unknown_and_secret_fields_skipped(void) {
  const char body[] =
      "{\"futureField\":{\"a\":[1,2,{\"b\":true}]},\"hashedWpaKey\":\"SECRET\","
      "\"status\":\"ACTIVE\",\"teamNumber\":7}";
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(body, strlen(body), &st));
  TEST_ASSERT_EQUAL_STRING("ACTIVE", st.status);
  TEST_ASSERT_EQUAL_INT32(7, st.team_number);
}

// A member whose value isn't the type we expect (a renamed/changed field)
// must be consumed whole so the members after it still land on the right
// key -- the classic desync bug in a hand-rolled parser.
// BEHAVIOR: RADIO-PARSE-009
static void test_wrong_typed_field_does_not_desync(void) {
  const char body[] = "{\"signalDbm\":\"not-a-number\",\"status\":\"ACTIVE\",\"teamNumber\":99}";
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(body, strlen(body), &st));
  TEST_ASSERT_FALSE(st.band24.have_signal_dbm);  // (band24 absent here anyway)
  TEST_ASSERT_EQUAL_STRING("ACTIVE", st.status);
  TEST_ASSERT_EQUAL_INT32(99, st.team_number);
}

// An integer field that is out of range for int32 saturates instead of converting undefined (found by the fuzzer,
// tests/fuzz/fuzz_hub_radio.c: "teamNumber":166666666666666666618).
static void test_a_number_too_large_for_an_int_saturates(void) {
  const char big[] = "{\"status\":\"ACTIVE\",\"teamNumber\":166666666666666666618}";
  const char small[] = "{\"status\":\"ACTIVE\",\"teamNumber\":-1e30}";
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(big, strlen(big), &st));
  TEST_ASSERT_EQUAL_INT32(INT32_MAX, st.team_number);
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(small, strlen(small), &st));
  TEST_ASSERT_EQUAL_INT32(INT32_MIN, st.team_number);
}

// BEHAVIOR: RADIO-PARSE-010
static void test_wrong_typed_field_inside_band(void) {
  const char body[] =
      "{\"networkStatus24\":{\"isLinked\":\"yes\",\"signalDbm\":-55,\"ssid\":\"X\"}}";
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(body, strlen(body), &st));
  TEST_ASSERT_TRUE(st.have_band24);
  TEST_ASSERT_FALSE(st.band24.have_is_linked);         // wrong type: not captured
  TEST_ASSERT_EQUAL_INT32(-55, st.band24.signal_dbm);  // but the next field is fine
  TEST_ASSERT_EQUAL_STRING("X", st.band24.ssid);
}

// BEHAVIOR: RADIO-PARSE-011
static void test_truncated_body_is_incomplete(void) {
  radio_status_t st;
  // Cut the real body off in the middle of a string value.
  const size_t cut = 120;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_INCOMPLETE, radio_status_parse(kRealBody, cut, &st));
}

// BEHAVIOR: RADIO-PARSE-012
// A body cut off inside a literal, with other bytes after it: the parser must judge only the len
// bytes it was given. It used to compare all five characters of "false" when four were left.
static void test_a_body_cut_inside_a_literal_is_incomplete_and_reads_no_further(void) {
  radio_status_t st;
  const char *const bodies[] = {"{\"d\":tru", "{\"d\":fals", "{\"d\":nul"};
  for (const char *body : bodies) {
    char buffer[32];
    snprintf(buffer, sizeof(buffer), "%sXXXXXX", body);
    TEST_ASSERT_EQUAL_INT_MESSAGE(RADIO_STATUS_PARSE_INCOMPLETE,
                                  radio_status_parse(buffer, strlen(body), &st), body);
  }
}

static void test_truncated_mid_object_is_incomplete(void) {
  radio_status_t st;
  const char body[] = "{\"status\":\"ACTIVE\",\"networkStatus24\":{\"ssid\":\"abc";
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_INCOMPLETE, radio_status_parse(body, strlen(body), &st));
}

static void test_a_truncated_object_with_complete_leading_fields_is_usable(void) {
  radio_status_t st;
  const char body[] = "{\"status\":\"ACTIVE\",\"version\":\"VH-109_2.0.1\",\"future\":\"xxxxxxxx";
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_INCOMPLETE, radio_status_parse(body, strlen(body), &st));
  TEST_ASSERT_TRUE(radio_status_usable_when_truncated(&st));
  TEST_ASSERT_EQUAL_STRING("ACTIVE", st.status);
  TEST_ASSERT_EQUAL_STRING("VH-109_2.0.1", st.version);
}

static void test_a_truncated_object_before_the_status_is_not_usable(void) {
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_INCOMPLETE, radio_status_parse(kRealBody, 120, &st));
  TEST_ASSERT_FALSE(radio_status_usable_when_truncated(&st));
  TEST_ASSERT_FALSE(radio_status_usable_when_truncated(NULL));
}

// BEHAVIOR: RADIO-PARSE-013
static void test_malformed_is_error(void) {
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_ERROR, radio_status_parse("{bad}", 5, &st));
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_ERROR, radio_status_parse("[1,2]", 5, &st));
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_ERROR, radio_status_parse("nope", 4, &st));
}

// BEHAVIOR: RADIO-PARSE-017
static void test_deeply_nested_unknown_values_are_error_not_crash(void) {
  // A hostile body nests far deeper than the 4 KB stack could recurse.
  static char body[1536];
  const char *kinds[] = {"[", "{\"a\":"};
  for (int k = 0; k < 2; ++k) {
    const size_t unit = strlen(kinds[k]);
    for (int where = 0; where < 3; ++where) {
      // where 0: nested under an unknown top-level key; 1: under an unknown
      // key inside a band; 2: as the band value itself.
      const char *pre[] = {"{\"x\":", "{\"networkStatus24\":{\"x\":", "{\"networkStatus24\":"};
      size_t n = 0;
      n += (size_t)snprintf(body + n, sizeof(body) - n, "%s", pre[where]);
      for (size_t i = 0; i < 1400 / unit && n + unit < sizeof(body); ++i) {
        memcpy(body + n, kinds[k], unit);
        n += unit;
      }
      body[n] = 0;
      radio_status_t st;
      TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_ERROR, radio_status_parse(body, n, &st));
    }
  }
}

// BEHAVIOR: RADIO-PARSE-018
static void test_modest_nesting_in_unknown_values_still_parses(void) {
  radio_status_t st;
  const char body[] = "{\"x\":[[{\"a\":[1]}]],\"status\":\"ACTIVE\"}";
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(body, strlen(body), &st));
  TEST_ASSERT_EQUAL_STRING("ACTIVE", st.status);
}

// BEHAVIOR: RADIO-PARSE-014
static void test_empty_input_is_incomplete(void) {
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_INCOMPLETE, radio_status_parse("", 0, &st));
}

// BEHAVIOR: RADIO-PARSE-015
static void test_string_longer_than_buffer_truncates_not_fails(void) {
  char long_ssid[200];
  memset(long_ssid, 'A', sizeof(long_ssid) - 1);
  long_ssid[sizeof(long_ssid) - 1] = '\0';
  char body[300];
  snprintf(body, sizeof(body), "{\"networkStatus24\":{\"ssid\":\"%s\"}}", long_ssid);
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(body, strlen(body), &st));
  TEST_ASSERT_TRUE(st.band24.have_ssid);
  TEST_ASSERT_EQUAL_UINT(RADIO_STATUS_STRING_MAX - 1, strlen(st.band24.ssid));
}

// BEHAVIOR: RADIO-PARSE-016
static void test_escape_sequences_decoded(void) {
  const char body[] = "{\"status\":\"A\\\"B\",\"version\":\"x\\ty\"}";
  radio_status_t st;
  TEST_ASSERT_EQUAL_INT(RADIO_STATUS_PARSE_OK, radio_status_parse(body, strlen(body), &st));
  TEST_ASSERT_EQUAL_STRING("A\"B", st.status);
  TEST_ASSERT_EQUAL_STRING("x\ty", st.version);
}

// --- address derivation -----------------------------------------------------

// BEHAVIOR: RADIO-ADDR-001
static void test_derive_from_eth0(void) {
  char ip[16];
  TEST_ASSERT_TRUE(radio_derive_ip_from_eth0("10.12.34.2", ip, sizeof(ip)));
  TEST_ASSERT_EQUAL_STRING("10.12.34.1", ip);
}

// BEHAVIOR: RADIO-ADDR-001
static void test_derive_team_118(void) {
  char ip[16];
  TEST_ASSERT_TRUE(radio_derive_ip_from_eth0("10.0.118.2", ip, sizeof(ip)));
  TEST_ASSERT_EQUAL_STRING("10.0.118.1", ip);
}

// BEHAVIOR: RADIO-ADDR-002
static void test_derive_rejects_non_frc_segment(void) {
  char ip[16];
  TEST_ASSERT_FALSE(radio_derive_ip_from_eth0("172.30.0.1", ip, sizeof(ip)));
  TEST_ASSERT_FALSE(radio_derive_ip_from_eth0("192.168.7.1", ip, sizeof(ip)));
}

// BEHAVIOR: RADIO-ADDR-003
static void test_derive_rejects_malformed(void) {
  char ip[16];
  TEST_ASSERT_FALSE(radio_derive_ip_from_eth0("10.12.34", ip, sizeof(ip)));
  TEST_ASSERT_FALSE(radio_derive_ip_from_eth0("10.12.34.2.5", ip, sizeof(ip)));
  TEST_ASSERT_FALSE(radio_derive_ip_from_eth0("10.12.34.2x", ip, sizeof(ip)));
  TEST_ASSERT_FALSE(radio_derive_ip_from_eth0("", ip, sizeof(ip)));
  TEST_ASSERT_FALSE(radio_derive_ip_from_eth0(NULL, ip, sizeof(ip)));
}

// BEHAVIOR: RADIO-ADDR-004
static void test_derive_rejects_too_small_buffer(void) {
  char ip[4];
  TEST_ASSERT_FALSE(radio_derive_ip_from_eth0("10.12.34.2", ip, sizeof(ip)));
}

// --- active-band tiebreak ---------------------------------------------------
//
// Builds a radio_status_t directly (bypassing the parser) so each case
// states its band states explicitly rather than via JSON string literals.

static radio_status_t band_fixture(bool have24, bool linked24, bool have6, bool linked6) {
  radio_status_t st;
  radio_status_parse_reset(&st);
  st.have_band24 = have24;
  st.band24.have_is_linked = have24;
  st.band24.is_linked = linked24;
  st.have_band6 = have6;
  st.band6.have_is_linked = have6;
  st.band6.is_linked = linked6;
  return st;
}

// BEHAVIOR: RADIO-BAND-001
static void test_active_band_both_linked_prefers_24(void) {
  radio_status_t st = band_fixture(true, true, true, true);
  TEST_ASSERT_EQUAL_PTR(&st.band24, radio_status_active_band(&st));
  TEST_ASSERT_EQUAL_STRING("2.4GHz", radio_status_active_band_label(&st));
}

// BEHAVIOR: RADIO-BAND-002
static void test_active_band_only_6ghz_linked(void) {
  // 2.4 GHz present and "enabled" (have_is_linked/is_linked both false is
  // this fixture's stand-in for isEnabled-but-not-associated) while 6 GHz
  // is the one actually linked -- 6 GHz must win despite 2.4's normal
  // priority, since isEnabled is never consulted, only isLinked.
  radio_status_t st = band_fixture(true, false, true, true);
  TEST_ASSERT_EQUAL_PTR(&st.band6, radio_status_active_band(&st));
  TEST_ASSERT_EQUAL_STRING("6GHz", radio_status_active_band_label(&st));
}

// BEHAVIOR: RADIO-BAND-003
static void test_active_band_only_24_linked(void) {
  radio_status_t st = band_fixture(true, true, true, false);
  TEST_ASSERT_EQUAL_PTR(&st.band24, radio_status_active_band(&st));
  TEST_ASSERT_EQUAL_STRING("2.4GHz", radio_status_active_band_label(&st));
}

// BEHAVIOR: RADIO-BAND-004
static void test_active_band_neither_linked_falls_back_to_24(void) {
  radio_status_t st = band_fixture(true, false, true, false);
  TEST_ASSERT_EQUAL_PTR(&st.band24, radio_status_active_band(&st));
  TEST_ASSERT_EQUAL_STRING("none", radio_status_active_band_label(&st));
}

// BEHAVIOR: RADIO-BAND-005
static void test_active_band_neither_linked_no_24_falls_back_to_6(void) {
  radio_status_t st = band_fixture(false, false, true, false);
  TEST_ASSERT_EQUAL_PTR(&st.band6, radio_status_active_band(&st));
  TEST_ASSERT_EQUAL_STRING("none", radio_status_active_band_label(&st));
}

// BEHAVIOR: RADIO-BAND-006
static void test_active_band_neither_band_present(void) {
  radio_status_t st = band_fixture(false, false, false, false);
  TEST_ASSERT_NULL(radio_status_active_band(&st));
  TEST_ASSERT_EQUAL_STRING("none", radio_status_active_band_label(&st));
}

// BEHAVIOR: RADIO-BAND-007
static void test_active_band_null_status_is_safe(void) {
  TEST_ASSERT_NULL(radio_status_active_band(NULL));
  TEST_ASSERT_EQUAL_STRING("none", radio_status_active_band_label(NULL));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_real_body_top_level_fields);
  RUN_TEST(test_real_body_band24);
  RUN_TEST(test_a_number_too_large_for_an_int_saturates);
  RUN_TEST(test_real_body_band6_present);
  RUN_TEST(test_linked_band_numeric_fields);
  RUN_TEST(test_bandwidth_on_both_bands);
  RUN_TEST(test_empty_object_is_ok_with_nothing_present);
  RUN_TEST(test_whitespace_tolerated);
  RUN_TEST(test_unknown_and_secret_fields_skipped);
  RUN_TEST(test_wrong_typed_field_does_not_desync);
  RUN_TEST(test_wrong_typed_field_inside_band);
  RUN_TEST(test_truncated_body_is_incomplete);
  RUN_TEST(test_truncated_mid_object_is_incomplete);
  RUN_TEST(test_a_body_cut_inside_a_literal_is_incomplete_and_reads_no_further);
  RUN_TEST(test_a_truncated_object_with_complete_leading_fields_is_usable);
  RUN_TEST(test_a_truncated_object_before_the_status_is_not_usable);
  RUN_TEST(test_malformed_is_error);
  RUN_TEST(test_empty_input_is_incomplete);
  RUN_TEST(test_deeply_nested_unknown_values_are_error_not_crash);
  RUN_TEST(test_modest_nesting_in_unknown_values_still_parses);
  RUN_TEST(test_string_longer_than_buffer_truncates_not_fails);
  RUN_TEST(test_escape_sequences_decoded);
  RUN_TEST(test_derive_from_eth0);
  RUN_TEST(test_derive_team_118);
  RUN_TEST(test_derive_rejects_non_frc_segment);
  RUN_TEST(test_derive_rejects_malformed);
  RUN_TEST(test_derive_rejects_too_small_buffer);
  RUN_TEST(test_active_band_both_linked_prefers_24);
  RUN_TEST(test_active_band_only_6ghz_linked);
  RUN_TEST(test_active_band_only_24_linked);
  RUN_TEST(test_active_band_neither_linked_falls_back_to_24);
  RUN_TEST(test_active_band_neither_linked_no_24_falls_back_to_6);
  RUN_TEST(test_active_band_neither_band_present);
  RUN_TEST(test_active_band_null_status_is_safe);
  return UNITY_END();
}
