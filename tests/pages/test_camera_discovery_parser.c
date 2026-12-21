// BEHAVIOR: CAM-DISC-003 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "camera_discovery_parser.h"

#include <string.h>

#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

static void test_parses_streams_topic(void) {
  char name[CAMERA_NAME_MAX];
  TEST_ASSERT_TRUE(camera_discovery_parse_streams_topic("/CameraPublisher/USB Camera 0/streams",
                                                        name, sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("USB Camera 0", name);
}

static void test_rejects_sibling_fields(void) {
  char name[CAMERA_NAME_MAX];
  TEST_ASSERT_FALSE(
      camera_discovery_parse_streams_topic("/CameraPublisher/Cam0/source", name, sizeof(name)));
  TEST_ASSERT_FALSE(
      camera_discovery_parse_streams_topic("/CameraPublisher/Cam0/connected", name, sizeof(name)));
}

static void test_rejects_unrelated_topic(void) {
  char name[CAMERA_NAME_MAX];
  TEST_ASSERT_FALSE(
      camera_discovery_parse_streams_topic("/FMSInfo/IsRedAlliance", name, sizeof(name)));
  // Not a "/CameraPublisher/" boundary match -- a sibling name that merely
  // starts with the same characters must not be treated as ours.
  TEST_ASSERT_FALSE(
      camera_discovery_parse_streams_topic("/CameraPublisherFoo/Bar/streams", name, sizeof(name)));
}

static void test_rejects_deeper_path(void) {
  char name[CAMERA_NAME_MAX];
  TEST_ASSERT_FALSE(camera_discovery_parse_streams_topic("/CameraPublisher/Cam0/extra/streams",
                                                         name, sizeof(name)));
}

static void test_rejects_empty_name(void) {
  char name[CAMERA_NAME_MAX];
  TEST_ASSERT_FALSE(
      camera_discovery_parse_streams_topic("/CameraPublisher//streams", name, sizeof(name)));
}

static void test_rejects_name_too_long_for_output(void) {
  char name[4];  // "Cam0" (4 chars) + NUL needs 5
  TEST_ASSERT_FALSE(
      camera_discovery_parse_streams_topic("/CameraPublisher/Cam0/streams", name, sizeof(name)));
}

static void test_shortens_photonvision_names(void) {
  char name[CAMERA_NAME_MAX];
  // The Input (raw camera) stream is skipped; only the Output one gets a page.
  TEST_ASSERT_FALSE(camera_discovery_parse_streams_topic(
      "/CameraPublisher/photonvision_Port_1181_Input_MJPEG_Server/streams", name, sizeof(name)));
  TEST_ASSERT_TRUE(camera_discovery_parse_streams_topic(
      "/CameraPublisher/photonvision_Port_1182_Output_MJPEG_Server/streams", name, sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("photonvision_1182_Out", name);
  // A long hostname is cut so the result still fits a page key.
  TEST_ASSERT_TRUE(camera_discovery_parse_streams_topic(
      "/CameraPublisher/a-very-long-coprocessor-name_Port_1183_Output_MJPEG_Server/streams", name,
      sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("a-very-long-copr_1183_Out", name);
}

static void test_photonvision_lookalikes_are_not_shortened(void) {
  char name[CAMERA_NAME_MAX];
  TEST_ASSERT_FALSE(camera_discovery_parse_streams_topic(
      "/CameraPublisher/photonvision_Port_1181_Other_MJPEG_Server/streams", name, sizeof(name)));
  TEST_ASSERT_FALSE(camera_discovery_parse_streams_topic(
      "/CameraPublisher/photonvision_Port__Input_MJPEG_Server/streams", name, sizeof(name)));
  TEST_ASSERT_FALSE(camera_discovery_parse_streams_topic(
      "/CameraPublisher/_Port_1181_Input_MJPEG_Server/streams", name, sizeof(name)));
}

static void test_pick_stream_url_finds_first_mjpg_entry(void) {
  const char *elements[] = {"usb:0", "mjpg:http://10.0.0.2:1181/?action=stream"};
  char url[64];
  TEST_ASSERT_TRUE(camera_discovery_pick_stream_url(elements, 2, NULL, url, sizeof(url)));
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.2:1181/?action=stream", url);
}

static void test_pick_stream_url_no_mjpg_entry_fails(void) {
  const char *elements[] = {"usb:0"};
  char url[64];
  TEST_ASSERT_FALSE(camera_discovery_pick_stream_url(elements, 1, NULL, url, sizeof(url)));
}

static void test_pick_stream_url_empty_array_fails(void) {
  char url[64];
  TEST_ASSERT_FALSE(camera_discovery_pick_stream_url(NULL, 0, NULL, url, sizeof(url)));
}

static void test_pick_stream_url_output_too_small_fails(void) {
  const char *elements[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  char url[8];
  TEST_ASSERT_FALSE(camera_discovery_pick_stream_url(elements, 1, NULL, url, sizeof(url)));
}

// The real shape this was written for: a multi-homed publisher (a
// Systemcore's own Limelight service, captured live) lists the same MJPEG
// port on several interfaces. Only the one matching this board's actual
// NT4 server address is reachable -- picking blindly by array order chose
// an unreachable one (usb0, on a completely different subnet than the
// board's own usb2 link) until this preference was added.
static void test_pick_stream_url_prefers_preferred_host(void) {
  const char *elements[] = {
      "mjpg:http://172.27.0.1:5819",
      "mjpg:http://172.26.0.1:5819",
      "mjpg:http://192.168.7.2:5819",
      "mjpg:http://172.30.0.1:5819",
  };
  char url[64];
  TEST_ASSERT_TRUE(camera_discovery_pick_stream_url(elements, 4, "192.168.7.2", url, sizeof(url)));
  TEST_ASSERT_EQUAL_STRING("http://192.168.7.2:5819", url);
}

// preferred_host must match the URL's host exactly, not as a string
// prefix -- "10.0.0.2" choosing "10.0.0.20" instead of the real match
// later in the array would silently reach the wrong device.
static void test_pick_stream_url_preferred_host_does_not_prefix_match(void) {
  const char *elements[] = {"mjpg:http://10.0.0.20:1181", "mjpg:http://10.0.0.2:1181"};
  char url[64];
  TEST_ASSERT_TRUE(camera_discovery_pick_stream_url(elements, 2, "10.0.0.2", url, sizeof(url)));
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.2:1181", url);
}

// No element matches preferred_host (e.g. it's stale, or this board
// reached the server through an address the publisher didn't list) --
// falls back to the first "mjpg:" entry rather than treating the camera
// as unresolved forever.
static void test_pick_stream_url_falls_back_when_preferred_host_not_found(void) {
  const char *elements[] = {"mjpg:http://172.27.0.1:5819", "mjpg:http://172.26.0.1:5819"};
  char url[64];
  TEST_ASSERT_TRUE(camera_discovery_pick_stream_url(elements, 2, "10.9.9.9", url, sizeof(url)));
  TEST_ASSERT_EQUAL_STRING("http://172.27.0.1:5819", url);
}

static void test_pick_stream_url_empty_preferred_host_uses_fallback(void) {
  const char *elements[] = {"mjpg:http://172.27.0.1:5819"};
  char url[64];
  TEST_ASSERT_TRUE(camera_discovery_pick_stream_url(elements, 1, "", url, sizeof(url)));
  TEST_ASSERT_EQUAL_STRING("http://172.27.0.1:5819", url);
}

static void test_page_key_has_expected_prefix(void) {
  char key[CAMERA_PAGE_KEY_MAX];
  camera_discovery_page_key("Cam0", key, sizeof(key));
  TEST_ASSERT_EQUAL_STRING("Cam:Cam0", key);
}

static void test_page_key_truncates_to_fit(void) {
  char key[8];  // "Cam:" (4) + up to 3 chars + NUL
  camera_discovery_page_key("VeryLongCameraName", key, sizeof(key));
  TEST_ASSERT_EQUAL_size_t(7, strlen(key));  // snprintf always NUL-terminates within out_size
  TEST_ASSERT_EQUAL_STRING("Cam:Ver", key);
}

static void pick(const char *entry, bool expect, const char *host) {
  char url[160];
  const char *elements[] = {entry};
  TEST_ASSERT_EQUAL_MESSAGE(
      expect, camera_discovery_pick_stream_url(elements, 1, host, url, sizeof(url)), entry);
}

static void test_pick_rejects_crlf_and_space_in_path_or_host(void) {
  pick("mjpg:http://10.0.0.2:1181/a\r\nX-Evil: 1", false, NULL);
  pick("mjpg:http://10.0.0.2:1181/a\nGET /x", false, NULL);
  pick("mjpg:http://10.0.0.2:1181/a b", false, NULL);
  pick("mjpg:http://10.0.0.2 :1181/", false, NULL);
  pick("mjpg:http://10.0.0.2\r\n/", false, "10.0.0.2");
  pick("mjpg:http://10.0.0.2:1181/a\x7f", false, NULL);
  pick("mjpg:http://10.0.0.2:1181/a\tb", false, NULL);
}

static void test_pick_rejects_public_and_non_literal_hosts(void) {
  pick("mjpg:http://8.8.8.8:1181/", false, NULL);
  pick("mjpg:http://172.32.0.1:1181/", false, NULL);
  pick("mjpg:http://172.15.0.1:1181/", false, NULL);
  pick("mjpg:http://192.169.0.1/", false, NULL);
  pick("mjpg:http://169.253.0.1/", false, NULL);
  pick("mjpg:http://256.0.0.1/", false, NULL);
  pick("mjpg:http://10.0.0/", false, NULL);
  pick("mjpg:http://0xA.0.0.1/", false, NULL);
  pick("mjpg:http://10.0.0.1.evil.com/", false, NULL);
  pick("mjpg:http://limelight.local:5800/", false, NULL);
  pick("mjpg:http://10.0.0.1@8.8.8.8/", false, NULL);
  pick("mjpg:https://10.0.0.2/", false, NULL);
}

static void test_pick_accepts_private_literals(void) {
  pick("mjpg:http://10.12.34.11:1181/?action=stream", true, NULL);
  pick("mjpg:http://172.16.0.1:5819", true, NULL);
  pick("mjpg:http://172.31.255.1:5819", true, NULL);
  pick("mjpg:http://192.168.7.2:5819", true, NULL);
  pick("mjpg:http://169.254.1.1/", true, NULL);
  pick("mjpg:http://127.0.0.1:1181/", true, NULL);
}

static void test_pick_skips_unsafe_entry_for_a_safe_one(void) {
  char url[160];
  const char *elements[] = {"mjpg:http://8.8.8.8/", "mjpg:http://10.0.0.2:1181/x"};
  TEST_ASSERT_TRUE(camera_discovery_pick_stream_url(elements, 2, NULL, url, sizeof(url)));
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.2:1181/x", url);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_parses_streams_topic);
  RUN_TEST(test_rejects_sibling_fields);
  RUN_TEST(test_rejects_unrelated_topic);
  RUN_TEST(test_rejects_deeper_path);
  RUN_TEST(test_rejects_empty_name);
  RUN_TEST(test_rejects_name_too_long_for_output);
  RUN_TEST(test_shortens_photonvision_names);
  RUN_TEST(test_photonvision_lookalikes_are_not_shortened);
  RUN_TEST(test_pick_stream_url_finds_first_mjpg_entry);
  RUN_TEST(test_pick_stream_url_no_mjpg_entry_fails);
  RUN_TEST(test_pick_stream_url_empty_array_fails);
  RUN_TEST(test_pick_stream_url_output_too_small_fails);
  RUN_TEST(test_pick_stream_url_prefers_preferred_host);
  RUN_TEST(test_pick_stream_url_preferred_host_does_not_prefix_match);
  RUN_TEST(test_pick_stream_url_falls_back_when_preferred_host_not_found);
  RUN_TEST(test_pick_stream_url_empty_preferred_host_uses_fallback);
  RUN_TEST(test_pick_rejects_crlf_and_space_in_path_or_host);
  RUN_TEST(test_pick_rejects_public_and_non_literal_hosts);
  RUN_TEST(test_pick_accepts_private_literals);
  RUN_TEST(test_pick_skips_unsafe_entry_for_a_safe_one);
  RUN_TEST(test_page_key_has_expected_prefix);
  RUN_TEST(test_page_key_truncates_to_fit);
  return UNITY_END();
}
