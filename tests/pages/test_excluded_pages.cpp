// BEHAVIOR: PAGE-056, NT4-LAYER-002 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)
//
// /Canary/ExcludedPages end to end: a string[] as a server sends it, through the real announce
// parser and binary-frame decoder into the real topic table, read by the real feed and applied by the
// real page manager and Mounted page on a real LVGL display. The rules of the exclusion itself are in
// test_swipe_tiers.cpp; this covers what the screen, the page requests and Status/PageKeys do.

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "canary_nt4/nt4_status_topics.h"
#include "lvgl.h"

#include "board/board_info.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"
#include "pages/excluded_pages_feed.h"
#include "pages/mounted_page.h"
#include "pages/page_loader.h"
#include "pages/page_manager.h"
#include "pages/page_registry.h"
#include "pages/swipe_tiers.h"

#include "fake_nt4_real_table.h"
#include "nt4_announce.h"
#include "nt4_binary_frame.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kScreenWidth = canary_board_info().default_width;
constexpr int32_t kScreenHeight = canary_board_info().default_height;
constexpr uint32_t kExcludedId = 7;
constexpr uint32_t kActivePageId = 8;

std::vector<uint16_t> g_framebuffer;
lv_obj_t *g_screen = nullptr;
uint32_t g_now = 1000;

bool g_package_installed = true;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

uint32_t tick_cb() {
  return static_cast<uint32_t>(g_drive_clock_us / 1000);
}

// One main-loop iteration's page work, in the firmware's order (src/app_loop_ui.cpp).
void poll() {
  g_now += 10;
  g_drive_clock_us = static_cast<uint64_t>(g_now) * 1000;
  page_loader_poll(g_now);
  excluded_pages_feed_poll();
  page_manager_poll();
  lv_timer_handler();
}

void announce(uint32_t id, const char *name, const char *type) {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"announce\",\"params\":{\"name\":\"%s\",\"id\":%lu,\"type\":\"%s\","
           "\"properties\":{}}}]",
           name, (unsigned long)id, type);
  nt4_announce_apply_text(buf);
}

void apply_frame(const std::string &frame) {
  nt4_binary_frame_stats_t stats = {};
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(reinterpret_cast<const uint8_t *>(frame.data()),
                                          frame.size(), &stats));
}

// [id, 0, type, value...], ids below 128.
std::string record(uint32_t id, uint8_t type) {
  return {static_cast<char>(0x94), static_cast<char>(id), static_cast<char>(0x00),
          static_cast<char>(type)};
}

std::string short_string(const std::string &text) {
  return std::string(1, static_cast<char>(0xD9)) + static_cast<char>(text.size()) + text;
}

// What the robot program does: publish the list, then let the board take a main-loop iteration.
void exclude(std::initializer_list<const char *> keys) {
  std::string frame = record(kExcludedId, 20);
  frame += static_cast<char>(0x90 | keys.size());  // fixarray: under 16 entries
  for (const char *key : keys) {
    frame += short_string(key);
  }
  apply_frame(frame);
  poll();
}

void request(const char *key) {
  std::string frame = record(kActivePageId, 4);
  frame += short_string(key);
  apply_frame(frame);
  poll();
}

void add_custom_page(uint32_t id, const char *key, int order) {
  announce(id, (std::string(PAGE_LOADER_TOPIC_PREFIX) + key).c_str(), "json");
  char json[512];
  snprintf(json, sizeof(json),
           "{\"version\":1,\"order\":%d,\"landscape\":{\"grid\":[8,4]},\"portrait\":\"same\","
           "\"widgets\":[{\"type\":\"numeric\",\"topic\":\"/Robot/Speed\",\"label\":\"Speed\","
           "\"decimals\":1,\"landscape\":{\"at\":[0,0],\"size\":[4,1]}}]}",
           order);
  std::string frame = record(id, 4);
  frame += static_cast<char>(0xDA);
  frame += static_cast<char>(strlen(json) >> 8);
  frame += static_cast<char>(strlen(json) & 0xFF);
  frame += json;
  apply_frame(frame);
  poll();
}

const char *active() {
  return page_manager_active_page_key();
}

// The keys Status/PageKeys would be sent with, space separated.
std::string page_keys() {
  uint8_t out[1024];
  uint8_t type = 0;
  const size_t len = nt4_status_topic_value(NT4_STATUS_PAGE_KEYS, out, sizeof(out), &type);
  TEST_ASSERT_TRUE(len >= 3);
  TEST_ASSERT_EQUAL_UINT8(20, type);
  std::string keys;
  size_t pos = 3;
  for (size_t i = 0; i < (static_cast<size_t>(out[1]) << 8 | out[2]); ++i) {
    size_t n = 0;
    if ((out[pos] & 0xE0) == 0xA0) {
      n = out[pos] & 0x1F;
      pos += 1;
    } else {
      TEST_ASSERT_EQUAL_UINT8(0xD9, out[pos]);
      n = out[pos + 1];
      pos += 2;
    }
    if (!keys.empty()) {
      keys += ' ';
    }
    keys.append(reinterpret_cast<const char *>(out + pos), n);
    pos += n;
  }
  return keys;
}

const char *const kAllBuiltins = "Pre-Match FMS Swerve Field Alerts Radio Overview System Factory";

void connect() {
  drive_fake_set_connected(true);
  poll();
}

}  // namespace

// The feed's other input (the real one is in pkg_version_client.cpp, tested in tests/netglue/).
bool pkg_version_client_package_installed() {
  return g_package_installed;
}

void setUp() {
  g_package_installed = true;
  nt4_topics_reset();
  nt4_subscriptions_reset();
  drive_fake_set_connected(false);
  swipe_tiers_set(kSwipeTierCustom, nullptr, 0);
  page_loader_init();
  excluded_pages_feed_reset_for_test();
  page_manager_init(g_screen, kBuiltinPages, kBuiltinPageCount);
  excluded_pages_feed_init();
  poll();
  announce(kExcludedId, NT4_EXCLUDED_PAGES_TOPIC, "string[]");
  announce(kActivePageId, NT4_ACTIVE_PAGE_TOPIC, "string");
}

void tearDown() {
  mounted_page::unmount();
}

// The Board subscribes to the common inputs one by one (docs/adr/0020), so without its own
// subscription the server never sends the list.
static void test_the_board_subscribes_to_the_list(void) {
  TEST_ASSERT_TRUE(nt4_subscriptions_contains(NT4_EXCLUDED_PAGES_TOPIC));
}

// The list is one setting for every board: a list under a board's own prefix is not read, unlike the
// board's own page, accent color and orientation.
static void test_a_list_addressed_to_one_board_is_ignored(void) {
  constexpr uint32_t kOwnId = 9;
  const std::string own = std::string(device_topic(DEVICE_TOPIC_PREFIX)) + "ExcludedPages";
  announce(kOwnId, own.c_str(), "string[]");
  connect();
  exclude({"FMS"});
  // Were it read, a non-empty list of its own would replace the common one and bring FMS back.
  std::string frame = record(kOwnId, 20);
  frame += static_cast<char>(0x91);
  frame += short_string("mjpg:x");  // an element even the camera filter keeps
  apply_frame(frame);
  poll();
  TEST_ASSERT_EQUAL_STRING("Pre-Match Swerve Field Alerts Radio Overview System Factory",
                           page_keys().c_str());
}

static void test_with_no_list_every_built_in_page_is_swipeable(void) {
  connect();
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());
  TEST_ASSERT_EQUAL_STRING(kAllBuiltins, page_keys().c_str());
}

static void test_excluded_pages_leave_the_page_keys_and_the_swipe_order(void) {
  connect();
  exclude({"FMS", "Radio", "Factory"});
  TEST_ASSERT_EQUAL_STRING("Pre-Match Swerve Field Alerts Overview System", page_keys().c_str());
  TEST_ASSERT_EQUAL_STRING("Swerve", swipe_tiers_step("Pre-Match", 1));
  TEST_ASSERT_EQUAL_STRING("System", swipe_tiers_step("Pre-Match", -1));
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());  // the page on screen was not excluded
}

static void test_a_new_list_replaces_the_old_one_and_an_empty_one_restores_everything(void) {
  connect();
  exclude({"FMS", "Radio"});
  exclude({"Swerve"});
  TEST_ASSERT_EQUAL_STRING("Pre-Match FMS Field Alerts Radio Overview System Factory",
                           page_keys().c_str());
  exclude({});
  TEST_ASSERT_EQUAL_STRING(kAllBuiltins, page_keys().c_str());
}

static void test_names_that_are_not_excludable_pages_are_ignored(void) {
  connect();
  exclude({"NoSuchPage", "fms", "diagnostics", "Connecting", "SafeAreaCalib", "Cam:front", ""});
  TEST_ASSERT_EQUAL_STRING(kAllBuiltins, page_keys().c_str());
  TEST_ASSERT_TRUE(page_manager_show_page("diagnostics"));
}

static void test_a_list_received_before_the_connection_is_up_applies_to_the_first_page(void) {
  exclude({"Pre-Match"});
  connect();
  TEST_ASSERT_EQUAL_STRING("FMS", active());
}

static void test_excluding_the_page_on_screen_leaves_it_at_once(void) {
  connect();
  request("Radio");
  TEST_ASSERT_EQUAL_STRING("Radio", active());
  exclude({"Radio"});
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());
  // The request still stands, so the page comes back when it is allowed again (as for any page).
  exclude({});
  TEST_ASSERT_EQUAL_STRING("Radio", active());
}

static void test_an_excluded_default_page_gives_way_to_the_next_built_in(void) {
  connect();
  exclude({"Pre-Match", "FMS"});
  TEST_ASSERT_EQUAL_STRING("Swerve", active());
}

static void test_a_request_for_an_excluded_page_is_not_honored(void) {
  connect();
  exclude({"Radio"});
  request("Radio");
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());
  TEST_ASSERT_FALSE(page_manager_show_page("Radio"));
  request("FMS");
  TEST_ASSERT_EQUAL_STRING("FMS", active());
}

static void test_reconnecting_keeps_the_list(void) {
  connect();
  exclude({"Pre-Match"});
  drive_fake_set_connected(false);
  poll();
  TEST_ASSERT_EQUAL_STRING("Connecting", active());
  connect();
  TEST_ASSERT_EQUAL_STRING("FMS", active());
}

static void test_an_unannounced_list_restores_everything(void) {
  connect();
  exclude({"FMS"});
  char buf[160];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"unannounce\",\"params\":{\"name\":\"%s\",\"id\":%lu}}]",
           NT4_EXCLUDED_PAGES_TOPIC, (unsigned long)kExcludedId);
  nt4_announce_apply_text(buf);
  poll();
  TEST_ASSERT_EQUAL_STRING(kAllBuiltins, page_keys().c_str());
}

static void test_a_value_that_is_not_a_string_array_excludes_nothing(void) {
  connect();
  exclude({"FMS"});
  announce(kExcludedId, NT4_EXCLUDED_PAGES_TOPIC, "string");
  std::string frame = record(kExcludedId, 4);
  frame += short_string("FMS");
  apply_frame(frame);
  poll();
  TEST_ASSERT_EQUAL_STRING(kAllBuiltins, page_keys().c_str());
}

static void test_all_built_ins_can_be_excluded_once_a_custom_page_exists(void) {
  const std::initializer_list<const char *> everything = {
      "Pre-Match", "FMS", "Swerve", "Field", "Alerts", "Radio", "Overview", "System", "Factory"};
  connect();
  exclude(everything);
  // Nothing else to show yet: the default page stays.
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());
  TEST_ASSERT_EQUAL_STRING("Pre-Match", page_keys().c_str());

  add_custom_page(20, "Shot", 0);
  TEST_ASSERT_EQUAL_STRING("Shot", active());
  TEST_ASSERT_EQUAL_STRING("Shot", page_keys().c_str());

  // The only custom page goes away: the default page is back rather than a blank screen.
  std::string frame = record(20, 4);
  frame += short_string("");
  apply_frame(frame);
  poll();
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());
  TEST_ASSERT_EQUAL_STRING("Pre-Match", page_keys().c_str());
}

static void test_leaving_diagnostics_does_not_return_to_a_page_excluded_meanwhile(void) {
  connect();
  request("Radio");
  page_manager_show_diagnostics();
  exclude({"Radio"});
  TEST_ASSERT_EQUAL_STRING("diagnostics", active());  // the held page is not moved
  page_manager_leave_diagnostics();
  poll();
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());
}

// BEHAVIOR: PAGE-057
static void test_radio_is_excluded_until_the_systemcore_package_is_there(void) {
  g_package_installed = false;
  connect();
  TEST_ASSERT_EQUAL_STRING("Pre-Match FMS Swerve Field Alerts Overview System Factory",
                           page_keys().c_str());
  request("Radio");
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());

  g_package_installed = true;  // the standing request is honored
  poll();
  TEST_ASSERT_EQUAL_STRING(kAllBuiltins, page_keys().c_str());
  TEST_ASSERT_EQUAL_STRING("Radio", active());

  g_package_installed = false;
  poll();
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());

  exclude({"FMS"});  // the robot's list adds to it
  TEST_ASSERT_EQUAL_STRING("Pre-Match Swerve Field Alerts Overview System Factory",
                           page_keys().c_str());
}

static void test_excluding_releases_the_left_pages_subscriptions(void) {
  connect();
  const size_t on_default = nt4_subscriptions_count();
  request("Swerve");
  exclude({"Swerve"});
  TEST_ASSERT_EQUAL_STRING("Pre-Match", active());
  TEST_ASSERT_EQUAL_size_t(on_default, nt4_subscriptions_count());
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_display_t *display = lv_display_create(kScreenWidth, kScreenHeight);
  g_framebuffer.resize(static_cast<size_t>(kScreenWidth) * kScreenHeight);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);
  g_screen = lv_screen_active();

  UNITY_BEGIN();
  RUN_TEST(test_the_board_subscribes_to_the_list);
  RUN_TEST(test_a_list_addressed_to_one_board_is_ignored);
  RUN_TEST(test_with_no_list_every_built_in_page_is_swipeable);
  RUN_TEST(test_excluded_pages_leave_the_page_keys_and_the_swipe_order);
  RUN_TEST(test_a_new_list_replaces_the_old_one_and_an_empty_one_restores_everything);
  RUN_TEST(test_names_that_are_not_excludable_pages_are_ignored);
  RUN_TEST(test_a_list_received_before_the_connection_is_up_applies_to_the_first_page);
  RUN_TEST(test_excluding_the_page_on_screen_leaves_it_at_once);
  RUN_TEST(test_an_excluded_default_page_gives_way_to_the_next_built_in);
  RUN_TEST(test_a_request_for_an_excluded_page_is_not_honored);
  RUN_TEST(test_reconnecting_keeps_the_list);
  RUN_TEST(test_an_unannounced_list_restores_everything);
  RUN_TEST(test_a_value_that_is_not_a_string_array_excludes_nothing);
  RUN_TEST(test_all_built_ins_can_be_excluded_once_a_custom_page_exists);
  RUN_TEST(test_leaving_diagnostics_does_not_return_to_a_page_excluded_meanwhile);
  RUN_TEST(test_radio_is_excluded_until_the_systemcore_package_is_there);
  RUN_TEST(test_excluding_releases_the_left_pages_subscriptions);
  return UNITY_END();
}
