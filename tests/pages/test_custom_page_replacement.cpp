// A custom Page replaced or removed while it is on screen, with the REAL page loader (page_loader.cpp)
// and the REAL page manager and Mounted page on a real LVGL display, fed through the real NT4 announce
// parser, router and binary-frame decoder into the real topic table and refcounted subscription set.
//
// test_page_loader.cpp covers the loader's own rules against a fake page manager that only counts
// replace calls. What it cannot say is whether a mounted widget ever points into a slot that was
// rewritten or freed: the loader owns the storage the custom Swipe tier's descriptors point into, and
// the page manager owns the widgets that were built from it. This covers the two together: the page is
// rebuilt from the new definition, its old Subscriptions are all released, no widget names a string of
// the old definition, and a removed page's storage is freed only after the page manager is off it.
// Under the debug CRT a use-after-free of slot storage is likely to show as garbage here.

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "lvgl.h"

#include "board/board_info.h"
#include "canary_nt4/nt4_canary_publishers.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"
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

std::vector<uint16_t> g_framebuffer;
lv_obj_t *g_screen = nullptr;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

uint32_t tick_cb() {
  return static_cast<uint32_t>(g_drive_clock_us / 1000);
}

uint32_t g_now = 1000;
size_t g_idle_subscriptions = 0;  // the permanent ones alone: the Connecting splash reads nothing
size_t g_default_subscriptions = 0;  // with the default page up

// Counts the page on screen being torn down: every container seen reports its deletion. A container
// is told from the one before by its user data, as the pool may hand a rebuilt one the same address.
int g_container_deletes = 0;
int g_container_mark = 0;

void on_container_deleted(lv_event_t *) {
  ++g_container_deletes;
}

void watch_container() {
  lv_obj_t *container = mounted_page::g_page.container;
  if (container != nullptr && lv_obj_get_user_data(container) != &g_container_mark) {
    lv_obj_set_user_data(container, &g_container_mark);
    lv_obj_add_event_cb(container, on_container_deleted, LV_EVENT_DELETE, nullptr);
  }
}

// One main-loop iteration's page work, in the firmware's order (src/app_loop_ui.cpp).
void poll_at(uint32_t ms) {
  g_now = ms;
  g_drive_clock_us = static_cast<uint64_t>(ms) * 1000;
  page_loader_poll(ms);
  page_manager_poll();
  lv_timer_handler();
  watch_container();
}

void announce(uint32_t id, const char *key) {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"announce\",\"params\":{\"name\":\"" PAGE_LOADER_TOPIC_PREFIX
           "%s\",\"id\":%lu,\"type\":\"json\",\"properties\":{}}}]",
           key, (unsigned long)id);
  nt4_announce_apply_text(buf);
}

// One binary frame carrying a string value for topic `id` (ids below 128: a positive fixint).
void publish(uint32_t id, const std::string &text) {
  std::string frame;
  frame += static_cast<char>(0x94);
  frame += static_cast<char>(id);
  frame += static_cast<char>(0x00);
  frame += static_cast<char>(0x04);
  frame += static_cast<char>(0xDA);  // str16
  frame += static_cast<char>((text.size() >> 8) & 0xFF);
  frame += static_cast<char>(text.size() & 0xFF);
  frame += text;
  nt4_binary_frame_stats_t stats = {};
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(reinterpret_cast<const uint8_t *>(frame.data()),
                                          frame.size(), &stats));
}

// A page addressed to this board alone.
void announce_own(uint32_t id, const char *key) {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"announce\",\"params\":{\"name\":\"%s%s\",\"id\":%lu,"
           "\"type\":\"json\",\"properties\":{}}}]",
           device_topic(DEVICE_TOPIC_PAGES_PREFIX), key, (unsigned long)id);
  nt4_announce_apply_text(buf);
}

std::string status() {
  char out[600] = "";
  page_loader_format_status(out, sizeof(out));
  return out;
}

bool status_has(const char *member) {
  return status().find(member) != std::string::npos;
}

// A valid page with one numeric widget reading `topic`, and a boolean reading /Robot/Ok when `two`.
std::string page_json(int order, const char *label, const char *topic, bool two = false) {
  char buf[1024];
  snprintf(buf, sizeof(buf),
           "{\"version\":1,\"order\":%d,\"landscape\":{\"grid\":[8,4]},"
           "\"portrait\":{\"grid\":[4,8]},\"widgets\":["
           "{\"type\":\"numeric\",\"topic\":\"%s\",\"label\":\"%s\",\"decimals\":2,"
           "\"landscape\":{\"at\":[0,0],\"size\":[4,1]},"
           "\"portrait\":{\"at\":[0,1],\"size\":[4,2]}}%s]}",
           order, topic, label,
           two ? ",{\"type\":\"boolean\",\"topic\":\"/Robot/Ok\",\"label\":\"Ok\","
                 "\"landscape\":{\"at\":[4,0],\"size\":[4,1]},"
                 "\"portrait\":{\"at\":[0,0],\"size\":[4,1]}}"
               : "");
  return buf;
}

// Whether a label showing exactly `text` is on the page on screen (the LVGL tree, so what the
// widgets copied out of the descriptor, not what the descriptor says now).
bool shows_text(const lv_obj_t *obj, const char *text) {
  if (obj == nullptr) {
    return false;
  }
  if (lv_obj_check_type(obj, &lv_label_class) && strcmp(lv_label_get_text(obj), text) == 0) {
    return true;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    if (shows_text(lv_obj_get_child(obj, i), text)) {
      return true;
    }
  }
  return false;
}

bool on_screen_shows(const char *text) {
  return shows_text(mounted_page::g_page.container, text);
}

bool subscribed(const char *topic) {
  return nt4_subscriptions_contains(topic);
}

const char *active_key() {
  return page_manager_active_page_key();
}

size_t custom_page_count() {
  size_t n = 0;
  page_loader_pages(&n);
  return n;
}

// The widget descriptors the page on screen was built from, which must be the custom tier's current
// copy of the page, found by key.
void expect_mounted_page_is_the_tiers_copy(const char *key) {
  const PageDescriptor *tier_copy = swipe_tiers_find(key);
  TEST_ASSERT_NOT_NULL(tier_copy);
  TEST_ASSERT_EQUAL_PTR(tier_copy, mounted_page::g_page.descriptor);
}

// Announces `key` as topic `id`, publishes a definition, lets the loader register it and shows it.
// The deletion count starts again at zero once it is up.
void show_custom_page(uint32_t id, const char *key, const std::string &json) {
  announce(id, key);
  publish(id, json);
  poll_at(g_now + 10);
  TEST_ASSERT_TRUE(page_manager_show_page(key));
  poll_at(g_now + 10);
  TEST_ASSERT_EQUAL_STRING(key, active_key());
  g_container_deletes = 0;  // count only what happens to the page from here on
}

}  // namespace

void setUp() {
  nt4_topics_reset();
  nt4_subscriptions_reset();
  drive_fake_set_connected(false);
  swipe_tiers_set(kSwipeTierCustom, nullptr, 0);
  page_loader_init();
  page_manager_init(g_screen, kBuiltinPages, kBuiltinPageCount);
  g_now = 1000;
  poll_at(g_now);
  g_idle_subscriptions = nt4_subscriptions_count();

  drive_fake_set_connected(true);
  poll_at(g_now + 10);  // the connection edge: the default page comes up
  TEST_ASSERT_EQUAL_STRING(PAGE_MANAGER_DEFAULT_PAGE_KEY, active_key());
  g_default_subscriptions = nt4_subscriptions_count();
  g_container_deletes = 0;
}

void tearDown() {
  mounted_page::unmount();
}

// A definition for the page on screen: the page is rebuilt from it by the poll (never in the receive
// path), everything the old one subscribed to is given back, and nothing on screen is left naming
// the old strings.
// BEHAVIOR: LOADER-003, SUB-001
static void test_replacing_the_page_on_screen_rebuilds_it_from_the_new_definition(void) {
  show_custom_page(5, "Shot", page_json(0, "OldLabel", "/Robot/OldTopic", true));
  TEST_ASSERT_TRUE(on_screen_shows("OldLabel"));
  TEST_ASSERT_TRUE(subscribed("/Robot/OldTopic"));
  TEST_ASSERT_TRUE(subscribed("/Robot/Ok"));
  const size_t with_old = nt4_subscriptions_count();
  TEST_ASSERT_EQUAL_size_t(g_idle_subscriptions + 2, with_old);

  // A different widget set and different strings everywhere. The receive path only stages it.
  publish(5, page_json(0, "NewLabel", "/Robot/NewTopic"));
  TEST_ASSERT_TRUE(on_screen_shows("OldLabel"));
  TEST_ASSERT_EQUAL_INT(0, g_container_deletes);

  poll_at(g_now + 10);
  TEST_ASSERT_EQUAL_INT(1, g_container_deletes);
  TEST_ASSERT_EQUAL_STRING("Shot", active_key());
  TEST_ASSERT_TRUE(on_screen_shows("NewLabel"));
  TEST_ASSERT_FALSE(on_screen_shows("OldLabel"));
  TEST_ASSERT_EQUAL_size_t(1, mounted_page::g_page.widget_count);
  expect_mounted_page_is_the_tiers_copy("Shot");
  // What the page's descriptor says now is the new definition's, read through the live slot.
  TEST_ASSERT_EQUAL_STRING("NewLabel", mounted_page::g_page.descriptor->widgets[0].label);
  TEST_ASSERT_EQUAL_STRING("/Robot/NewTopic", mounted_page::g_page.descriptor->widgets[0].topic);

  TEST_ASSERT_TRUE(subscribed("/Robot/NewTopic"));
  TEST_ASSERT_FALSE(subscribed("/Robot/OldTopic"));
  TEST_ASSERT_FALSE(subscribed("/Robot/Ok"));
  TEST_ASSERT_EQUAL_size_t(g_idle_subscriptions + 1, nt4_subscriptions_count());

  // The same page, back to two widgets, and away from the page: nothing is left held.
  publish(5, page_json(0, "Third", "/Robot/OldTopic", true));
  poll_at(g_now + PAGE_LOADER_REBUILD_INTERVAL_MS);
  TEST_ASSERT_TRUE(on_screen_shows("Third"));
  TEST_ASSERT_EQUAL_size_t(2, mounted_page::g_page.widget_count);
  TEST_ASSERT_EQUAL_size_t(with_old, nt4_subscriptions_count());
  TEST_ASSERT_FALSE(subscribed("/Robot/NewTopic"));
  TEST_ASSERT_TRUE(page_manager_show_page(PAGE_MANAGER_CONNECTING_PAGE_KEY));  // reads no topic
  TEST_ASSERT_EQUAL_size_t(g_idle_subscriptions, nt4_subscriptions_count());
}

// Replacing it twice inside the rebuild interval: the page is rebuilt once for the second and the
// latest definition is the one that shows.
// BEHAVIOR: LOADER-003
static void test_two_replacements_inside_the_interval_rebuild_once_with_the_latest(void) {
  show_custom_page(5, "Shot", page_json(0, "v0", "/Robot/Speed"));
  publish(5, page_json(0, "v1", "/Robot/Speed"));
  poll_at(g_now + 10);  // the first replacement is not throttled
  TEST_ASSERT_EQUAL_INT(1, g_container_deletes);
  TEST_ASSERT_TRUE(on_screen_shows("v1"));
  const uint32_t first_rebuild_ms = g_now;

  publish(5, page_json(0, "v2", "/Robot/Speed"));
  poll_at(first_rebuild_ms + 100);
  publish(5, page_json(0, "v3", "/Robot/Speed"));
  poll_at(first_rebuild_ms + 200);
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, g_container_deletes, "rebuilt inside the interval");
  TEST_ASSERT_TRUE(on_screen_shows("v1"));

  poll_at(first_rebuild_ms + PAGE_LOADER_REBUILD_INTERVAL_MS);
  TEST_ASSERT_EQUAL_INT(2, g_container_deletes);
  TEST_ASSERT_TRUE(on_screen_shows("v3"));
  TEST_ASSERT_FALSE(on_screen_shows("v2"));
  expect_mounted_page_is_the_tiers_copy("Shot");
  poll_at(first_rebuild_ms + 2000);
  TEST_ASSERT_EQUAL_INT_MESSAGE(2, g_container_deletes, "nothing is staged, nothing is rebuilt");
}

// The page on screen published as "": it comes down at once, the fallback is shown, the storage is
// freed only after, and the subscription table is back where it was.
// BEHAVIOR: LOADER-004, SUB-001
static void test_removing_the_page_on_screen_shows_the_fallback_and_frees_its_slot_after(void) {
  // Every slot taken, the page on screen among them, so that a freed slot is observable: the next
  // key can only be accepted once one is free again.
  for (int i = 1; i < PAGE_LOADER_MAX_PAGES; ++i) {
    char key[16];
    snprintf(key, sizeof(key), "P%d", i);
    announce(20 + static_cast<uint32_t>(i), key);
    publish(20 + static_cast<uint32_t>(i), page_json(i, key, "/Robot/Other"));
  }
  show_custom_page(5, "Shot", page_json(0, "ShotLabel", "/Robot/Speed"));
  TEST_ASSERT_EQUAL_size_t(PAGE_LOADER_MAX_PAGES, custom_page_count());
  TEST_ASSERT_TRUE(subscribed("/Robot/Speed"));

  // What the page on screen reads from, which the loader frees once the page manager is off it.
  const WidgetDescriptor *removed_widgets = mounted_page::g_page.descriptor->widgets;

  publish(5, "");
  poll_at(g_now + 10);
  TEST_ASSERT_TRUE(mounted_page::g_page.descriptor->widgets != removed_widgets);
  // The custom tier's first swipe target, not the default page: another custom page is left.
  TEST_ASSERT_EQUAL_STRING("P1", active_key());
  TEST_ASSERT_FALSE(on_screen_shows("ShotLabel"));
  TEST_ASSERT_NULL(swipe_tiers_find("Shot"));
  TEST_ASSERT_EQUAL_size_t(PAGE_LOADER_MAX_PAGES - 1, custom_page_count());
  TEST_ASSERT_FALSE(subscribed("/Robot/Speed"));
  TEST_ASSERT_TRUE(subscribed("/Robot/Other"));  // P1's, now on screen
  TEST_ASSERT_EQUAL_size_t(g_idle_subscriptions + 1, nt4_subscriptions_count());

  // Its slot is free for the next key.
  announce(40, "Late");
  publish(40, page_json(30, "LateLabel", "/Robot/Late"));
  poll_at(g_now + 10);
  TEST_ASSERT_EQUAL_size_t(PAGE_LOADER_MAX_PAGES, custom_page_count());
  TEST_ASSERT_NOT_NULL(swipe_tiers_find("Late"));
  TEST_ASSERT_TRUE(page_manager_show_page("Late"));
  TEST_ASSERT_TRUE(on_screen_shows("LateLabel"));
}

// After a reconnect the server does not announce the page again: once announces go quiet the sweep
// removes it, and when it is the page on screen (the Robot program still asks for it) the fallback
// comes up and nothing is left subscribed.
// BEHAVIOR: LOADER-004
static void test_a_reconnect_sweep_removing_the_page_on_screen_shows_the_fallback(void) {
  show_custom_page(5, "Shot", page_json(0, "ShotLabel", "/Robot/Speed"));

  // The server restarts: the board shows the Connecting splash, the loader keeps the page.
  drive_fake_set_connected(false);
  poll_at(g_now + 10);
  TEST_ASSERT_EQUAL_STRING(PAGE_MANAGER_CONNECTING_PAGE_KEY, active_key());
  TEST_ASSERT_EQUAL_size_t(1, custom_page_count());

  // It comes back and the robot's ActivePage still names the page, so it is on screen again.
  drive_fake_set_connected(true);
  nt4_set_active_page("Shot");
  poll_at(g_now + 10);
  const uint32_t reconnected_ms = g_now;
  TEST_ASSERT_EQUAL_STRING("Shot", active_key());
  TEST_ASSERT_TRUE(on_screen_shows("ShotLabel"));

  poll_at(reconnected_ms + PAGE_LOADER_SWEEP_MIN_MS - 100);
  TEST_ASSERT_EQUAL_STRING("Shot", active_key());
  poll_at(reconnected_ms + PAGE_LOADER_SWEEP_MIN_MS + PAGE_LOADER_SWEEP_QUIET_MS);
  TEST_ASSERT_EQUAL_STRING(PAGE_MANAGER_DEFAULT_PAGE_KEY, active_key());
  TEST_ASSERT_FALSE(on_screen_shows("ShotLabel"));
  TEST_ASSERT_EQUAL_size_t(0, custom_page_count());
  TEST_ASSERT_FALSE(subscribed("/Robot/Speed"));
  TEST_ASSERT_EQUAL_size_t(g_default_subscriptions, nt4_subscriptions_count());
}

// A page that is not on screen is rewritten in place while another page is up: the page on screen is
// not rebuilt, yet its descriptor still points at the tier's current copy (the registration moved it
// in the array), and the rewritten page shows its new definition when it is opened.
// BEHAVIOR: LOADER-003
static void test_replacing_a_page_off_screen_leaves_the_page_on_screen_alone(void) {
  announce(6, "Other");
  publish(6, page_json(1, "OtherOld", "/Robot/OtherOld"));
  show_custom_page(5, "Shot", page_json(5, "ShotLabel", "/Robot/Speed"));
  watch_container();
  const lv_obj_t *container = mounted_page::g_page.container;

  // A new `order` puts "Other" ahead of "Shot": the registered array is rebuilt.
  publish(6, page_json(0, "OtherNew", "/Robot/OtherNew"));
  poll_at(g_now + 10);
  poll_at(g_now + 2000);
  TEST_ASSERT_EQUAL_INT(0, g_container_deletes);
  TEST_ASSERT_EQUAL_PTR(container, mounted_page::g_page.container);
  TEST_ASSERT_EQUAL_STRING("Shot", active_key());
  TEST_ASSERT_TRUE(on_screen_shows("ShotLabel"));
  expect_mounted_page_is_the_tiers_copy("Shot");
  size_t registered = 0;
  TEST_ASSERT_EQUAL_STRING("Other", page_loader_pages(&registered)[0].key);
  TEST_ASSERT_EQUAL_size_t(2, registered);

  TEST_ASSERT_TRUE(page_manager_show_page("Other"));
  TEST_ASSERT_TRUE(on_screen_shows("OtherNew"));
  TEST_ASSERT_FALSE(on_screen_shows("OtherOld"));
  TEST_ASSERT_TRUE(subscribed("/Robot/OtherNew"));
  TEST_ASSERT_FALSE(subscribed("/Robot/Speed"));
}

// Several boards: a board's own page takes a common page's key over, on screen too, and gives it
// back when it goes.
// BEHAVIOR: MULTI-004
static void test_this_boards_own_page_replaces_the_common_one_of_its_key_while_on_screen(void) {
  show_custom_page(1, "Shot", page_json(10, "Common", "/Robot/Common"));
  TEST_ASSERT_TRUE(on_screen_shows("Common"));

  announce_own(2, "Shot");
  publish(2, page_json(10, "Mine", "/Robot/Mine"));
  poll_at(g_now + 10);
  TEST_ASSERT_EQUAL_STRING("Shot", active_key());
  TEST_ASSERT_TRUE(on_screen_shows("Mine"));
  TEST_ASSERT_FALSE(on_screen_shows("Common"));
  TEST_ASSERT_TRUE(subscribed("/Robot/Mine"));
  TEST_ASSERT_FALSE(subscribed("/Robot/Common"));
  expect_mounted_page_is_the_tiers_copy("Shot");
  TEST_ASSERT_EQUAL_UINT(1, custom_page_count());
  TEST_ASSERT_TRUE_MESSAGE(status_has("\"device/Shot\":\"ok\""), status().c_str());
  TEST_ASSERT_TRUE_MESSAGE(
      status_has("\"Shot\":\"not shown: this device has its own page \\\"Shot\\\"\""),
      status().c_str());

  publish(2, "");  // removed: the common page is back
  poll_at(g_now + 10);
  TEST_ASSERT_EQUAL_STRING("Shot", active_key());
  TEST_ASSERT_TRUE(on_screen_shows("Common"));
  TEST_ASSERT_TRUE(subscribed("/Robot/Common"));
  TEST_ASSERT_FALSE(subscribed("/Robot/Mine"));
  expect_mounted_page_is_the_tiers_copy("Shot");
  TEST_ASSERT_TRUE_MESSAGE(status_has("\"Shot\":\"ok\""), status().c_str());
}

// A reconnect re-sends every definition: the hidden common page is still reported hidden, and a
// change to it does not touch the screen.
static void test_republishing_the_hidden_common_page_leaves_screen_and_status_alone(void) {
  announce_own(2, "Shot");
  publish(2, page_json(10, "Mine", "/Robot/Mine"));
  show_custom_page(1, "Shot", page_json(10, "Common", "/Robot/Common"));
  TEST_ASSERT_TRUE(on_screen_shows("Mine"));

  publish(1, page_json(10, "Common", "/Robot/Common"));  // identical, as on a reconnect
  poll_at(g_now + 600);
  TEST_ASSERT_TRUE_MESSAGE(status_has("\"Shot\":\"not shown"), status().c_str());
  publish(1, page_json(10, "Changed", "/Robot/Common"));
  poll_at(g_now + 600);
  TEST_ASSERT_TRUE_MESSAGE(status_has("\"Shot\":\"not shown"), status().c_str());
  TEST_ASSERT_TRUE(on_screen_shows("Mine"));
  TEST_ASSERT_EQUAL_INT(0, g_container_deletes);
}

// BEHAVIOR: MULTI-004
static void test_this_boards_own_page_wins_an_order_clash(void) {
  announce(1, "Alpha");
  publish(1, page_json(10, "Common", "/Robot/Common"));
  announce_own(2, "Zulu");
  publish(2, page_json(10, "Mine", "/Robot/Mine"));
  poll_at(g_now + 10);
  size_t count = 0;
  const PageDescriptor *pages = page_loader_pages(&count);
  TEST_ASSERT_EQUAL_UINT(1, count);
  TEST_ASSERT_EQUAL_STRING("Zulu", pages[0].key);
  TEST_ASSERT_TRUE_MESSAGE(
      status_has("\"Alpha\":\"not shown: order 10 is already used by \\\"Zulu\\\"\""),
      status().c_str());
}

// A robot program restarted without its per-board setting: the old value must not go on overriding
// the common one. One the new session announces again is kept.
static void test_the_reconnect_sweep_drops_this_boards_settings_the_server_no_longer_has(void) {
  const char *accent = device_topic(DEVICE_TOPIC_ACCENT_COLOR);
  const char *orientation = device_topic(DEVICE_TOPIC_RENDER_ORIENTATION);
  auto announce_name = [](uint32_t id, const char *name) {
    char buf[256];
    snprintf(buf, sizeof(buf),
             "[{\"method\":\"announce\",\"params\":{\"name\":\"%s\",\"id\":%lu,"
             "\"type\":\"string\",\"properties\":{}}}]",
             name, static_cast<unsigned long>(id));
    nt4_announce_apply_text(buf);
  };
  announce_name(40, accent);
  announce_name(41, orientation);
  TEST_ASSERT_TRUE(nt4_topics_set_string(40, "#ff0000", 7));
  TEST_ASSERT_TRUE(nt4_topics_set_string(41, "portrait", 8));

  drive_fake_set_connected(false);
  nt4_topics_forget_ids();
  poll_at(g_now + 10);
  drive_fake_set_connected(true);
  const uint32_t reconnected_ms = g_now + 10;
  poll_at(reconnected_ms);
  announce_name(50, orientation);
  poll_at(reconnected_ms + PAGE_LOADER_SWEEP_MIN_MS + PAGE_LOADER_SWEEP_QUIET_MS);

  char value[32] = {};
  TEST_ASSERT_FALSE(nt4_get_string(accent, value, sizeof(value)));
  TEST_ASSERT_TRUE(nt4_get_string(orientation, value, sizeof(value)));
}

// The status says why a page is hidden now, not why it first was.
static void test_a_hidden_pages_status_follows_the_reason(void) {
  announce(1, "Alpha");
  publish(1, page_json(10, "Alpha", "/Robot/Alpha"));
  announce(3, "Shot");
  publish(3, page_json(10, "Common", "/Robot/Common"));
  announce_own(2, "Shot");
  publish(2, page_json(20, "Mine", "/Robot/Mine"));
  poll_at(g_now + 10);
  TEST_ASSERT_TRUE_MESSAGE(status_has("\"Shot\":\"not shown: this device"), status().c_str());
  publish(2, "");
  poll_at(g_now + 10);
  TEST_ASSERT_TRUE_MESSAGE(status_has("\"Shot\":\"not shown: order 10"), status().c_str());
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_display_t *display = lv_display_create(kScreenWidth, kScreenHeight);
  g_framebuffer.assign(static_cast<size_t>(kScreenWidth) * static_cast<size_t>(kScreenHeight), 0);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);
  g_screen = lv_screen_active();

  UNITY_BEGIN();
  RUN_TEST(test_replacing_the_page_on_screen_rebuilds_it_from_the_new_definition);
  RUN_TEST(test_two_replacements_inside_the_interval_rebuild_once_with_the_latest);
  RUN_TEST(test_removing_the_page_on_screen_shows_the_fallback_and_frees_its_slot_after);
  RUN_TEST(test_a_reconnect_sweep_removing_the_page_on_screen_shows_the_fallback);
  RUN_TEST(test_replacing_a_page_off_screen_leaves_the_page_on_screen_alone);
  RUN_TEST(test_this_boards_own_page_replaces_the_common_one_of_its_key_while_on_screen);
  RUN_TEST(test_republishing_the_hidden_common_page_leaves_screen_and_status_alone);
  RUN_TEST(test_this_boards_own_page_wins_an_order_clash);
  RUN_TEST(test_the_reconnect_sweep_drops_this_boards_settings_the_server_no_longer_has);
  RUN_TEST(test_a_hidden_pages_status_follows_the_reason);
  return UNITY_END();
}
