#include "sim_board.h"

#include <cstdio>
#include <cstring>
#include <vector>

#include "lvgl.h"

#include "alerts/alerts_protocol.h"
#include "alerts/alerts_table.h"
#include "app_loop_ui.h"
#include "board/board.h"
#include "board_amoled164_mappings.h"
#include "boot_trace.h"
#include "diagnostics/diagnostics.h"
#include "robot_contact/robot_contact.h"
#include "drive/nt4_server_sim.h"
#include "drivers/amoled164/ft3168_touch.h"
#include "fake_nt4_real_table.h"
#include "pages/page_request.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_announce.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_topics.h"
#include "camera/camera_pages.h"
#include "pages/excluded_pages_feed.h"
#include "pkg_version/pkg_version_client.h"
#include "pages/page_loader.h"
#include "pages/page_manager.h"
#include "widgets/page_modal.h"
#include "pages/page_registry.h"
#include "sim_touch.h"
#include "log_store/log_export.h"
#include "log_store/log_fetch.h"
#include "log_store/log_sink.h"
#include "log_store/log_store.h"
#include "systemcore_control/systemcore_control_client.h"
#include "widgets/lv_theme_canary.h"

extern "C" {
#include "unity.h"
}

namespace {

std::vector<uint16_t> g_framebuffer;
FT3168Touch *g_touch = nullptr;
bool g_booted = false;
uint32_t g_next_topic_id = 200;

uint32_t g_frames_flushed = 0;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  ++g_frames_flushed;
  lv_display_flush_ready(display);
}

uint32_t tick_cb() {
  return static_cast<uint32_t>(g_drive_clock_us / 1000);
}

}  // namespace

// ---- the board interface the firmware reaches the hardware through ------------------------------
// The null board (tests/fakes/boards/null_board/) supplies every function of board.h; these are the ones
// this world replaces: the real touch driver's gesture and hold, and the diagnostics readouts.

BoardGesture canary_board_poll() {
  return amoled164_board_gesture(g_touch->take_gesture());
}

BoardHold canary_board_hold() {
  BoardHold hold;
  if (g_touch->hold_in_progress()) {
    hold.active = true;
    hold.held_ms = g_touch->held_ms(lv_tick_get());
    hold.x = g_touch->hold_x();
    hold.y = g_touch->hold_y();
  }
  return hold;
}

bool canary_board_diagnostics_orientation(char *out, size_t out_size) {
  std::snprintf(out, out_size, "landscape");
  return true;
}
bool canary_board_diagnostics_touch_status(char *out, size_t out_size) {
  std::snprintf(out, out_size, "ok");
  return true;
}

// ---- the Systemcore control client and the bootsel trigger the System menu reaches --------------

bool systemcore_control_available() {
  return true;
}
systemcore_control::Failure systemcore_control_request(systemcore_control::Command) {
  return systemcore_control::Failure::kOk;
}
void systemcore_control_poll() {}
systemcore_control::State systemcore_control_state() {
  return systemcore_control::State::kIdle;
}
systemcore_control::Failure systemcore_control_failure() {
  return systemcore_control::Failure::kOk;
}
void systemcore_control_clear() {}
bool bootsel_trigger_enter() {
  return true;  // the flows never arm the robot-enabled state, so the reboot path is always accepted
}
void bootsel_trigger_poll() {}

// ---- the saved-logs store, its fetch and its export mode (src/log_store/) --------------------------------
// Three saved bundles and room for more; a fetch that never starts, so the flows only reach the row.

bool log_sink_enabled() {
  return true;
}
size_t log_sink_count() {
  return 3;
}
bool log_sink_on_sd() {
  return false;
}
void log_sink_refresh() {}
uint32_t log_store_free_bytes() {
  return 8u * 1024u * 1024u;
}
uint8_t log_store_died_stage() {
  return 0;
}
log_fetch::Failure log_fetch_start() {
  return log_fetch::Failure::kOk;
}
log_fetch::Phase log_fetch_phase() {
  return log_fetch::Phase::kIdle;
}
log_fetch::Failure log_fetch_failure() {
  return log_fetch::Failure::kOk;
}
uint32_t log_fetch_percent() {
  return 0;
}
void log_fetch_clear() {}
void log_fetch_poll() {}
void log_triggers_poll() {}
bool log_export_enter() {
  return true;
}

// ---- the main-loop glue the shared slice calls (src/network/, src/boot_trace.h) -------------------
// app_loop_ui_step() (src/app_loop_ui.cpp) also runs the candidate rotation and leaves boot-trace
// marks; their real homes need lwIP/TinyUSB and the watchdog, so the sim's answers are no-ops.

void usb_netif_poll_rotation() {}
void boot_trace_mark(const char *) {}

// ---- the world ----------------------------------------------------------------------------------------

// A sim board is one board; what it serves on the wire is test_nt4_solo's and test_nt4_ws_tx's.
extern "C" void nt4_solo_poll(uint32_t) {}

namespace sim {

void boot() {
  TEST_ASSERT_FALSE(g_booted);
  g_booted = true;

  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_display_t *display = lv_display_create(kWidth, kHeight);
  g_framebuffer.assign(static_cast<size_t>(kWidth) * kHeight, 0);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  nt4_topics_reset();
  nt4_topics_set_clock([]() -> uint32_t { return static_cast<uint32_t>(g_drive_clock_us / 1000); });
  g_drive_clock_us = static_cast<uint64_t>(drive::kBootMs) * 1000;
  drive_fake_set_connected(false);
  alerts_table_reset();
  page_modal_reset();

  // The touch driver registers its LVGL pointer indev exactly as the board does.
  g_touch = new FT3168Touch();
  TEST_ASSERT_TRUE(g_touch->init());
  g_touch->register_indev();

  page_manager_init(lv_screen_active(), kBuiltinPages, kBuiltinPageCount);
  excluded_pages_feed_init();
  page_loader_init();
  camera_pages_init();
  robot_contact_init();
  // The first iterations of the main loop: the splash is built and drawn.
  run_ms(20);
}

// One main-loop iteration: the order-critical slice (page loader and camera discovery, the
// board's gesture into the router, the System menu, the diagnostics exit, the page manager, the
// display policy, LVGL last) is shared with the firmware — app_loop_ui_step()
// (src/app_loop_ui.cpp) is the same function src/main.cpp's loop calls, so the order cannot
// drift. tests/scripts/test_sim_loop_order.py enforces the wiring.
static void loop_iteration() {
  g_drive_clock_us += 1000;
  app_loop_ui_step(now_ms());
}

void run_ms(uint32_t ms) {
  for (uint32_t i = 0; i < ms; ++i) {
    loop_iteration();
  }
}

bool run_until(const std::function<bool()> &done, uint32_t max_ms) {
  for (uint32_t i = 0; i < max_ms; ++i) {
    if (done()) {
      return true;
    }
    loop_iteration();
  }
  return done();
}

uint32_t frames_flushed() {
  return g_frames_flushed;
}

uint32_t now_ms() {
  return static_cast<uint32_t>(g_drive_clock_us / 1000);
}

// ---- NT4 ----------------------------------------------------------------------------------------------

void connect() {
  drive_fake_set_connected(true);
  nt4_clock_sync_reset();
  robot_contact_init();
}

void disconnect() {
  drive_fake_set_connected(false);
}

static uint32_t announce(const std::string &name, const char *type) {
  const uint32_t id = g_next_topic_id++;
  char text[512];
  std::snprintf(text, sizeof(text),
                "[{\"method\":\"announce\",\"params\":{\"id\":%lu,\"name\":\"%s\",\"type\":\"%s\","
                "\"pubuid\":1,\"properties\":{}}}]",
                static_cast<unsigned long>(id), name.c_str(), type);
  nt4_announce_apply_text(text);
  return id;
}

static void deliver(const drive::Bytes &frame) {
  nt4_binary_frame_stats_t stats = {};
  TEST_ASSERT_TRUE(nt4_binary_frame_apply(frame.data(), frame.size(), &stats));
}

// A value stamped after everything the board has seen: the table keeps the newest.
static uint64_t stamp() {
  return g_drive_clock_us + drive::kServerOffsetUs;
}

// The common ActivePage, as a robot program writes it: through the real announce parser and frame
// decoder.
void robot_selects_page(const char *key) {
  const uint32_t id = announce(NT4_ACTIVE_PAGE_TOPIC, "string");
  drive::Bytes frame;
  drive::put_record_head(frame, id, stamp(), drive::kTypeString);
  drive::put_str(frame, key);
  deliver(frame);
}

void robot_publishes_page(const char *key, const std::string &json) {
  const uint32_t id = announce(std::string(PAGE_LOADER_TOPIC_PREFIX) + key, "json");
  drive::Bytes frame;
  drive::put_record_head(frame, id, stamp(), drive::kTypeString);
  // str32: a page document is longer than a str8 can carry.
  frame.push_back(0xDB);
  for (int shift = 24; shift >= 0; shift -= 8) {
    frame.push_back(static_cast<uint8_t>((json.size() >> shift) & 0xFF));
  }
  frame.insert(frame.end(), json.begin(), json.end());
  deliver(frame);
}

void robot_excludes_pages(const std::vector<std::string> &keys) {
  static uint32_t id = 0;
  if (id == 0) {
    id = announce(NT4_EXCLUDED_PAGES_TOPIC, "string[]");
  }
  drive::Bytes frame;
  drive::put_record_head(frame, id, stamp(), drive::kTypeStringArray);
  frame.push_back(static_cast<uint8_t>(0x90 | keys.size()));  // fixarray
  for (const std::string &key : keys) {
    drive::put_str(frame, key.c_str());
  }
  deliver(frame);
}

void robot_publishes_control_word(uint64_t word) {
  static uint32_t id = 0;
  if (id == 0) {
    id = announce(robot_contact::kControlWordTopic, "struct:ControlWord");
  }
  uint8_t raw[8];
  std::memcpy(raw, &word, sizeof(raw));
  drive::Bytes frame;
  drive::put_record_head(frame, id, stamp(), drive::kTypeRaw);
  drive::put_bin(frame, raw, sizeof(raw));
  deliver(frame);
}

void robot_publishes_camera(const char *name) {
  const uint32_t id = announce(std::string("/CameraPublisher/") + name + "/streams", "string[]");
  drive::Bytes frame;
  drive::put_record_head(frame, id, stamp(), drive::kTypeStringArray);
  frame.push_back(0x91);
  drive::put_str(frame, "mjpg:http://10.0.0.2:1181/?action=stream");
  deliver(frame);
}

void set_active_alerts(int count) {
  alerts_table_reset();
  for (int i = 0; i < count; ++i) {
    char path[32];
    std::snprintf(path, sizeof(path), "Alerts/0/alert-%d", i);
    alerts_table_apply(ALERTS_MSG_PATH, static_cast<uint64_t>(i + 1),
                       reinterpret_cast<const uint8_t *>(path), std::strlen(path));
    const char *text = "Something is wrong";
    alerts_table_apply(ALERTS_MSG_TEXT, static_cast<uint64_t>(i + 1),
                       reinterpret_cast<const uint8_t *>(text), std::strlen(text));
    uint8_t payload[8] = {0, 0, 0, 0, 0, 0, 0, 1};
    alerts_table_apply(ALERTS_MSG_ACTIVE, static_cast<uint64_t>(i + 1), payload, sizeof(payload));
  }
}

// ---- looking at the screen --------------------------------------------------------------------------------

const char *active_page() {
  return page_manager_active_page_key();
}

std::string requested_page() {
  char value[64] = {};
  PageRequestRefs refs = {};
  page_request_get(refs, value, sizeof(value));
  return value;
}

static lv_obj_t *find_label_in(lv_obj_t *root, const char *text) {
  if (root == nullptr) {
    return nullptr;
  }
  if (lv_obj_check_type(root, &lv_label_class) && !lv_obj_has_flag(root, LV_OBJ_FLAG_HIDDEN)) {
    const char *shown = lv_label_get_text(root);
    if (shown != nullptr && std::strcmp(shown, text) == 0) {
      return root;
    }
  }
  const uint32_t count = lv_obj_get_child_count(root);
  for (uint32_t i = 0; i < count; ++i) {
    if (lv_obj_t *found = find_label_in(lv_obj_get_child(root, static_cast<int32_t>(i)), text)) {
      return found;
    }
  }
  return nullptr;
}

lv_obj_t *find_label(const char *text) {
  if (lv_obj_t *found = find_label_in(lv_layer_top(), text)) {
    return found;
  }
  return find_label_in(lv_screen_active(), text);
}

bool on_screen(const char *text) {
  return find_label(text) != nullptr;
}

void center_of(lv_obj_t *obj, int32_t *x, int32_t *y) {
  lv_area_t area;
  lv_obj_get_coords(obj, &area);
  *x = (area.x1 + area.x2) / 2;
  *y = (area.y1 + area.y2) / 2;
}

uint32_t screen_hash() {
  uint32_t hash = 2166136261u;  // FNV-1a over the RGB565 framebuffer
  for (uint16_t pixel : g_framebuffer) {
    hash = (hash ^ (pixel & 0xFF)) * 16777619u;
    hash = (hash ^ (pixel >> 8)) * 16777619u;
  }
  return hash;
}

void render() {
  run_ms(1700);
}

bool animating() {
  return lv_anim_count_running() != 0;
}

bool settle(uint32_t max_ms) {
  return run_until([] { return !animating(); }, max_ms);
}

// ---- the finger ------------------------------------------------------------------------------------------------

// The touch controller is read every kTouchReadPeriodMs; a finger movement is a position at one read.
static void finger_to(int32_t x, int32_t y) {
  sim_touch::set_finger(true, x, y);
}

void lift() {
  sim_touch::set_finger(false, 0, 0);
  run_ms(kTouchReadPeriodMs * 2);  // the controller reports no finger at its next read
}

void press_and_hold(int32_t x, int32_t y, uint32_t hold_ms) {
  finger_to(x, y);
  run_ms(hold_ms);
}

void tap(int32_t x, int32_t y, uint32_t hold_ms) {
  press_and_hold(x, y, hold_ms);
  lift();
}

void swipe_from(int32_t x, int32_t y, Swipe dir, int32_t distance_px, uint32_t duration_ms) {
  int32_t dx = 0;
  int32_t dy = 0;
  switch (dir) {
    case Swipe::kLeft:
      dx = -distance_px;
      break;
    case Swipe::kRight:
      dx = distance_px;
      break;
    case Swipe::kUp:
      dy = -distance_px;
      break;
    case Swipe::kDown:
      dy = distance_px;
      break;
  }
  const int32_t steps = duration_ms / kTouchReadPeriodMs > 0
                            ? static_cast<int32_t>(duration_ms / kTouchReadPeriodMs)
                            : 1;
  finger_to(x, y);
  run_ms(kTouchReadPeriodMs);
  for (int32_t step = 1; step <= steps; ++step) {
    finger_to(x + dx * step / steps, y + dy * step / steps);
    run_ms(kTouchReadPeriodMs);
  }
  lift();
}

void swipe(Swipe dir, int32_t distance_px, uint32_t duration_ms) {
  // Start so the finger stays on the glass: from the side the swipe heads away from.
  int32_t x = kWidth / 2;
  int32_t y = kHeight / 2;
  switch (dir) {
    case Swipe::kLeft:
      x += distance_px / 2;
      break;
    case Swipe::kRight:
      x -= distance_px / 2;
      break;
    case Swipe::kUp:
      y += distance_px / 2;
      break;
    case Swipe::kDown:
      y -= distance_px / 2;
      break;
  }
  swipe_from(x, y, dir, distance_px, duration_ms);
}

}  // namespace sim

// The simulated board is on a Systemcore with the Canary package, so every built-in page is there.
bool pkg_version_client_package_installed() {
  return true;
}
