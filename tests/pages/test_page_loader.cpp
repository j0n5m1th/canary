// The page loader (src/pages/page_loader.cpp) end to end on the host: topics are
// announced and values delivered through the REAL NT4 announce parser, router
// and binary-frame decoder, parsed by the REAL page_def_json.c, against the
// REAL topic table; the page manager calls the loader makes are stubbed in
// fake_nt4_topic_table.cpp, so the test reads back what was registered and when
// the page on screen was rebuilt.

#include "canary_nt4/nt4_status_topics.h"
#include "pages/page_loader.h"

#include <cstdio>
#include <cstring>
#include <string>

#include "nt4/networktables_ws.h"
#include "pages/page_registry.h"
#include "pages/swipe_tiers.h"
#include "nt4/nt4_publish.h"
#include "radio/radio_client.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "systemcore_status/hwmon_client.h"
#include "systemcore_status/wifi_ap_client.h"
#include "wpilib/control_word.h"
#include "nt4_announce.h"
#include "nt4_binary_frame.h"
#include "nt4_subscriptions.h"
#include "nt4_topics.h"

extern "C" {
#include "unity.h"
}

// From fake_nt4_topic_table.cpp.
const PageDescriptor *fake_registered_custom_pages(size_t *count);
void fake_page_manager_set_active(const char *key);
void fake_page_manager_reset();
int fake_page_manager_replace_count(bool on_screen_only);
extern "C" void fake_nt4_set_connected(bool connected);
extern "C" int fake_status_topic_changes(nt4_status_topic_t topic);
int bench_register_count(void);

namespace {

uint32_t g_now = 1000;

void poll_at(uint32_t ms) {
  g_now = ms;
  page_loader_poll(g_now);
}

void announce(uint32_t id, const char *key, const char *type = "json") {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"announce\",\"params\":{\"name\":\"" PAGE_LOADER_TOPIC_PREFIX
           "%s\",\"id\":%lu,\"type\":\"%s\",\"properties\":{}}}]",
           key, (unsigned long)id, type);
  nt4_announce_apply_text(buf);
}

void unannounce(uint32_t id, const char *key) {
  char buf[256];
  snprintf(buf, sizeof(buf),
           "[{\"method\":\"unannounce\",\"params\":{\"name\":\"" PAGE_LOADER_TOPIC_PREFIX
           "%s\",\"id\":%lu}}]",
           key, (unsigned long)id);
  nt4_announce_apply_text(buf);
}

// One binary frame carrying a string value for topic `id`.
void publish(uint32_t id, const std::string &text) {
  std::string frame;
  frame += static_cast<char>(0x94);
  frame += static_cast<char>(id);  // ids < 128 in these tests: a positive fixint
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

// A valid page: one numeric widget (label as given), plus a boolean when two is set.
std::string page_json(int order, const char *label, bool two = false, bool hidden = false) {
  char buf[1024];
  snprintf(buf, sizeof(buf),
           "{\"version\":1,\"order\":%d,%s\"landscape\":{\"grid\":[8,4]},"
           "\"portrait\":{\"grid\":[4,8]},\"widgets\":["
           "{\"type\":\"numeric\",\"topic\":\"/Robot/Speed\",\"label\":\"%s\",\"decimals\":2,"
           "\"unit\":\" m/s\",\"landscape\":{\"at\":[0,0],\"size\":[4,1]},"
           "\"portrait\":{\"at\":[0,1],\"size\":[4,2]}}%s]}",
           order, hidden ? "\"hidden\":true," : "", label,
           two ? ",{\"type\":\"boolean\",\"topic\":\"/Robot/Ok\",\"label\":\"Ok\","
                 "\"landscape\":{\"at\":[4,0],\"size\":[4,1]},"
                 "\"portrait\":{\"at\":[0,0],\"size\":[4,1]}}"
               : "");
  return buf;
}

std::string status() {
  char buf[NT4_STRING_PUBLISH_MAX + 1];
  page_loader_format_status(buf, sizeof(buf));
  return buf;
}

bool status_has(const char *text) {
  return status().find(text) != std::string::npos;
}

size_t registered_count() {
  size_t n = 0;
  fake_registered_custom_pages(&n);
  return n;
}

const PageDescriptor *registered(const char *key) {
  size_t n = 0;
  const PageDescriptor *pages = fake_registered_custom_pages(&n);
  for (size_t i = 0; i < n; ++i) {
    if (strcmp(pages[i].key, key) == 0) {
      return &pages[i];
    }
  }
  return nullptr;
}

}  // namespace

void setUp(void) {
  nt4_topics_reset();
  nt4_subscriptions_reset();
  fake_nt4_set_connected(true);
  fake_page_manager_reset();
  // What page_manager_init() does at boot: the built-in tier is what a custom key may not take.
  swipe_tiers_set(kSwipeTierBuiltin, kBuiltinPages, kBuiltinPageCount);
  page_loader_init();
  g_now = 1000;
  poll_at(1000);  // sees the connection come up
}

void tearDown(void) {
  nt4_router_set(nullptr);
}

// A valid definition becomes a registered page; its key's status says ok.
// BEHAVIOR: LOADER-001
static void test_a_valid_definition_becomes_a_page(void) {
  announce(5, "Shot");
  TEST_ASSERT_TRUE(status_has("\"Shot\":\"waiting for a value\""));
  publish(5, page_json(10, "Speed"));
  poll_at(1010);
  TEST_ASSERT_EQUAL_size_t(1, registered_count());
  const PageDescriptor *page = registered("Shot");
  TEST_ASSERT_NOT_NULL(page);
  TEST_ASSERT_EQUAL_UINT8(8, page->grid_cols);
  TEST_ASSERT_EQUAL_UINT8(1, page->widget_count);
  TEST_ASSERT_EQUAL_STRING("Speed", page->widgets[0].label);
  TEST_ASSERT_TRUE(status_has("\"Shot\":\"ok\""));
  TEST_ASSERT_TRUE(fake_status_topic_changes(NT4_STATUS_PAGES) > 0);
  // The page topic never took a slot in the topic table.
  TEST_ASSERT_EQUAL_size_t(0, nt4_topics_count());
}

// A definition far over the topic table's 128-byte values arrives whole.
// BEHAVIOR: LOADER-001
static void test_a_long_pretty_printed_definition_arrives_whole(void) {
  std::string text = page_json(0, "Speed", true);
  std::string padded;
  for (char c : text) {
    padded += c;
    if (c == ',') {
      padded += "\n                                                  ";  // pretty-printing
    }
  }
  TEST_ASSERT_TRUE(padded.size() > 1500);
  announce(5, "Pretty");
  publish(5, padded);
  poll_at(1010);
  TEST_ASSERT_NOT_NULL(registered("Pretty"));
  TEST_ASSERT_EQUAL_UINT8(2, registered("Pretty")->widget_count);
}

// The parsed definition becomes exactly the descriptors the page manager reads,
// a portrait layout included.
// BEHAVIOR: LOADER-006, PAGE-053
static void test_descriptors_follow_the_definition(void) {
  announce(5, "Desc");
  publish(5, page_json(0, "Speed", true));
  poll_at(1010);
  const PageDescriptor *page = registered("Desc");
  TEST_ASSERT_NOT_NULL(page);
  const WidgetDescriptor &num = page->widgets[0];
  TEST_ASSERT_EQUAL(WidgetType::kNT4NumericKeyValue, num.type);
  TEST_ASSERT_EQUAL_STRING("/Robot/Speed", num.topic);
  TEST_ASSERT_EQUAL_INT8(2, num.decimals);
  TEST_ASSERT_EQUAL_STRING(" m/s", num.unit);
  TEST_ASSERT_EQUAL_UINT8(4, num.col_span);
  TEST_ASSERT_EQUAL(WidgetType::kNT4BooleanBox, page->widgets[1].type);
  TEST_ASSERT_NULL(page->widgets[1].unit);
  TEST_ASSERT_EQUAL_UINT8(4, page->portrait_grid_cols);
  TEST_ASSERT_NOT_NULL(page->portrait_cells);
  TEST_ASSERT_EQUAL_UINT8(1, page->portrait_cells[0].row);
  TEST_ASSERT_EQUAL_UINT8(2, page->portrait_cells[0].row_span);
  TEST_ASSERT_FALSE(page->hidden);

  // "portrait": "same": one layout, no portrait cells; can_status reads no topic.
  announce(6, "Same");
  publish(6,
          "{\"version\":1,\"order\":5,\"landscape\":{\"grid\":[2,2]},\"portrait\":\"same\","
          "\"widgets\":[{\"type\":\"can_status\",\"label\":\"CAN\","
          "\"landscape\":{\"at\":[0,0],\"size\":[2,2]}}]}");
  poll_at(1020);
  const PageDescriptor *same = registered("Same");
  TEST_ASSERT_NOT_NULL(same);
  TEST_ASSERT_NULL(same->portrait_cells);
  TEST_ASSERT_EQUAL(WidgetType::kLocalCanStatus, same->widgets[0].type);
  TEST_ASSERT_NULL(same->widgets[0].topic);
  // The loader wires the Systemcore link provider (pages/page_kinds.def): the manager gets a
  // fully wired descriptor and never reaches into systemcore_diag itself.
  TEST_ASSERT_NOT_NULL(same->widgets[0].can_status_provider);
}

// The custom tier is in `order` order; `hidden` is carried and a hidden page's `order` is ignored.
// BEHAVIOR: LOADER-006
static void test_pages_are_ordered_and_hidden_is_carried(void) {
  announce(5, "Bravo");
  announce(6, "Alpha");
  announce(7, "Zulu");
  publish(5, page_json(20, "B"));
  publish(6, page_json(10, "A"));
  publish(7, page_json(-5, "Z", false, /*hidden=*/true));
  poll_at(1010);
  size_t n = 0;
  const PageDescriptor *pages = fake_registered_custom_pages(&n);
  TEST_ASSERT_EQUAL_size_t(3, n);
  TEST_ASSERT_EQUAL_STRING("Alpha", pages[0].key);
  TEST_ASSERT_EQUAL_STRING("Bravo", pages[1].key);
  TEST_ASSERT_EQUAL_STRING("Zulu", pages[2].key);  // hidden pages follow, their order ignored
  TEST_ASSERT_TRUE(pages[2].hidden);
  // A changed order re-sorts; a hidden page's order changes nothing.
  publish(5, page_json(5, "B"));
  publish(7, page_json(99, "Z", false, true));
  poll_at(1020);
  pages = fake_registered_custom_pages(&n);
  TEST_ASSERT_EQUAL_STRING("Bravo", pages[0].key);
  TEST_ASSERT_EQUAL_STRING("Alpha", pages[1].key);
  TEST_ASSERT_EQUAL_STRING("Zulu", pages[2].key);
}

// Two visible pages never share an `order`: the first by key keeps it, the other is held but not
// shown (and says so) until the clash goes; a hidden page's `order` is ignored.
// BEHAVIOR: LOADER-007
static void test_pages_never_share_an_order(void) {
  announce(5, "Bravo");
  announce(6, "Alpha");
  announce(7, "Hidden");
  publish(5, page_json(20, "B"));
  publish(6, page_json(20, "A"));
  publish(7, page_json(20, "H", false, /*hidden=*/true));
  poll_at(1010);
  TEST_ASSERT_EQUAL_size_t(2, registered_count());
  TEST_ASSERT_NOT_NULL(registered("Alpha"));
  TEST_ASSERT_NOT_NULL(registered("Hidden"));
  TEST_ASSERT_NULL(registered("Bravo"));
  TEST_ASSERT_TRUE(
      status_has("\"Bravo\":\"not shown: order 20 is already used by \\\"Alpha\\\"\""));
  TEST_ASSERT_TRUE(status_has("\"Hidden\":\"ok\""));
  // Moving the first one away frees the order for the other.
  publish(6, page_json(30, "A"));
  poll_at(1020);
  poll_at(1030);
  TEST_ASSERT_EQUAL_size_t(3, registered_count());
  TEST_ASSERT_NOT_NULL(registered("Bravo"));
  TEST_ASSERT_TRUE(status_has("\"Bravo\":\"ok\""));
  // Hiding a page also frees its order.
  publish(6, page_json(20, "A", false, true));
  poll_at(1040);
  poll_at(1050);
  TEST_ASSERT_EQUAL_size_t(3, registered_count());
}

// A page of `count` presets, each 2 x 1 on the landscape and the portrait grid, no label of its own.
static std::string preset_page(int order, const char *const *kinds, int count) {
  std::string json = "{\"version\":1,\"order\":" + std::to_string(order) +
                     ",\"landscape\":{\"grid\":[8,4]},\"portrait\":{\"grid\":[4,8]},\"widgets\":[";
  for (int i = 0; i < count; ++i) {
    char one[256];
    snprintf(one, sizeof(one),
             "%s{\"type\":\"%s\",\"landscape\":{\"at\":[%d,%d],\"size\":[2,1]},"
             "\"portrait\":{\"at\":[%d,%d],\"size\":[2,1]}}",
             i == 0 ? "" : ",", kinds[i], (i % 4) * 2, i / 4, (i % 2) * 2, i / 2);
    json += one;
  }
  return json + "]}";
}

// A preset names no topic: the loader wires it to the board's own source, the same one the built-in
// pages use, and gives it its default label unless the page names one.
// BEHAVIOR: LOADER-008
static void test_presets_are_wired_to_the_boards_own_sources(void) {
  const char *kinds[] = {"battery",    "eth0_ip",      "wifi_ip",      "team_number",
                         "radio_ssid", "code_running", "ds_connected", "fms_connected"};
  std::string json =
      "{\"version\":1,\"order\":1,\"landscape\":{\"grid\":[8,4]},"
      "\"portrait\":{\"grid\":[4,8]},\"widgets\":[";
  for (int i = 0; i < 8; ++i) {
    char one[256];
    snprintf(one, sizeof(one),
             "%s{\"type\":\"%s\"%s,\"landscape\":{\"at\":[%d,%d],\"size\":[2,1]},"
             "\"portrait\":{\"at\":[%d,%d],\"size\":[2,1]}}",
             i == 0 ? "" : ",", kinds[i], i == 1 ? ",\"label\":\"Wired\"" : "", (i % 4) * 2, i / 4,
             (i % 2) * 2, i / 2);
    json += one;
  }
  json += "]}";
  announce(5, "Presets");
  publish(5, json);
  poll_at(1010);
  const PageDescriptor *page = registered("Presets");
  TEST_ASSERT_NOT_NULL_MESSAGE(page, status().c_str());
  TEST_ASSERT_EQUAL_UINT8(8, page->widget_count);
  const WidgetDescriptor *w = page->widgets;
  TEST_ASSERT_EQUAL(WidgetType::kNT4VoltageView, w[0].type);
  TEST_ASSERT_NULL(w[0].topic);  // read straight from the hub, no topic
  TEST_ASSERT_TRUE(w[0].double_provider == systemcore_diag_provide_battery_volts);
  TEST_ASSERT_EQUAL_STRING("Battery", w[0].label);
  TEST_ASSERT_EQUAL(WidgetType::kLocalKeyValue, w[1].type);
  TEST_ASSERT_TRUE(w[1].provider == systemcore_diag_provide_eth_ip);
  TEST_ASSERT_EQUAL_STRING("Wired", w[1].label);  // the page's own label wins
  TEST_ASSERT_TRUE(w[2].provider == systemcore_diag_provide_wifi_ip);
  TEST_ASSERT_TRUE(w[3].provider == systemcore_diag_provide_team);
  TEST_ASSERT_TRUE(w[4].provider == radio_provide_ssid);
  TEST_ASSERT_NULL(w[1].topic);
  TEST_ASSERT_EQUAL(WidgetType::kNT4BooleanBox, w[5].type);
  TEST_ASSERT_NULL(w[5].topic);
  TEST_ASSERT_TRUE(w[5].bool_provider == systemcore_diag_provide_code_running);
  TEST_ASSERT_EQUAL(WidgetType::kNT4ControlWordBoolBox, w[6].type);
  TEST_ASSERT_EQUAL_STRING("/DriverStation/ControlWord", w[6].topic);
  TEST_ASSERT_TRUE(w[6].control_word_field == control_word_is_ds_attached);
  TEST_ASSERT_TRUE(w[7].control_word_field == control_word_is_fms_attached);
  TEST_ASSERT_EQUAL_STRING("FMS Connected", w[7].label);

  // The hardware-health presets are boolean boxes on the hub's fault flags.
  const char *health[] = {"usb_ok", "rsl_ok", "io_ok", "i2c_ok", "display_ok", "imu_ok"};
  std::string hjson =
      "{\"version\":1,\"order\":3,\"landscape\":{\"grid\":[8,4]},"
      "\"portrait\":{\"grid\":[4,8]},\"widgets\":[";
  for (int i = 0; i < 6; ++i) {
    char one[256];
    snprintf(one, sizeof(one),
             "%s{\"type\":\"%s\",\"landscape\":{\"at\":[%d,%d],\"size\":[2,1]},"
             "\"portrait\":{\"at\":[%d,%d],\"size\":[2,1]}}",
             i == 0 ? "" : ",", health[i], (i % 4) * 2, i / 4, (i % 2) * 2, i / 2);
    hjson += one;
  }
  hjson += "]}";
  announce(7, "Health");
  publish(7, hjson);
  poll_at(1015);
  const PageDescriptor *hp = registered("Health");
  TEST_ASSERT_NOT_NULL_MESSAGE(hp, status().c_str());
  TEST_ASSERT_EQUAL_UINT8(6, hp->widget_count);
  const char *labels[] = {"USB", "RSL", "IO", "I2C", "Display", "IMU"};
  const LocalBoolProvider providers[] = {
      systemcore_diag_provide_usb_ok,     systemcore_diag_provide_rsl_ok,
      systemcore_diag_provide_io_ok,      systemcore_diag_provide_i2c_ok,
      systemcore_diag_provide_display_ok, systemcore_diag_provide_imu_ok};
  for (int i = 0; i < 6; ++i) {
    TEST_ASSERT_EQUAL(WidgetType::kNT4BooleanBox, hp->widgets[i].type);
    TEST_ASSERT_NULL(hp->widgets[i].topic);
    TEST_ASSERT_TRUE(hp->widgets[i].bool_provider == providers[i]);
    TEST_ASSERT_EQUAL_STRING(labels[i], hp->widgets[i].label);
  }

  // The channel-status presets are one card kind with a provider each.
  announce(8, "Channels");
  publish(
      8,
      "{\"version\":1,\"order\":4,\"landscape\":{\"grid\":[8,4]},\"portrait\":{\"grid\":[4,8]},"
      "\"widgets\":["
      "{\"type\":\"io_status\",\"landscape\":{\"at\":[0,0],\"size\":[4,1]},"
      "\"portrait\":{\"at\":[0,0],\"size\":[4,1]}},"
      "{\"type\":\"usb_status\",\"label\":\"Ports\",\"landscape\":{\"at\":[0,1],\"size\":[4,1]},"
      "\"portrait\":{\"at\":[0,1],\"size\":[4,1]}},"
      "{\"type\":\"i2c_status\",\"landscape\":{\"at\":[0,2],\"size\":[4,1]},"
      "\"portrait\":{\"at\":[0,2],\"size\":[4,1]}}]}");
  poll_at(1016);
  const PageDescriptor *cp = registered("Channels");
  TEST_ASSERT_NOT_NULL_MESSAGE(cp, status().c_str());
  TEST_ASSERT_EQUAL_UINT8(3, cp->widget_count);
  for (int i = 0; i < 3; ++i) {
    TEST_ASSERT_EQUAL(WidgetType::kLocalChannelStatus, cp->widgets[i].type);
    TEST_ASSERT_NULL(cp->widgets[i].topic);
  }
  TEST_ASSERT_TRUE(cp->widgets[0].channel_status_provider == systemcore_diag_provide_io_status);
  TEST_ASSERT_TRUE(cp->widgets[1].channel_status_provider == hwmon_provide_usb_status);
  TEST_ASSERT_TRUE(cp->widgets[2].channel_status_provider == hwmon_provide_i2c_status);
  TEST_ASSERT_EQUAL_STRING("IO", cp->widgets[0].label);
  TEST_ASSERT_EQUAL_STRING("Ports", cp->widgets[1].label);
  TEST_ASSERT_EQUAL_STRING("I2C", cp->widgets[2].label);

  // The hub-readout presets: four boxes, five one-line text cards, then the readout cards.
  const char *const hub_health[] = {"brownout_ok",     "io_link_ok",    "code_ready",
                                    "watchdog_active", "rail_3v3",      "io_rate",
                                    "console_line",    "console_error", "crash_info"};
  announce(9, "HubHealth");
  publish(9, preset_page(5, hub_health, 9));
  poll_at(1017);
  const PageDescriptor *hh = registered("HubHealth");
  TEST_ASSERT_NOT_NULL_MESSAGE(hh, status().c_str());
  TEST_ASSERT_EQUAL_UINT8(9, hh->widget_count);
  const LocalBoolProvider hub_bools[] = {
      systemcore_diag_provide_brownout_ok, systemcore_diag_provide_io_link_ok,
      systemcore_diag_provide_code_ready, systemcore_diag_provide_watchdog_active};
  const char *const hub_bool_labels[] = {"Brownout", "IO Link", "Code Ready", "Watchdog"};
  for (int i = 0; i < 4; ++i) {
    TEST_ASSERT_EQUAL(WidgetType::kNT4BooleanBox, hh->widgets[i].type);
    TEST_ASSERT_NULL(hh->widgets[i].topic);
    TEST_ASSERT_TRUE(hh->widgets[i].bool_provider == hub_bools[i]);
    TEST_ASSERT_EQUAL_STRING(hub_bool_labels[i], hh->widgets[i].label);
  }
  const LocalKeyValueProvider hub_texts[] = {
      systemcore_diag_provide_rail_3v3, systemcore_diag_provide_io_rate,
      systemcore_diag_provide_console_line, systemcore_diag_provide_console_error,
      systemcore_diag_provide_crash_info};
  const char *const hub_text_labels[] = {"3.3V Rail", "IO Rate", "Console", "Error", "Crash"};
  for (int i = 0; i < 5; ++i) {
    const WidgetDescriptor &wd = hh->widgets[4 + i];
    TEST_ASSERT_EQUAL(WidgetType::kLocalKeyValue, wd.type);
    TEST_ASSERT_NULL(wd.topic);
    TEST_ASSERT_TRUE(wd.provider == hub_texts[i]);
    TEST_ASSERT_EQUAL_STRING(hub_text_labels[i], wd.label);
    // Only the three console kinds carry long text: they wrap onto a second line in the small font.
    TEST_ASSERT_EQUAL_INT(i >= 2, wd.wrap_value);
    TEST_ASSERT_EQUAL_INT(i >= 2, wd.compact_text);
  }

  const char *const hub_readouts[] = {"fault_counts", "imu_attitude", "imu_motion", "net_wlan0",
                                      "net_eth0",     "can_fps",      "robot_info", "mc_banks"};
  announce(10, "HubReadouts");
  publish(10, preset_page(6, hub_readouts, 8));
  poll_at(1018);
  const PageDescriptor *hr = registered("HubReadouts");
  TEST_ASSERT_NOT_NULL_MESSAGE(hr, status().c_str());
  TEST_ASSERT_EQUAL_UINT8(8, hr->widget_count);
  const readout_provider_t hub_readout_providers[] = {
      systemcore_diag_provide_fault_counts, systemcore_diag_provide_imu_attitude,
      systemcore_diag_provide_imu_motion,   systemcore_diag_provide_net_wlan0,
      systemcore_diag_provide_net_eth0,     systemcore_diag_provide_can_fps,
      systemcore_diag_provide_robot_info,   systemcore_diag_provide_mc_banks};
  const char *const hub_readout_labels[] = {"Faults",   "IMU",     "IMU Motion", "WiFi",
                                            "Ethernet", "CAN fps", "Robot",      "MC Banks"};
  for (int i = 0; i < 8; ++i) {
    TEST_ASSERT_EQUAL(WidgetType::kLocalReadout, hr->widgets[i].type);
    TEST_ASSERT_NULL(hr->widgets[i].topic);
    TEST_ASSERT_TRUE(hr->widgets[i].readout_provider == hub_readout_providers[i]);
    TEST_ASSERT_EQUAL_STRING(hub_readout_labels[i], hr->widgets[i].label);
  }

  // A topic on any of the seventeen is rejected as forbidden, and the page is not created.
  const char *const hub_kinds[] = {"brownout_ok", "io_link_ok",   "code_ready",   "watchdog_active",
                                   "rail_3v3",    "io_rate",      "console_line", "console_error",
                                   "crash_info",  "fault_counts", "imu_attitude", "imu_motion",
                                   "net_wlan0",   "net_eth0",     "can_fps",      "robot_info",
                                   "mc_banks"};
  announce(11, "HubBad");
  uint32_t bad_at = 1100;
  for (const char *kind : hub_kinds) {
    std::string bad = preset_page(7, &kind, 1);
    bad.insert(bad.find("\"landscape\":{\"at\""), "\"topic\":\"/A\",");
    publish(11, bad);
    poll_at(bad_at += 10);
    TEST_ASSERT_NULL_MESSAGE(registered("HubBad"), kind);
    TEST_ASSERT_TRUE_MESSAGE(status_has("widgets[0].topic"), kind);
  }

  // A CANivore takes no topic and needs its CANbus name as the label: the card is given the board's own
  // provider, and the name arrives as the label.
  announce(12, "Canivore");
  publish(12,
          "{\"version\":1,\"order\":7,\"landscape\":{\"grid\":[8,4]},\"portrait\":\"same\","
          "\"widgets\":[{\"type\":\"canivore\",\"label\":\"canfd\","
          "\"landscape\":{\"at\":[0,0],\"size\":[2,1]}}]}");
  poll_at(bad_at += 10);
  const PageDescriptor *civ = registered("Canivore");
  TEST_ASSERT_NOT_NULL_MESSAGE(civ, status().c_str());
  TEST_ASSERT_EQUAL(WidgetType::kLocalCanivoreStatus, civ->widgets[0].type);
  TEST_ASSERT_NULL(civ->widgets[0].topic);
  TEST_ASSERT_EQUAL_STRING("canfd", civ->widgets[0].label);
  TEST_ASSERT_TRUE(civ->widgets[0].canivore_status_provider ==
                   systemcore_diag_provide_canivore_status);
  publish(12,
          "{\"version\":1,\"order\":7,\"landscape\":{\"grid\":[8,4]},\"portrait\":\"same\","
          "\"widgets\":[{\"type\":\"canivore\","
          "\"landscape\":{\"at\":[0,0],\"size\":[2,1]}}]}");
  poll_at(bad_at += 10);
  TEST_ASSERT_TRUE_MESSAGE(status_has("widgets[0].label"),
                           "a canivore without its name is rejected");

  announce(6, "AlertPage");
  publish(6,
          "{\"version\":1,\"order\":2,\"landscape\":{\"grid\":[8,4]},\"portrait\":{\"grid\":[4,8]},"
          "\"widgets\":[{\"type\":\"alert_count\",\"landscape\":{\"at\":[0,0],\"size\":[4,1]},"
          "\"portrait\":{\"at\":[0,0],\"size\":[4,1]}}]}");
  poll_at(1020);
  const PageDescriptor *alerts = registered("AlertPage");
  TEST_ASSERT_NOT_NULL(alerts);
  TEST_ASSERT_EQUAL(WidgetType::kAlertCount, alerts->widgets[0].type);
  TEST_ASSERT_EQUAL_STRING("Alert Count", alerts->widgets[0].label);
}

// A bad definition is reported with its path; an invalid update keeps the
// previous good version.
// BEHAVIOR: LOADER-002
static void test_an_invalid_update_keeps_the_previous_version(void) {
  announce(5, "Shot");
  publish(5, "{\"version\":1}");
  poll_at(1010);
  TEST_ASSERT_EQUAL_size_t(0, registered_count());
  TEST_ASSERT_TRUE(status_has("\"Shot\":\"order: required\""));

  publish(5, page_json(0, "Good"));
  poll_at(1020);
  TEST_ASSERT_EQUAL_STRING("Good", registered("Shot")->widgets[0].label);

  std::string bad = page_json(0, "Bad");
  bad.replace(bad.find("[8,4]"), 5, "[9,4]");
  publish(5, bad);
  poll_at(1030);
  TEST_ASSERT_EQUAL_STRING("Good", registered("Shot")->widgets[0].label);
  TEST_ASSERT_TRUE(status_has("landscape.grid[0]: 9 is out of range 1..8 (previous kept)"));
}

// An unchanged republish (any whitespace) changes nothing: no re-registration,
// no rebuild.
// BEHAVIOR: LOADER-002
static void test_an_unchanged_republish_changes_nothing(void) {
  announce(5, "Shot");
  publish(5, page_json(0, "Speed"));
  poll_at(1010);
  fake_page_manager_set_active("Shot");
  const int registrations = bench_register_count();
  const int replaces = fake_page_manager_replace_count(false);
  publish(5, "  " + page_json(0, "Speed") + "\n");
  poll_at(1020);
  poll_at(2000);
  TEST_ASSERT_EQUAL_INT(registrations, bench_register_count());
  TEST_ASSERT_EQUAL_INT(replaces, fake_page_manager_replace_count(false));
}

// The page on screen is rebuilt in place by the poll (never in the receive
// path), at most every PAGE_LOADER_REBUILD_INTERVAL_MS, and the latest wins.
// BEHAVIOR: LOADER-003
static void test_the_page_on_screen_is_rebuilt_in_place_rate_limited(void) {
  announce(5, "Shot");
  publish(5, page_json(0, "v0"));
  poll_at(1010);
  fake_page_manager_set_active("Shot");

  publish(5, page_json(0, "v1"));
  TEST_ASSERT_EQUAL_STRING("v0", registered("Shot")->widgets[0].label);  // not yet
  poll_at(1020);
  TEST_ASSERT_EQUAL_INT(1, fake_page_manager_replace_count(true));
  TEST_ASSERT_EQUAL_STRING("v1", registered("Shot")->widgets[0].label);

  // A robot republishing a changing page every 20 ms for a second.
  for (int i = 2; i < 52; ++i) {
    char label[8];
    snprintf(label, sizeof(label), "v%d", i);
    publish(5, page_json(0, label));
    poll_at(1020 + static_cast<uint32_t>(i - 1) * 20);
  }
  poll_at(3000);
  const int rebuilds = fake_page_manager_replace_count(true);
  TEST_ASSERT_TRUE_MESSAGE(rebuilds <= 4, "rebuilt more than every 500 ms");
  TEST_ASSERT_EQUAL_STRING("v51", registered("Shot")->widgets[0].label);
}

// A page not on screen is updated without a rebuild.
// BEHAVIOR: LOADER-003
static void test_a_page_off_screen_is_updated_without_a_rebuild(void) {
  announce(5, "Shot");
  publish(5, page_json(0, "v0"));
  poll_at(1010);
  publish(5, page_json(0, "v1"));
  poll_at(1020);
  TEST_ASSERT_EQUAL_STRING("v1", registered("Shot")->widgets[0].label);
  TEST_ASSERT_EQUAL_INT(0, fake_page_manager_replace_count(true));
}

// An empty value removes the page at once; the key stays with its status.
// BEHAVIOR: LOADER-004
static void test_an_empty_value_removes_the_page(void) {
  announce(5, "Shot");
  publish(5, page_json(0, "Speed"));
  poll_at(1010);
  publish(5, "");
  poll_at(1020);
  TEST_ASSERT_EQUAL_size_t(0, registered_count());
  TEST_ASSERT_TRUE(status_has("\"Shot\":\"no page (published as \\\"\\\")\""));
  publish(5, page_json(0, "Back"));
  poll_at(1030);
  TEST_ASSERT_NOT_NULL(registered("Shot"));
}

// An unannounced page stays for a grace period, so a publisher restarting
// keeps it; past the grace it goes, key and all.
// BEHAVIOR: LOADER-004
static void test_an_unannounced_page_goes_after_a_grace_period(void) {
  announce(5, "Shot");
  publish(5, page_json(0, "Speed"));
  poll_at(1010);
  unannounce(5, "Shot");
  poll_at(1010 + PAGE_LOADER_UNANNOUNCE_GRACE_MS - 100);
  TEST_ASSERT_NOT_NULL(registered("Shot"));
  announce(9, "Shot");  // back, under a new id
  poll_at(1010 + PAGE_LOADER_UNANNOUNCE_GRACE_MS + 500);
  TEST_ASSERT_NOT_NULL(registered("Shot"));

  unannounce(9, "Shot");
  poll_at(5000);
  poll_at(5000 + PAGE_LOADER_UNANNOUNCE_GRACE_MS);
  TEST_ASSERT_EQUAL_size_t(0, registered_count());
  TEST_ASSERT_FALSE(status_has("Shot"));
}

// Across a reconnect pages stay; an unchanged republish rebuilds nothing; a
// page the server does not announce again is swept once announces go quiet.
// BEHAVIOR: LOADER-004
static void test_a_reconnect_keeps_pages_and_sweeps_the_missing_ones(void) {
  announce(5, "Kept");
  announce(6, "Gone");
  publish(5, page_json(0, "K"));
  publish(6, page_json(1, "G"));
  poll_at(1010);
  fake_page_manager_set_active("Kept");
  TEST_ASSERT_EQUAL_size_t(2, registered_count());
  const int registrations = bench_register_count();

  fake_nt4_set_connected(false);  // a robot-code restart restarts the server
  poll_at(2000);
  poll_at(4000);
  TEST_ASSERT_EQUAL_size_t(2, registered_count());

  fake_nt4_set_connected(true);
  poll_at(5000);
  announce(15, "Kept");  // new ids in the new connection
  publish(15, page_json(0, "K"));
  poll_at(5100);
  TEST_ASSERT_EQUAL_INT_MESSAGE(registrations, bench_register_count(),
                                "an unchanged page was re-registered after a reconnect");
  TEST_ASSERT_EQUAL_INT(0, fake_page_manager_replace_count(false));
  poll_at(5000 + PAGE_LOADER_SWEEP_MIN_MS - 100);
  TEST_ASSERT_EQUAL_size_t(2, registered_count());  // still within the window
  poll_at(5000 + PAGE_LOADER_SWEEP_MIN_MS + 100);
  TEST_ASSERT_EQUAL_size_t(1, registered_count());
  TEST_ASSERT_NOT_NULL(registered("Kept"));
  TEST_ASSERT_FALSE(status_has("Gone"));
}

// The sweep waits while page topics keep being announced.
// BEHAVIOR: LOADER-004
static void test_the_sweep_waits_for_announces_to_go_quiet(void) {
  announce(5, "Late");
  publish(5, page_json(0, "L"));
  poll_at(1010);
  fake_nt4_set_connected(false);
  poll_at(2000);
  fake_nt4_set_connected(true);
  poll_at(3000);
  announce(20, "Other");  // announces still arriving at +2.9 s
  poll_at(5900);
  announce(21, "Late");  // the late one, re-announced at +3.5 s
  poll_at(6500);
  poll_at(6500 + PAGE_LOADER_SWEEP_QUIET_MS + 100);
  TEST_ASSERT_NOT_NULL(registered("Late"));
}

// At most PAGE_LOADER_MAX_PAGES pages; the next one is reported, not dropped silently.
// BEHAVIOR: LOADER-005
static void test_a_page_over_the_limit_is_reported(void) {
  const uint32_t extra = PAGE_LOADER_MAX_PAGES;  // the first page over the limit
  char key[16];
  for (uint32_t i = 0; i <= extra; ++i) {
    snprintf(key, sizeof(key), "P%u", (unsigned)i);
    announce(10 + i, key);
    publish(10 + i, page_json(static_cast<int>(i), key));
  }
  poll_at(1010);
  TEST_ASSERT_EQUAL_size_t(PAGE_LOADER_MAX_PAGES, registered_count());
  char want[96];
  snprintf(want, sizeof(want), "\"P%u\":\"not shown: the board holds at most %d custom pages\"",
           (unsigned)extra, PAGE_LOADER_MAX_PAGES);
  TEST_ASSERT_TRUE(status_has(want));
  // Freeing one makes room for it on its next publish.
  publish(10, "");
  snprintf(key, sizeof(key), "P%u", (unsigned)extra);
  publish(10 + extra, page_json(static_cast<int>(extra), key));
  poll_at(1020);
  poll_at(1030);
  publish(10 + extra, page_json(static_cast<int>(extra) + 1, key));
  poll_at(1040);
  TEST_ASSERT_NOT_NULL(registered(key));
}

// Bad keys (a camera's "Cam:" prefix included), built-in keys and non-string
// topics are reported per key.
// BEHAVIOR: LOADER-005, CAM-DISC-005
static void test_keys_and_types_are_checked(void) {
  announce(5, "Cam:Front");
  announce(6, "FMS");
  announce(7, "Count", "int");
  publish(5, page_json(0, "x"));
  publish(6, page_json(0, "x"));
  poll_at(1010);
  TEST_ASSERT_EQUAL_size_t(0, registered_count());
  TEST_ASSERT_TRUE(status_has("\"Cam:Front\":\"key: starts with"));
  TEST_ASSERT_TRUE(status_has("\"FMS\":\"key: the same as a built-in page\""));
  TEST_ASSERT_TRUE(status_has("\"Count\":\"must be published as a string (announced as int)\""));
}

// Page topics over the tracked number are noted.
// BEHAVIOR: LOADER-005
static void test_untracked_topics_are_noted(void) {
  for (uint32_t i = 0; i < PAGE_LOADER_MAX_KEYS + 1; ++i) {
    char key[16];
    snprintf(key, sizeof(key), "K%u", (unsigned)i);
    announce(50 + i, key);
  }
  char note[96];
  snprintf(note, sizeof(note), "1 page topic(s) over the %d the board tracks were ignored",
           PAGE_LOADER_MAX_KEYS);
  TEST_ASSERT_TRUE(status_has(note));
}

// The status is valid JSON with its strings escaped, and never over the publish limit.
// BEHAVIOR: LOADER-001
static void test_the_status_is_escaped_and_bounded(void) {
  announce(5, "Shot");
  publish(5,
          "{\"version\":1,\"order\":0,\"landscape\":{\"grid\":[8,4]},\"portrait\":\"same\","
          "\"widgets\":[{\"type\":\"swerve_chassis\"}]}");
  poll_at(1010);
  TEST_ASSERT_TRUE(status_has("\\\"swerve_chassis\\\" is only for built-in pages"));
  for (uint32_t i = 0; i < PAGE_LOADER_MAX_KEYS; ++i) {
    char key[40];
    snprintf(key, sizeof(key), "VeryLongPageKeyNumber%010u", (unsigned)i);
    announce(60 + i, key);
    publish(60 + i, "{\"version\":1,\"widgets\":[{\"type\":\"not_a_real_widget_kind_at_all\"}]}");
  }
  char buf[NT4_STRING_PUBLISH_MAX + 1];
  const size_t len = page_loader_format_status(buf, sizeof(buf));
  TEST_ASSERT_TRUE(len <= NT4_STRING_PUBLISH_MAX);
  TEST_ASSERT_EQUAL_CHAR('{', buf[0]);
  TEST_ASSERT_EQUAL_CHAR('}', buf[len - 1]);
}

// A value of another type for a page topic is reported.
// BEHAVIOR: LOADER-005
static void test_a_value_of_another_type_is_reported(void) {
  announce(5, "Shot");
  const uint8_t frame[] = {0x94, 0x05, 0x00, 0x02, 0x07};  // int 7
  nt4_binary_frame_stats_t stats = {};
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(frame, sizeof(frame), &stats));
  TEST_ASSERT_TRUE(status_has("must be published as a string (got NT4 type 2)"));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_valid_definition_becomes_a_page);
  RUN_TEST(test_a_long_pretty_printed_definition_arrives_whole);
  RUN_TEST(test_descriptors_follow_the_definition);
  RUN_TEST(test_pages_are_ordered_and_hidden_is_carried);
  RUN_TEST(test_pages_never_share_an_order);
  RUN_TEST(test_presets_are_wired_to_the_boards_own_sources);
  RUN_TEST(test_an_invalid_update_keeps_the_previous_version);
  RUN_TEST(test_an_unchanged_republish_changes_nothing);
  RUN_TEST(test_the_page_on_screen_is_rebuilt_in_place_rate_limited);
  RUN_TEST(test_a_page_off_screen_is_updated_without_a_rebuild);
  RUN_TEST(test_an_empty_value_removes_the_page);
  RUN_TEST(test_an_unannounced_page_goes_after_a_grace_period);
  RUN_TEST(test_a_reconnect_keeps_pages_and_sweeps_the_missing_ones);
  RUN_TEST(test_the_sweep_waits_for_announces_to_go_quiet);
  RUN_TEST(test_a_page_over_the_limit_is_reported);
  RUN_TEST(test_keys_and_types_are_checked);
  RUN_TEST(test_untracked_topics_are_noted);
  RUN_TEST(test_the_status_is_escaped_and_bounded);
  RUN_TEST(test_a_value_of_another_type_is_reported);
  return UNITY_END();
}
