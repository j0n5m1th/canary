// Correctness tests for camera/camera_pages.cpp: discovering WPILib
// CameraServer cameras from "/CameraPublisher/<name>/streams" (a
// "string[]" topic -- see camera_discovery_parser.h), mirroring a
// resolved URL into a synthetic local topic NT4CameraStream's widget
// subscribes to like any other, and registering one page per camera with
// page_manager.
//
// Links the REAL camera_pages.cpp against the REAL nt4_topics.c table via
// tests/pages/fake_nt4_topic_table.cpp -- same shape as test_page_loader.cpp.

#include "camera_pages.h"

#include <cstdio>
#include <cstring>

#include "nt4/networktables_ws.h"
#include "pages/page_registry.h"
#include "pages/swipe_tiers.h"
#include "nt4_subscriptions.h"
#include "nt4_topics.h"

extern "C" {
#include "unity.h"
}

// C++-linked counter from fake_nt4_topic_table.cpp (sits outside its
// extern "C" block, next to the page_manager stub it backs).
int bench_camera_register_count(void);
extern "C" {
void fake_nt4_set_server_ip(const char *ip);
void fake_nt4_reset_string_array_read_counters(void);
unsigned int fake_nt4_string_array_count_ref_calls(void);
unsigned int fake_nt4_string_array_element_ref_calls(void);
}

namespace {

uint32_t s_next_id = 1;

// Publishes name as a "string[]" topic packed from elements[0..count).
void publish_streams(const char *name, const char *const *elements, size_t count) {
  nt4_topics_announce(s_next_id, name, "string[]");
  uint8_t packed[NT4_STRING_ARRAY_VALUE_MAX];
  size_t offset = 0;
  for (size_t i = 0; i < count; ++i) {
    const size_t len = strlen(elements[i]);
    memcpy(packed + offset, elements[i], len + 1);
    offset += len + 1;
  }
  TEST_ASSERT_TRUE(nt4_topics_set_string_array(s_next_id, packed, offset, count));
  ++s_next_id;
}

// Re-publishes the same topic name's value (a new server id, matching how
// a re-announce/republish is simulated elsewhere in this test suite) --
// used to change an already-discovered camera's URL without any NEW topic
// ever being announced under a different name.
void republish_streams(const char *name, const char *const *elements, size_t count) {
  publish_streams(name, elements, count);
}

size_t registered_count() {
  size_t count = 0;
  camera_pages_get(&count);
  return count;
}

const PageDescriptor *find_registered(const char *key) {
  size_t count = 0;
  const PageDescriptor *pages = camera_pages_get(&count);
  for (size_t i = 0; i < count; ++i) {
    if (strcmp(pages[i].key, key) == 0) {
      return &pages[i];
    }
  }
  return nullptr;
}

}  // namespace

void setUp(void) {
  nt4_topics_reset();
  nt4_subscriptions_reset();  // the fake's subscribe is backed by the real set
  fake_nt4_set_server_ip("");
  fake_nt4_reset_string_array_read_counters();
  s_next_id = 1;
  // What page_manager_init() does at boot: the built-in tier is what a camera key may not take.
  swipe_tiers_set(kSwipeTierBuiltin, kBuiltinPages, kBuiltinPageCount);
  camera_pages_init();
}

void tearDown(void) {}

// BEHAVIOR: CAM-DISC-001, CAM-DISC-007
static void test_camera_with_mjpg_stream_is_discovered_and_registered(void) {
  const char *elements[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", elements, 1);

  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t(1, registered_count());
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_array_count_ref_calls());
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_array_element_ref_calls());
  for (int i = 0; i < 3; ++i) {
    camera_pages_poll();
  }
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_array_count_ref_calls());
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_array_element_ref_calls());

  const PageDescriptor *page = find_registered("Cam:Cam0");
  TEST_ASSERT_NOT_NULL(page);
  TEST_ASSERT_EQUAL_UINT8(1, page->widget_count);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(WidgetType::kCameraStream),
                        static_cast<int>(page->widgets[0].type));

  // The widget reads the resolved URL straight from the discovery module (no topic, nothing mirrored).
  TEST_ASSERT_NULL(page->widgets[0].topic);
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.2:1181/?action=stream", page->widgets[0].live_text);
}

// BEHAVIOR: CAM-DISC-002
static void test_camera_with_no_mjpg_entry_stays_unregistered(void) {
  const char *elements[] = {"usb:0"};
  publish_streams("/CameraPublisher/Cam0/streams", elements, 1);

  camera_pages_poll();
  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t(0, registered_count());
}

// BEHAVIOR: CAM-DISC-004
static void test_camera_url_change_updates_mirror_without_reregistering(void) {
  const char *first[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", first, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(1, registered_count());
  const int registrations_after_first = bench_camera_register_count();
  const uint32_t revision_before_republish = nt4_revision();

  // The camera restarts on a different port -- same topic name, a fresh
  // value, no new topic ever announced.
  const char *second[] = {"mjpg:http://10.0.0.2:1182/?action=stream"};
  republish_streams("/CameraPublisher/Cam0/streams", second, 1);
  TEST_ASSERT_EQUAL_UINT32(revision_before_republish, nt4_revision());
  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t_MESSAGE(1, registered_count(),
                                   "camera was re-registered as a duplicate");
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_string_array_count_ref_calls());
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_string_array_element_ref_calls());
  const PageDescriptor *page = find_registered("Cam:Cam0");
  TEST_ASSERT_NOT_NULL(page);
  const char *url = page->widgets[0].live_text;
  TEST_ASSERT_EQUAL_STRING_MESSAGE("http://10.0.0.2:1182/?action=stream", url,
                                   "the widget's URL did not follow the camera's new URL");
  // page_manager doesn't need telling again for a value-only change.
  TEST_ASSERT_EQUAL_INT(registrations_after_first, bench_camera_register_count());
}

// Regression test for a real bug found testing against a live Systemcore:
// its own Limelight service publishes the SAME mjpg port on FOUR
// interfaces (usb0/usb1/usb2/wlan0), in an order where the first one
// (usb0) is NOT reachable from this board (a different subnet than the
// board's own usb2 link). Picking blindly by array order silently chose
// that unreachable address. camera_pages.cpp must prefer the entry whose
// host matches nt4_server_ip() -- here faked to the board's actual link,
// 192.168.7.2 (see fake_nt4_set_server_ip()).
// BEHAVIOR: CAM-DISC-003
static void test_camera_prefers_url_matching_nt4_server_ip(void) {
  fake_nt4_set_server_ip("192.168.7.2");
  const char *elements[] = {
      "whep:http://172.27.0.1:5817/whep",  "whep:http://172.26.0.1:5817/whep",
      "whep:http://192.168.7.2:5817/whep", "whep:http://172.30.0.1:5817/whep",
      "mjpg:http://172.27.0.1:5819",       "mjpg:http://172.26.0.1:5819",
      "mjpg:http://192.168.7.2:5819",      "mjpg:http://172.30.0.1:5819",
  };
  publish_streams("/CameraPublisher/limelightsc1/streams", elements, 8);

  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t(1, registered_count());
  const PageDescriptor *page = find_registered("Cam:limelightsc1");
  TEST_ASSERT_NOT_NULL(page);
  const char *url = page->widgets[0].live_text;
  TEST_ASSERT_EQUAL_STRING_MESSAGE(
      "http://192.168.7.2:5819", url,
      "picked an mjpg: entry other than the one matching nt4_server_ip()");
}

// BEHAVIOR: CAM-DISC-007
static void test_two_cameras_both_discovered(void) {
  const char *a[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  const char *b[] = {"mjpg:http://10.0.0.3:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", a, 1);
  publish_streams("/CameraPublisher/Cam1/streams", b, 1);

  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t(2, registered_count());
  TEST_ASSERT_NOT_NULL(find_registered("Cam:Cam0"));
  TEST_ASSERT_NOT_NULL(find_registered("Cam:Cam1"));
}

// A camera that was discovered and registered, then loses its mjpg: entry
// (unplugged from the robot -- CameraServer republishes streams[] without
// it; NT4 never deletes the topic itself, so a value with no mjpg: entry
// is the only signal there is), must have its page removed.
// BEHAVIOR: CAM-DISC-008
static void test_camera_losing_its_stream_is_unregistered(void) {
  const char *live[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", live, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(1, registered_count());

  // Robot republishes the same topic with the camera gone from the list.
  const char *gone[] = {"usb:0"};
  republish_streams("/CameraPublisher/Cam0/streams", gone, 1);
  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t_MESSAGE(0, registered_count(), "vanished camera kept its page");
  TEST_ASSERT_NULL(find_registered("Cam:Cam0"));
}

// Same, with an empty array -- CameraServer can republish zero streams.
// BEHAVIOR: CAM-DISC-008
static void test_camera_with_streams_emptied_is_unregistered(void) {
  const char *live[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", live, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(1, registered_count());

  republish_streams("/CameraPublisher/Cam0/streams", nullptr, 0);
  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t(0, registered_count());
}

// Hot-plug round trip: a camera that comes back republishes under the
// SAME topic name with no new announce (nt4_revision() never moves), so
// the expired slot must still be tracked and re-register itself when an
// mjpg: entry returns -- including with the same URL it had before it
// went away, which is why expiry clears its cached last_url.
// BEHAVIOR: CAM-DISC-009
static void test_camera_returning_re_registers_even_with_same_url(void) {
  const char *live[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", live, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(1, registered_count());

  const char *gone[] = {"usb:0"};
  republish_streams("/CameraPublisher/Cam0/streams", gone, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(0, registered_count());

  // Plugged back in: identical URL republished, no new topic announced.
  republish_streams("/CameraPublisher/Cam0/streams", live, 1);
  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t_MESSAGE(1, registered_count(), "returning camera never re-registered");
  const PageDescriptor *page = find_registered("Cam:Cam0");
  TEST_ASSERT_NOT_NULL(page);
  const char *url = page->widgets[0].live_text;
  TEST_ASSERT_EQUAL_STRING("http://10.0.0.2:1181/?action=stream", url);
}

// Expiry must be per-camera: one camera vanishing can't take another's
// page with it, and the surviving camera's registration must not churn.
// BEHAVIOR: CAM-DISC-010
static void test_expiry_of_one_camera_leaves_the_other_registered(void) {
  const char *a[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  const char *b[] = {"mjpg:http://10.0.0.3:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", a, 1);
  publish_streams("/CameraPublisher/Cam1/streams", b, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(2, registered_count());

  const char *gone[] = {"usb:0"};
  republish_streams("/CameraPublisher/Cam0/streams", gone, 1);
  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t(1, registered_count());
  TEST_ASSERT_NULL(find_registered("Cam:Cam0"));
  TEST_ASSERT_NOT_NULL(find_registered("Cam:Cam1"));
}

// A camera that was NEVER registered (its streams[] never had an mjpg:
// entry) must not count as expiring -- it has no page to remove, and the
// registration count must not churn on every poll.
// BEHAVIOR: CAM-DISC-002
static void test_never_registered_camera_stays_pending_not_expired(void) {
  const char *elements[] = {"usb:0"};
  publish_streams("/CameraPublisher/Cam0/streams", elements, 1);
  for (int i = 0; i < 5; ++i) {
    camera_pages_poll();
  }
  TEST_ASSERT_EQUAL_size_t(0, registered_count());
  const int registrations = bench_camera_register_count();

  // Still no mjpg: entry after a republish -- no registration churn.
  republish_streams("/CameraPublisher/Cam0/streams", elements, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_INT(registrations, bench_camera_register_count());
}

// Evicts name the way a server "unannounce" does. The fake delegates to the
// real table, so this is the real eviction (generation then reads 0). id is
// the server id the topic was last published under (s_next_id - 1 right
// after publish_streams()).
static void evict(uint32_t id, const char *name) {
  TEST_ASSERT_TRUE(nt4_topics_unannounce(id, name));
}

// A registered camera whose streams topic is unannounced (CameraServer shut
// down cleanly) must lose its page, and come back by itself -- with the SAME
// URL -- when the topic is re-announced with a value.
// BEHAVIOR: CAM-DISC-014
static void test_camera_with_evicted_topic_is_unregistered_and_returns(void) {
  const char *live[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", live, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(1, registered_count());

  evict(s_next_id - 1, "/CameraPublisher/Cam0/streams");
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t_MESSAGE(0, registered_count(), "evicted camera kept its page");
  TEST_ASSERT_NULL(find_registered("Cam:Cam0"));

  // Polling again with the topic still gone must not churn.
  const int registrations = bench_camera_register_count();
  camera_pages_poll();
  TEST_ASSERT_EQUAL_INT(registrations, bench_camera_register_count());

  publish_streams("/CameraPublisher/Cam0/streams", live, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t_MESSAGE(1, registered_count(), "returning camera never re-registered");
  TEST_ASSERT_NOT_NULL(find_registered("Cam:Cam0"));
}

// BEHAVIOR: CAM-DISC-014
static void test_eviction_of_one_camera_leaves_the_other_registered(void) {
  const char *a[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  const char *b[] = {"mjpg:http://10.0.0.3:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", a, 1);
  const uint32_t cam0_id = s_next_id - 1;
  publish_streams("/CameraPublisher/Cam1/streams", b, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(2, registered_count());

  evict(cam0_id, "/CameraPublisher/Cam0/streams");
  camera_pages_poll();

  TEST_ASSERT_EQUAL_size_t(1, registered_count());
  TEST_ASSERT_NULL(find_registered("Cam:Cam0"));
  TEST_ASSERT_NOT_NULL(find_registered("Cam:Cam1"));
}

// A never-registered slot (no mjpg: yet) whose topic is evicted stays
// pending, reports no expiry, and registers once a stream appears.
// BEHAVIOR: CAM-DISC-014
static void test_never_registered_camera_with_evicted_topic_stays_pending(void) {
  const char *elements[] = {"usb:0"};
  publish_streams("/CameraPublisher/Cam0/streams", elements, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(0, registered_count());
  const int registrations = bench_camera_register_count();

  evict(s_next_id - 1, "/CameraPublisher/Cam0/streams");
  for (int i = 0; i < 3; ++i) {
    camera_pages_poll();
  }
  TEST_ASSERT_EQUAL_size_t(0, registered_count());
  TEST_ASSERT_EQUAL_INT(registrations, bench_camera_register_count());

  const char *live[] = {"mjpg:http://10.0.0.2:1181/?action=stream"};
  publish_streams("/CameraPublisher/Cam0/streams", live, 1);
  camera_pages_poll();
  TEST_ASSERT_EQUAL_size_t(1, registered_count());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_camera_with_evicted_topic_is_unregistered_and_returns);
  RUN_TEST(test_eviction_of_one_camera_leaves_the_other_registered);
  RUN_TEST(test_never_registered_camera_with_evicted_topic_stays_pending);
  RUN_TEST(test_camera_with_mjpg_stream_is_discovered_and_registered);
  RUN_TEST(test_camera_with_no_mjpg_entry_stays_unregistered);
  RUN_TEST(test_camera_url_change_updates_mirror_without_reregistering);
  RUN_TEST(test_camera_prefers_url_matching_nt4_server_ip);
  RUN_TEST(test_two_cameras_both_discovered);
  RUN_TEST(test_camera_losing_its_stream_is_unregistered);
  RUN_TEST(test_camera_with_streams_emptied_is_unregistered);
  RUN_TEST(test_camera_returning_re_registers_even_with_same_url);
  RUN_TEST(test_expiry_of_one_camera_leaves_the_other_registered);
  RUN_TEST(test_never_registered_camera_stays_pending_not_expired);
  return UNITY_END();
}
