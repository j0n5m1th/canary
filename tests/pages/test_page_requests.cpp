// Which page a Board shows when two topics ask (docs/nt4-api.md, "More than one Canary"): the
// common /Canary/ActivePage and the Board's own /Canary/Devices/<id>/ActivePage. The REAL page
// manager, fed through the real announce parser and binary-frame decoder into the real topic table,
// with server timestamps on every value: the newest non-empty request wins, whatever order the
// server sends them in, and keeps winning across a reconnect.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "lvgl.h"

#include "board/board_info.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"
#include "pages/page_manager.h"
#include "pages/page_request.h"
#include "pages/page_registry.h"

#include "fake_nt4_real_table.h"
#include "nt4_announce.h"
#include "nt4_binary_frame.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kScreenWidth = canary_board_info().default_width;
constexpr int32_t kScreenHeight = canary_board_info().default_height;

std::vector<uint16_t> g_framebuffer;
lv_obj_t *g_screen = nullptr;
uint32_t g_common_id = 0;
uint32_t g_device_id = 0;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

uint32_t tick_cb() {
  return static_cast<uint32_t>(g_drive_clock_us / 1000);
}

void poll() {
  g_drive_clock_us += 10000;
  page_manager_poll();
  lv_timer_handler();
}

void announce(uint32_t id, const char *name) {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"announce\",\"params\":{\"name\":\"%s\",\"id\":%lu,\"type\":\"string\","
           "\"properties\":{}}}]",
           name, (unsigned long)id);
  nt4_announce_apply_text(buf);
}

// Both requests, as a session announces them: new ids each time.
void announce_requests(uint32_t first_id) {
  g_common_id = first_id;
  g_device_id = first_id + 1;
  announce(g_common_id, NT4_ACTIVE_PAGE_TOPIC);
  announce(g_device_id, device_topic(DEVICE_TOPIC_ACTIVE_PAGE));
}

// [id, timestamp, string, value], the timestamp the server's.
void deliver(uint32_t id, uint64_t timestamp_us, const char *value) {
  std::string frame;
  frame += static_cast<char>(0x94);
  frame += static_cast<char>(id);
  frame += static_cast<char>(0xCF);
  for (int shift = 56; shift >= 0; shift -= 8) {
    frame += static_cast<char>((timestamp_us >> shift) & 0xFF);
  }
  frame += static_cast<char>(0x04);
  frame += static_cast<char>(0xA0 | std::strlen(value));  // fixstr: page keys here are short
  frame += value;
  nt4_binary_frame_stats_t stats = {};
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(reinterpret_cast<const uint8_t *>(frame.data()),
                                          frame.size(), &stats));
}

void common(uint64_t at, const char *key) {
  deliver(g_common_id, at, key);
}

void device(uint64_t at, const char *key) {
  deliver(g_device_id, at, key);
}

void connect() {
  drive_fake_set_connected(true);
  poll();
}

// What networktables_ws.c's reset_session() does to the values.
void disconnect() {
  drive_fake_set_connected(false);
  nt4_topics_forget_ids();
  poll();
}

void expect_page(const char *key) {
  TEST_ASSERT_EQUAL_STRING(key, page_manager_active_page_key());
}

std::string topic_value(const char *name) {
  char value[64] = "(none)";
  nt4_get_string(name, value, sizeof(value));
  return value;
}

}  // namespace

void setUp() {
  nt4_topics_reset();
  nt4_subscriptions_reset();
  drive_fake_set_connected(false);
  drive_fake_set_alone(false);
  page_manager_init(g_screen, kBuiltinPages, kBuiltinPageCount);
  poll();
  announce_requests(1);
}

void tearDown() {}

static void swipe(const char *key) {
  page_request_swipe(key);
  poll();
}

static void unannounce(uint32_t id, const char *name) {
  char buf[200];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"unannounce\",\"params\":{\"name\":\"%s\",\"id\":%lu}}]", name,
           (unsigned long)id);
  nt4_announce_apply_text(buf);
  poll();
}

static void test_the_common_request_moves_a_board_that_has_no_request_of_its_own(void) {
  connect();
  common(1000, "FMS");
  poll();
  expect_page("FMS");
}

// The same rule as every other setting: the Board's own value, when not empty, overrides.
// BEHAVIOR: MULTI-003
static void test_the_boards_own_request_overrides_the_common_one_however_old(void) {
  connect();
  device(1000, "Swerve");
  common(9000, "FMS");
  poll();
  expect_page("Swerve");
  common(9500, "Field");
  poll();
  expect_page("Swerve");
  device(9600, "");  // cleared: back to the common request
  poll();
  expect_page("Field");
}

static void test_the_boards_own_request_stops_counting_when_its_writer_goes(void) {
  connect();
  common(1000, "FMS");
  device(2000, "Swerve");
  poll();
  unannounce(g_device_id, device_topic(DEVICE_TOPIC_ACTIVE_PAGE));
  expect_page("FMS");
}

// A lone board writes its swipe to the common topic, as a single Canary always has.
static void test_a_swipe_on_a_lone_board_is_written_to_the_common_topic(void) {
  drive_fake_set_alone(true);
  connect();
  common(1000, "FMS");
  poll();
  swipe("Swerve");
  expect_page("Swerve");
  TEST_ASSERT_EQUAL_STRING("Swerve", topic_value(NT4_ACTIVE_PAGE_TOPIC).c_str());
  common(2000, "Field");
  poll();
  expect_page("Field");
}

// With more than one board the swipe stays on its screen: nothing is written for the others to see.
static void test_a_swipe_on_one_of_several_boards_writes_no_common_request(void) {
  connect();
  common(1000, "FMS");
  poll();
  swipe("Swerve");
  expect_page("Swerve");
  TEST_ASSERT_EQUAL_STRING("FMS", topic_value(NT4_ACTIVE_PAGE_TOPIC).c_str());
  common(2000, "Field");  // a new request ends the choice
  poll();
  expect_page("Field");
}

// A swipe is a choice on this screen: it lasts until what is asked of the board changes.
// BEHAVIOR: PAGE-003
static void test_a_swipe_lasts_until_the_request_changes(void) {
  connect();
  device(1000, "FMS");
  poll();
  swipe("Swerve");
  expect_page("Swerve");
  common(2000, "Field");  // overridden by the board's own request, so nothing changes for it
  poll();
  expect_page("Swerve");
  device(3000, "FMS");  // the same request again is not a change
  poll();
  expect_page("Swerve");
  device(4000, "System");
  poll();
  expect_page("System");
}

// BEHAVIOR: MULTI-002
static void test_a_swipe_survives_a_dropped_connection(void) {
  connect();
  device(1000, "FMS");
  poll();
  swipe("Swerve");
  disconnect();
  announce_requests(10);
  device(5000, "FMS");
  connect();
  expect_page("Swerve");
}

int main() {
  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_display_t *display = lv_display_create(kScreenWidth, kScreenHeight);
  g_framebuffer.resize(static_cast<size_t>(kScreenWidth) * kScreenHeight);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);
  g_screen = lv_obj_create(lv_screen_active());
  lv_obj_set_size(g_screen, kScreenWidth, kScreenHeight);

  UNITY_BEGIN();
  RUN_TEST(test_the_common_request_moves_a_board_that_has_no_request_of_its_own);
  RUN_TEST(test_the_boards_own_request_overrides_the_common_one_however_old);
  RUN_TEST(test_the_boards_own_request_stops_counting_when_its_writer_goes);
  RUN_TEST(test_a_swipe_on_a_lone_board_is_written_to_the_common_topic);
  RUN_TEST(test_a_swipe_on_one_of_several_boards_writes_no_common_request);
  RUN_TEST(test_a_swipe_lasts_until_the_request_changes);
  RUN_TEST(test_a_swipe_survives_a_dropped_connection);
  return UNITY_END();
}
