// promo_render: plays a scenario script through the REAL firmware page code and writes video frames.
//
// What is real: page_manager + page_registry + every NT4-bound widget, the real NT4 announce / binary-frame
// decoders and topic table (fed by tests/drive/nt4_server_sim.h, the same simulated robot server
// test_scripted_drive uses), the real swipe-navigation rules (pages/swipe_tiers.h), the real page slide
// animation, the real LVGL pointer input (a tap really presses the real card), the real theme.
// What is stand-in: the lwIP transport (promo_nt4_table.cpp), the Systemcore / radio / diagnostics rows
// (promo_providers.cpp: scripted or played back from a hardware capture) and the camera picture, which the
// firmware draws on core1 straight to the panel and which is therefore blitted here from a raw footage file.
//
// Time is a hand-driven clock, so a run is deterministic and takes no wall-clock time: the same scenario
// always produces the same frames. See tools/promo/README.md for the scenario language.
//
//   promo_render <scenario.txt> --out <frames.rgb|-> --events <events.json>
//                [--fps 60] [--portrait] [--until <ms>]
//                [--camera-raw <file> --camera-size WxH --camera-fps N]
//
// Frames are tightly packed RGB888, one after another, `width x height` each (see events.json).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

#include "lvgl.h"

#include "board/board_info.h"
#include "canary_nt4/nt4_canary_publishers.h"
#include "drive/nt4_server_sim.h"

#include "camera/camera_layout.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_topics.h"
#include "nt4_widgets/nt4_camera_stream.h"
#include "pages/page_def_json.h"
#include "pages/page_manager.h"
#include "pages/page_registry.h"
#include "pages/page_transition.h"
#include "pages/swipe_tiers.h"
#include "robot_contact/robot_state.h"
#include "system_menu/system_menu_state.h"
#include "widgets/lv_hold_ring.h"
#include "system_menu/lv_system_menu.h"
#include "widgets/lv_theme_canary.h"

#include "fake_nt4_real_table.h"

extern "C" {
#include "alerts/alerts_protocol.h"
#include "alerts/alerts_table.h"
#include "robot_contact/robot_contact.h"
}

// Hooks defined by promo_providers.cpp / promo_nt4_table.cpp.
bool promo_provider_set(const char *key, const char *value);
void promo_can_set(int bus, const char *state, double utilization_percent, bool fd);
extern "C" {
unsigned promo_published_count(void);
const char *promo_published_topic(void);
const char *promo_published_value(void);
}

namespace {

constexpr int32_t kLandscapeWidth = canary_board_info().default_width;
constexpr int32_t kLandscapeHeight = canary_board_info().default_height;

// ---- LVGL display + pointer -----------------------------------------------------------------

std::vector<uint16_t> g_framebuffer;
int32_t g_width = kLandscapeWidth;
int32_t g_height = kLandscapeHeight;
lv_display_t *g_display = nullptr;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}
uint32_t tick_cb() {
  return static_cast<uint32_t>(g_drive_clock_us / 1000);
}

lv_point_t g_pointer = {0, 0};
bool g_pointer_down = false;
void indev_read_cb(lv_indev_t *, lv_indev_data_t *data) {
  data->point = g_pointer;
  data->state = g_pointer_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

// ---- script ---------------------------------------------------------------------------------

std::string decode_percent(const std::string &in) {
  std::string out;
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] == '%' && i + 2 < in.size() + 0 &&
        std::isxdigit(static_cast<unsigned char>(in[i + 1])) &&
        std::isxdigit(static_cast<unsigned char>(in[i + 2]))) {
      out.push_back(static_cast<char>(std::strtol(in.substr(i + 1, 2).c_str(), nullptr, 16)));
      i += 2;
    } else {
      out.push_back(in[i]);
    }
  }
  return out;
}

const std::set<std::string> kPromoVerbs = {
    "defpage", "defwidget",  "publishpages", "camerapage", "camera",  "swipe", "tap",
    "mark",    "prov",       "can",          "alert",      "set",     "gen",   "accent",
    "end",     "disconnect", "drag",         "menuopen",   "menuhold"};

// A topic the scenario keeps moving: kSine = mid + amp * sin(2 pi (t / period + phase)); kRamp = start
// falling at `amp` per second down to `mid` (a match clock), counted from the line's own time.
struct GeneratedValue {
  enum Kind { kSine, kRamp } kind;
  std::string topic;
  double mid, amp, period_s, phase;
  uint32_t t0_ms;
};

struct PageDef {
  std::string key;
  int cols = 8, rows = 4;
  std::vector<WidgetDescriptor> widgets;
};

// ---- run state ------------------------------------------------------------------------------

std::vector<GeneratedValue> g_generated;
std::deque<std::string> g_strings;  // stable storage for descriptor text
std::vector<PageDef> g_defs;
std::deque<std::vector<WidgetDescriptor>> g_widget_arrays;
std::vector<PageDescriptor> g_custom_pages;
std::vector<PageDescriptor> g_camera_pages;
std::deque<std::vector<WidgetDescriptor>> g_camera_widget_arrays;

// Camera footage.
// One raw file per camera (--camera-raw, repeatable), each frame g_cam_w x g_cam_h RGB;
// `camerapage <name> <footage index>` ties a camera page to one of them.
std::vector<std::vector<uint8_t>> g_footage;
std::map<std::string, size_t> g_camera_footage;  // page key -> footage index
int g_cam_w = 320, g_cam_h = 200;
double g_cam_fps = 25.0;
bool g_camera_live = false;

// Swipe navigation, as gesture_router.cpp's handle_swipe_navigation() keeps it.
char g_last_requested[32] = "Connecting";

std::string g_events_json;
bool g_first_event = true;
void emit(const std::string &json_object) {
  if (!g_first_event) {
    g_events_json += ",\n";
  }
  g_first_event = false;
  g_events_json += "  " + json_object;
}

std::string q(const std::string &s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\')
      out.push_back('\\');
    out.push_back(c);
  }
  return out + "\"";
}

const char *keep(const std::string &s) {
  g_strings.push_back(s);
  return g_strings.back().c_str();
}

void remember(char *dst, const char *key) {
  std::strncpy(dst, key, 31);
  dst[31] = '\0';
}

page_transition::Direction direction_of(const std::string &d) {
  if (d == "left")
    return page_transition::Direction::kLeft;
  if (d == "right")
    return page_transition::Direction::kRight;
  if (d == "up")
    return page_transition::Direction::kUp;
  return page_transition::Direction::kDown;
}

// gesture_router.cpp's handle_swipe_navigation().
void do_swipe(const std::string &dir) {
  const char *target = nullptr;
  if (dir == "up" || dir == "down") {
    target = swipe_tiers_step_vertical(g_last_requested, dir == "up" ? 1 : -1);
  } else {
    target = swipe_tiers_step(g_last_requested, dir == "left" ? 1 : -1);
  }
  if (target == nullptr || std::strcmp(target, g_last_requested) == 0) {
    std::fprintf(stderr, "[promo] swipe %s: nowhere to go from '%s'\n", dir.c_str(),
                 g_last_requested);
    return;
  }
  page_manager_request_page(target, direction_of(dir));
  remember(g_last_requested, target);
}

void emit_gesture(uint32_t t_ms, const char *type, int x0, int y0, int x1, int y1, int dur_ms,
                  const std::string &dir) {
  char buf[256];
  std::snprintf(buf, sizeof(buf),
                "{\"t\":%u,\"type\":\"%s\",\"dir\":\"%s\",\"x0\":%d,\"y0\":%d,\"x1\":%d,\"y1\":%d,"
                "\"dur\":%d}",
                t_ms, type, dir.c_str(), x0, y0, x1, y1, dur_ms);
  emit(buf);
}

// ---- the System menu ----------------------------------------------------------------------------
//
// `menuopen <x> <y>` is a long press: the finger lands at (x, y), the real hold ring fills from 300 ms,
// and at 700 ms the real LVGL System menu (system_menu/lv_system_menu.cpp) opens, the finger lifting a moment
// later. `menuhold <restart|reboot|update|diag> <ms>` puts the finger on that row for `ms`: the real
// view highlights it, fills it and commits at 1.5 s. What system_menu.cpp does around the view is
// replayed here with the same pure logic: which rows are available (the real ControlWord decode and
// system_menu::availability_reason(), with a Systemcore taken to be answering), the pending action
// ("Sending...", "Requested", then the menu closes), refreshed every 100 ms. The robot's reaction (the
// program restarting, the Systemcore going down) is the scenario's own lines.
struct MenuDemo {
  LVSystemMenu *menu = nullptr;
  LVHoldRing *ring = nullptr;
  system_menu::PendingAction action;
  bool pressing = false;  // the opening long press is in progress
  uint32_t press_t0 = 0;
  bool holding = false;  // a finger is held on a row
  uint32_t hold_end = 0;
  uint32_t commit_t = 0;
  uint32_t next_refresh = 0;
};
MenuDemo g_menu_demo;

robot_contact::RobotState menu_robot_state() {
  uint8_t raw[robot_contact::kControlWordBytes];
  size_t length = 0;
  const bool have = nt4_get_raw("/DriverStation/ControlWord", raw, sizeof(raw), &length);
  return robot_contact::robot_state_from_control_word(have ? raw : nullptr, have ? length : 0);
}

void menu_build_model(LVSystemMenuModel *model) {
  using system_menu::Item;
  const robot_contact::RobotState robot = menu_robot_state();
  for (size_t i = 0; i < system_menu::kItemCount; ++i) {
    const Item item = static_cast<Item>(i);
    LVSystemMenuRow &row = model->rows[i];
    const system_menu::Reason reason = system_menu::availability_reason(item, true, robot, false);
    row.enabled = reason == system_menu::Reason::kNone;
    row.status = reason == system_menu::Reason::kNone ? nullptr : system_menu::reason_text(reason);
    row.busy = false;
    if (g_menu_demo.action.active() && system_menu::needs_hold(item)) {
      row.enabled = false;
      row.status = nullptr;
      if (item == g_menu_demo.action.item()) {
        row.status = g_menu_demo.action.status();
        row.busy = g_menu_demo.action.busy();
      }
    }
  }
  model->firmware = "Running firmware v0.4.0 (a1b2c3d)";
  model->inset_px = 10;
}

void menu_close() {
  if (g_menu_demo.menu != nullptr) {
    delete g_menu_demo.menu;
    g_menu_demo.menu = nullptr;
  }
  g_menu_demo.action.dismiss_result();
}

void menu_on_item(void *, system_menu::Item item) {
  using system_menu::Item;
  if (item == Item::kRestartRobotCode || item == Item::kRebootSystemcore) {
    g_menu_demo.action.start_request(item, static_cast<uint32_t>(g_drive_clock_us / 1000),
                                     systemcore_control::Failure::kOk);
    g_menu_demo.commit_t = static_cast<uint32_t>(g_drive_clock_us / 1000);
  }
  g_menu_demo.next_refresh = 0;
}

void menu_open_view() {
  LVSystemMenuModel model;
  menu_build_model(&model);
  const LVSystemMenuListener listener = {menu_on_item, nullptr, nullptr};
  g_menu_demo.menu = new LVSystemMenu(listener, model);
}

// The row a finger goes to; false if there is no menu or no such row.
bool menu_row_center(const std::string &name, int *x, int *y) {
  using system_menu::Item;
  if (g_menu_demo.menu == nullptr) {
    return false;
  }
  Item item = Item::kRestartRobotCode;
  if (name == "reboot")
    item = Item::kRebootSystemcore;
  else if (name == "update")
    item = Item::kUpdateFirmware;
  else if (name == "diag")
    item = Item::kDiagnostics;
  lv_obj_t *row = g_menu_demo.menu->row(item);
  if (row == nullptr) {
    return false;
  }
  lv_obj_update_layout(g_menu_demo.menu->overlay());
  lv_area_t a;
  lv_obj_get_coords(row, &a);
  *x = (a.x1 + a.x2) / 2;
  *y = (a.y1 + a.y2) / 2;
  return true;
}

// Called every simulated millisecond.
void menu_step(uint32_t t) {
  MenuDemo &m = g_menu_demo;
  if (m.pressing) {
    const uint32_t held = t - m.press_t0;
    if (held >= kHoldFeedbackStartMs && held < kLongPressMs) {
      if (m.ring == nullptr) {
        m.ring = new LVHoldRing(g_pointer.x, g_pointer.y);
      }
      m.ring->set_percent((held - kHoldFeedbackStartMs) * 100 /
                          (kLongPressMs - kHoldFeedbackStartMs));
    }
    if (held >= kLongPressMs && m.menu == nullptr) {
      delete m.ring;
      m.ring = nullptr;
      menu_open_view();
    }
    if (held >= kLongPressMs + 350) {  // the finger lifts a moment after the menu opens
      g_pointer_down = false;
      m.pressing = false;
    }
  }
  if (m.holding && t >= m.hold_end) {
    g_pointer_down = false;
    m.holding = false;
  }
  if (m.menu != nullptr && t >= m.next_refresh) {
    m.next_refresh = t + 100;
    // The request is taken to reach the Systemcore: it is "Requested" 700 ms after it was sent.
    system_menu::ClientReport report;
    report.control = t - m.commit_t >= 700 ? systemcore_control::State::kDone
                                           : systemcore_control::State::kConnecting;
    m.action.tick(t, report);
    if (m.action.close_due(t)) {
      menu_close();
    } else {
      LVSystemMenuModel model;
      menu_build_model(&model);
      m.menu->update(model);
    }
  }
}

void register_pages(bool camera) {
  if (camera) {
    page_manager_register_camera_pages(g_camera_pages.data(), g_camera_pages.size());
  } else {
    page_manager_register_custom_pages(g_custom_pages.data(), g_custom_pages.size());
  }
}

void publish_pages() {
  g_custom_pages.clear();
  g_custom_pages.reserve(g_defs.size());
  for (PageDef &def : g_defs) {
    g_widget_arrays.push_back(def.widgets);
    const std::vector<WidgetDescriptor> &w = g_widget_arrays.back();
    PageDescriptor page{keep(def.key), static_cast<uint8_t>(def.cols),
                        static_cast<uint8_t>(def.rows), w.data(), static_cast<uint8_t>(w.size())};
    g_custom_pages.push_back(page);
  }
  register_pages(false);
}

// The promo scenario's `defwidget` kinds: the custom-page `type` names
// (page_def_json.h), each with the widget it builds and the footprint used when the
// scenario gives "-" for a span.
struct PromoKind {
  page_def_kind_t kind;
  WidgetType type;
  uint8_t col_span;
  uint8_t row_span;
};
constexpr PromoKind kPromoKinds[] = {
    {PAGE_DEF_KIND_BOOLEAN, WidgetType::kNT4BooleanBox, 4, 1},
    {PAGE_DEF_KIND_NUMERIC, WidgetType::kNT4NumericKeyValue, 4, 1},
    {PAGE_DEF_KIND_STRING, WidgetType::kNT4StringKeyValue, 4, 1},
    {PAGE_DEF_KIND_POSE2D, WidgetType::kNT4Pose2d, 4, 1},
    {PAGE_DEF_KIND_VOLTAGE_VIEW, WidgetType::kNT4VoltageView, 4, 1},
    {PAGE_DEF_KIND_NUMBER_BAR, WidgetType::kNT4NumberBar, 4, 1},
    {PAGE_DEF_KIND_RADIAL_GAUGE, WidgetType::kNT4RadialGauge, 2, 2},
    {PAGE_DEF_KIND_MATCH_TIME, WidgetType::kNT4MatchTime, 2, 2},
    {PAGE_DEF_KIND_COLOR_VIEW, WidgetType::kNT4ColorView, 4, 1},
    {PAGE_DEF_KIND_COMMAND_BUTTON, WidgetType::kNT4CommandButton, 4, 1},
    {PAGE_DEF_KIND_SELECTABLE, WidgetType::kNT4Selectable, 4, 1},
    {PAGE_DEF_KIND_BUTTON_GROUP, WidgetType::kNT4ButtonGroup, 8, 2},
    {PAGE_DEF_KIND_TOGGLE_SWITCH, WidgetType::kNT4ToggleSwitch, 4, 1},
    {PAGE_DEF_KIND_NUMBER_SLIDER, WidgetType::kNT4NumberSlider, 4, 1},
    {PAGE_DEF_KIND_CAN_STATUS, WidgetType::kLocalCanStatus, 8, 2},
};

// A `defwidget` type: a kind name, or "-" for one picked from the topic's announced
// type (boolean, number or string).
const PromoKind &promo_kind(const std::string &name, const std::string &topic) {
  for (const PromoKind &k : kPromoKinds) {
    if (name == page_def_kind_name(k.kind)) {
      return k;
    }
  }
  char type[NT4_TOPIC_TYPE_MAX] = {};
  page_def_kind_t kind = PAGE_DEF_KIND_NUMERIC;
  if (nt4_get_announced_type(topic.c_str(), type, sizeof(type))) {
    if (std::strcmp(type, "boolean") == 0) {
      kind = PAGE_DEF_KIND_BOOLEAN;
    } else if (std::strcmp(type, "string") == 0) {
      kind = PAGE_DEF_KIND_STRING;
    }
  }
  return kPromoKinds[kind];
}

// defwidget <topic> <type|-> <label> <col> <row> <col_span|-> <row_span|-> [min max]
void define_widget(const std::vector<std::string> &a) {
  if (g_defs.empty() || a.size() < 7) {
    std::fprintf(stderr, "[promo] defwidget outside a defpage, or too few arguments\n");
    return;
  }
  const PromoKind &kind = promo_kind(a[1], a[0]);
  WidgetDescriptor w{};
  // As the page loader builds it: the CAN card reads the board's own Systemcore link, not a topic.
  w.topic = kind.kind == PAGE_DEF_KIND_CAN_STATUS ? nullptr : keep(a[0]);
  w.label = keep(a[2]);
  w.type = kind.type;
  w.col = static_cast<uint8_t>(std::atoi(a[3].c_str()));
  w.row = static_cast<uint8_t>(std::atoi(a[4].c_str()));
  w.col_span = static_cast<uint8_t>(a[5] == "-" ? kind.col_span : std::atoi(a[5].c_str()));
  w.row_span = static_cast<uint8_t>(a[6] == "-" ? kind.row_span : std::atoi(a[6].c_str()));
  w.min_value = a.size() > 8 ? std::atof(a[7].c_str()) : 0.0;
  w.max_value = a.size() > 8 ? std::atof(a[8].c_str()) : 100.0;
  g_defs.back().widgets.push_back(w);
}

void add_camera_page(const std::string &name, size_t footage_index) {
  g_camera_footage[std::string(PAGE_KEY_CAMERA_PREFIX) + name] = footage_index;
  std::string topic = "/Canary/Cameras/" + name + "/StreamURL";
  g_camera_widget_arrays.push_back(
      {WidgetDescriptor{keep(topic), keep(name), WidgetType::kCameraStream, 0, 0, 1, 1}});
  g_camera_pages.reserve(8);
  PageDescriptor page{keep(std::string(PAGE_KEY_CAMERA_PREFIX) + name), 1, 1,
                      g_camera_widget_arrays.back().data(), 1};
  g_camera_pages.push_back(page);
  register_pages(true);
}

// ---- camera blit ----------------------------------------------------------------------------

// NT4CameraStream::kCaptionHeight is private; keep in step with nt4_widgets/nt4_camera_stream.h.
constexpr int32_t kCameraCaptionHeight = 38;

struct Rect {
  int x, y, w, h;
};

bool camera_rect(Rect *out) {
  if (std::strncmp(page_manager_active_page_key(), PAGE_KEY_CAMERA_PREFIX,
                   sizeof(PAGE_KEY_CAMERA_PREFIX) - 1) != 0) {
    return false;
  }
  lv_obj_t *container = lv_obj_get_child(lv_screen_active(), 0);
  if (container == nullptr || lv_obj_get_child_count(container) == 0) {
    return false;
  }
  lv_area_t coords;
  lv_obj_get_coords(lv_obj_get_child(container, 0), &coords);
  camera_layout::Rect video;
  if (!camera_layout::video_area({coords.x1, coords.y1, coords.x2, coords.y2}, kCameraCaptionHeight,
                                 &video)) {
    return false;
  }
  const camera_layout::Fit fit = camera_layout::fit(g_cam_w, g_cam_h, video);
  out->x = fit.x + lv_obj_get_style_translate_x(container, LV_PART_MAIN);
  out->y = fit.y + lv_obj_get_style_translate_y(container, LV_PART_MAIN);
  out->w = fit.out_w;
  out->h = fit.out_h;
  return true;
}

// ---- frame output ---------------------------------------------------------------------------

std::vector<uint8_t> g_rgb;

void render_frame(uint32_t t_ms, FILE *out) {
  lv_refr_now(g_display);
  const size_t pixels = static_cast<size_t>(g_width) * g_height;
  g_rgb.resize(pixels * 3);
  for (size_t i = 0; i < pixels; ++i) {
    const uint16_t p = g_framebuffer[i];
    const uint8_t r5 = (p >> 11) & 0x1F, g6 = (p >> 5) & 0x3F, b5 = p & 0x1F;
    g_rgb[i * 3 + 0] = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
    g_rgb[i * 3 + 1] = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
    g_rgb[i * 3 + 2] = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
  }
  Rect r;
  const auto footage_it = g_camera_footage.find(page_manager_active_page_key());
  if (g_camera_live && footage_it != g_camera_footage.end() &&
      footage_it->second < g_footage.size() && camera_rect(&r)) {
    const std::vector<uint8_t> &raw = g_footage[footage_it->second];
    const size_t frames = raw.size() / (static_cast<size_t>(g_cam_w) * g_cam_h * 3);
    const size_t frame = static_cast<size_t>(t_ms * g_cam_fps / 1000.0) % frames;
    const uint8_t *src = raw.data() + frame * static_cast<size_t>(g_cam_w) * g_cam_h * 3;
    for (int y = 0; y < r.h; ++y) {
      const int dy = r.y + y;
      if (dy < 0 || dy >= g_height)
        continue;
      const int sy = y * g_cam_h / r.h;
      for (int x = 0; x < r.w; ++x) {  // nearest neighbor, as the board's decoder-side shrink does
        const int dx = r.x + x;
        if (dx < 0 || dx >= g_width)
          continue;
        const int sx = x * g_cam_w / r.w;
        std::memcpy(&g_rgb[(static_cast<size_t>(dy) * g_width + dx) * 3],
                    &src[(static_cast<size_t>(sy) * g_cam_w + sx) * 3], 3);
      }
    }
  }
  std::fwrite(g_rgb.data(), 1, g_rgb.size(), out);
}

}  // namespace

int main(int argc, char **argv) {
  std::string scenario_path, out_path = "-", events_path = "events.json";
  std::vector<std::string> camera_paths;
  int fps = 60;
  bool portrait = false;
  uint32_t until_ms = 0;
  uint32_t window_from_ms = 0,
           window_to_ms = 0xFFFFFFFFu;  // only frames in this window are written
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--out")
      out_path = next();
    else if (a == "--events")
      events_path = next();
    else if (a == "--fps")
      fps = std::atoi(next().c_str());
    else if (a == "--portrait")
      portrait = true;
    else if (a == "--until")
      until_ms = static_cast<uint32_t>(std::atoi(next().c_str()));
    else if (a == "--frames-from")
      window_from_ms = static_cast<uint32_t>(std::atoi(next().c_str()));
    else if (a == "--frames-until")
      window_to_ms = static_cast<uint32_t>(std::atoi(next().c_str()));
    else if (a == "--camera-raw")
      camera_paths.push_back(next());
    else if (a == "--camera-size")
      std::sscanf(next().c_str(), "%dx%d", &g_cam_w, &g_cam_h);
    else if (a == "--camera-fps")
      g_cam_fps = std::atof(next().c_str());
    else if (scenario_path.empty())
      scenario_path = a;
  }
  if (scenario_path.empty()) {
    std::fprintf(
        stderr,
        "usage: promo_render <scenario.txt> --out <frames.rgb|-> --events <events.json> [--fps N] "
        "[--portrait] [--until ms] [--camera-raw f --camera-size WxH --camera-fps N]\n");
    return 2;
  }
  for (const std::string &path : camera_paths) {
    std::ifstream f(path, std::ios::binary);
    g_footage.emplace_back(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    std::fprintf(stderr, "[promo] camera footage %s: %zu frames of %dx%d @ %.1f fps\n",
                 path.c_str(),
                 g_footage.back().size() / (static_cast<size_t>(g_cam_w) * g_cam_h * 3), g_cam_w,
                 g_cam_h, g_cam_fps);
  }

  FILE *out = nullptr;
  if (out_path == "-") {
    // The firmware's debug_log.c prints to stdout, which would corrupt a frame stream on the same
    // descriptor: take a private copy of stdout for the frames and point fd 1 at stderr.
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
    const int frame_fd = _dup(_fileno(stdout));
    _dup2(_fileno(stderr), _fileno(stdout));
    out = _fdopen(frame_fd, "wb");
#else
    const int frame_fd = dup(fileno(stdout));
    dup2(fileno(stderr), fileno(stdout));
    out = fdopen(frame_fd, "wb");
#endif
  } else {
    out = std::fopen(out_path.c_str(), "wb");
  }
  if (out == nullptr) {
    std::fprintf(stderr, "[promo] cannot write %s\n", out_path.c_str());
    return 1;
  }
#ifdef _WIN32
  _setmode(_fileno(out), _O_BINARY);
#endif

  g_width = portrait ? kLandscapeHeight : kLandscapeWidth;
  g_height = portrait ? kLandscapeWidth : kLandscapeHeight;

  // ---- the board: LVGL display and pointer, page manager (as src/boot_sequence.cpp does at boot) ----
  lv_init();
  // The renderers draw a connected, disabled Robot, which the Board's first robot_contact_poll()
  // would unlock; nothing polls here, so clear the fail-closed boot default by hand.
  robot_contact::detail::g_locked = false;
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(g_width, g_height);
  g_framebuffer.assign(static_cast<size_t>(g_width) * g_height, 0);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(g_display, flush_cb);
  lv_indev_t *pointer = lv_indev_create();
  lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(pointer, indev_read_cb);

  nt4_topics_reset();
  nt4_topics_set_clock([]() -> uint32_t { return static_cast<uint32_t>(g_drive_clock_us / 1000); });
  g_drive_clock_us = static_cast<uint64_t>(drive::kBootMs) * 1000;
  drive_fake_set_connected(false);
  alerts_table_reset();

  lv_obj_add_style(lv_screen_active(), &lv_theme_canary::screen_style(), 0);
  page_manager_init(lv_screen_active(), kBuiltinPages, kBuiltinPageCount);

  // ---- the script: ours and the simulated robot's ----
  std::vector<drive::Event> all, mine, robot;
  std::string error;
  if (!drive::load_script(scenario_path.c_str(), &all, &error)) {
    std::fprintf(stderr, "[promo] %s\n", error.c_str());
    return 1;
  }
  uint32_t end_ms = 0;
  for (drive::Event &e : all) {
    for (std::string &arg : e.args) {
      arg = decode_percent(arg);
    }
    (kPromoVerbs.count(e.verb) ? mine : robot).push_back(e);
    if (e.verb == "end")
      end_ms = e.t_ms;
  }
  if (until_ms != 0)
    end_ms = until_ms;
  if (end_ms == 0) {
    end_ms = all.empty() ? 1000 : all.back().t_ms + 1000;
  }

  drive::Server server(robot);
  server.host_verb = [&](const drive::Event &e) {
    if (e.verb == "connect") {
      drive_fake_set_connected(true);
      nt4_clock_sync_reset();
      promo_provider_set("diag.nt4_status", "Connected");
      promo_provider_set("diag.alerts_status", "Connected");
    } else if (e.verb == "page") {
      nt4_set_active_page(e.args[0].c_str());
      remember(g_last_requested, e.args[0].c_str());
      swipe_tiers_remember(e.args[0].c_str());
    }
  };

  std::string last_page;
  size_t next_mine = 0;
  uint32_t next_frame_index = 0;
  int64_t first_written = -1;
  uint32_t written = 0;
  unsigned seen_publishes = 0;
  struct Echo {
    uint32_t due_ms;
    std::string topic, value;
  };
  std::vector<Echo> echoes;
  struct Release {
    uint32_t due_ms;
  };
  int64_t release_at = -1;
  // A finger drag (scrolling a list): `drag x0 y0 x1 y1 ms` presses at the start, moves with an ease-out and lifts.
  struct Drag {
    bool active = false;
    uint32_t t0 = 0, dur = 0;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  } drag;

  for (uint32_t t = 0; t <= end_ms; ++t) {
    g_drive_clock_us = static_cast<uint64_t>(drive::kBootMs + t) * 1000;

    while (next_mine < mine.size() && mine[next_mine].t_ms <= t) {
      const drive::Event &e = mine[next_mine++];
      const auto &a = e.args;
      if (e.verb == "defpage" && a.size() >= 3) {
        if (e.args.size() >= 1 && a[0] == "-")
          g_defs.clear();
        else
          g_defs.push_back(PageDef{a[0], std::atoi(a[1].c_str()), std::atoi(a[2].c_str()), {}});
      } else if (e.verb == "defwidget") {
        define_widget(a);
      } else if (e.verb == "publishpages") {
        publish_pages();
      } else if (e.verb == "camerapage" && !a.empty()) {
        add_camera_page(a[0], a.size() > 1 ? static_cast<size_t>(std::atoi(a[1].c_str())) : 0);
      } else if (e.verb == "camera" && !a.empty()) {
        g_camera_live = a[0] == "live";
      } else if (e.verb == "swipe" && !a.empty()) {
        const std::string &d = a[0];
        int x0 = 228, y0 = 150, x1 = 228, y1 = 150;
        if (d == "left") {
          x0 = 360;
          x1 = 110;
        } else if (d == "right") {
          x0 = 110;
          x1 = 360;
        } else if (d == "up") {
          x0 = 228;
          y0 = 232;
          y1 = 70;
        } else {
          x0 = 228;
          y0 = 70;
          y1 = 232;
        }
        if (portrait) {
          std::swap(x0, y0);
          std::swap(x1, y1);
        }
        emit_gesture(t, "swipe", x0, y0, x1, y1, 240, d);
        do_swipe(d);
      } else if (e.verb == "drag" && a.size() >= 5) {
        drag = {true,
                t,
                static_cast<uint32_t>(std::atoi(a[4].c_str())),
                std::atoi(a[0].c_str()),
                std::atoi(a[1].c_str()),
                std::atoi(a[2].c_str()),
                std::atoi(a[3].c_str())};
        g_pointer = {drag.x0, drag.y0};
        g_pointer_down = true;
        // Recorded like a swipe, which the compositor draws as a finger moving over [t - dur, t].
        emit_gesture(t + drag.dur, "swipe", drag.x0, drag.y0, drag.x1, drag.y1,
                     static_cast<int>(drag.dur), "drag");
      } else if (e.verb == "menuopen" && a.size() >= 2) {
        g_pointer = {std::atoi(a[0].c_str()), std::atoi(a[1].c_str())};
        g_pointer_down = true;
        g_menu_demo.pressing = true;
        g_menu_demo.press_t0 = t;
        emit_gesture(t, "hold", g_pointer.x, g_pointer.y, g_pointer.x, g_pointer.y,
                     static_cast<int>(kLongPressMs + 350), "");
      } else if (e.verb == "menuhold" && a.size() >= 2) {
        int x = 0, y = 0;
        if (menu_row_center(a[0], &x, &y)) {
          g_pointer = {x, y};
          g_pointer_down = true;
          g_menu_demo.holding = true;
          g_menu_demo.hold_end = t + static_cast<uint32_t>(std::atoi(a[1].c_str()));
          emit_gesture(t, "hold", x, y, x, y, std::atoi(a[1].c_str()), "");
        } else {
          std::fprintf(stderr, "[promo] line %d: menuhold: no menu or no row '%s'\n", e.line,
                       a[0].c_str());
        }
      } else if (e.verb == "tap" && a.size() >= 2) {
        g_pointer = {std::atoi(a[0].c_str()), std::atoi(a[1].c_str())};
        g_pointer_down = true;
        release_at = t + 140;
        emit_gesture(t, "tap", g_pointer.x, g_pointer.y, g_pointer.x, g_pointer.y, 140, "");
      } else if (e.verb == "mark" && !a.empty()) {
        emit("{\"t\":" + std::to_string(t) + ",\"type\":\"mark\",\"name\":" + q(a[0]) + "}");
      } else if (e.verb == "prov" && a.size() >= 2) {
        std::string value;
        for (size_t i = 1; i < a.size(); ++i)
          value += (i > 1 ? " " : "") + a[i];
        if (!promo_provider_set(a[0].c_str(), value.c_str())) {
          std::fprintf(stderr, "[promo] line %d: unknown provider key '%s'\n", e.line,
                       a[0].c_str());
        }
      } else if (e.verb == "can" && a.size() >= 3) {
        promo_can_set(std::atoi(a[0].c_str()), a[1].c_str(), std::atof(a[2].c_str()),
                      a.size() > 3 && a[3] == "fd");
      } else if (e.verb == "alert" && a.size() >= 3) {
        const uint64_t index = std::strtoull(a[0].c_str(), nullptr, 10);
        if (a[2] == "on") {
          uint8_t active[8] = {0, 0, 0, 0, 0, 0, 0, 1};
          alerts_table_apply(ALERTS_MSG_PATH, index,
                             reinterpret_cast<const uint8_t *>(a[1].c_str()), a[1].size());
          alerts_table_apply(ALERTS_MSG_ACTIVE, index, active, sizeof(active));
        } else {
          uint8_t inactive[8] = {};
          alerts_table_apply(ALERTS_MSG_ACTIVE, index, inactive, sizeof(inactive));
        }
      } else if (e.verb == "set" && a.size() >= 3) {
        if (a[0] == "double")
          nt4_topics_set_double_local(a[1].c_str(), std::atof(a[2].c_str()));
        else if (a[0] == "bool")
          nt4_topics_set_bool_local(a[1].c_str(), a[2] == "1" || a[2] == "true");
        else {
          std::string value;
          for (size_t i = 2; i < a.size(); ++i)
            value += (i > 2 ? " " : "") + a[i];
          nt4_topics_set_string_local(a[1].c_str(), "string", value.c_str());
        }
      } else if (e.verb == "gen" && a.size() >= 5 && a[1] == "sine") {
        g_generated.push_back({GeneratedValue::kSine, a[0], std::atof(a[2].c_str()),
                               std::atof(a[3].c_str()), std::atof(a[4].c_str()),
                               a.size() > 5 ? std::atof(a[5].c_str()) : 0.0, t});
      } else if (e.verb == "gen" && a.size() >= 5 && a[1] == "ramp") {
        // gen <topic> ramp <start> <per_second> <floor>
        g_generated.push_back({GeneratedValue::kRamp, a[0], std::atof(a[4].c_str()),
                               std::atof(a[3].c_str()), 1.0, std::atof(a[2].c_str()), t});
      } else if (e.verb == "accent" && !a.empty()) {
        lv_theme_canary::apply_accent(
            static_cast<uint32_t>(std::strtoul(a[0].c_str(), nullptr, 16)));
      } else if (e.verb == "disconnect") {
        drive_fake_set_connected(false);
        promo_provider_set("diag.nt4_status", "Retrying");
      } else if (e.verb != "end") {
        std::fprintf(stderr, "[promo] line %d: bad '%s' (wrong arguments?)\n", e.line,
                     e.verb.c_str());
      }
    }

    if (drag.active) {
      const double k =
          std::min(1.0, static_cast<double>(t - drag.t0) / std::max<uint32_t>(drag.dur, 1));
      const double e = 1.0 - (1.0 - k) * (1.0 - k) * (1.0 - k);
      g_pointer = {static_cast<int32_t>(drag.x0 + (drag.x1 - drag.x0) * e),
                   static_cast<int32_t>(drag.y0 + (drag.y1 - drag.y0) * e)};
      if (t >= drag.t0 + drag.dur) {
        g_pointer_down = false;
        drag.active = false;
      }
    }
    if (release_at >= 0 && static_cast<int64_t>(t) >= release_at) {
      g_pointer_down = false;
      release_at = -1;
    }

    server.step(t);
    menu_step(t);

    // Scripted values that move (a sine at 50 Hz is plenty for a number a person reads).
    if (t % 20 == 0) {
      for (const GeneratedValue &g : g_generated) {
        const double v = g.kind == GeneratedValue::kSine
                             ? g.mid + g.amp * std::sin(2.0 * 3.14159265358979323846 *
                                                        (t / 1000.0 / g.period_s + g.phase))
                             : std::max(g.mid, g.phase - g.amp * (t - g.t0_ms) / 1000.0);
        if (g.topic.rfind("prov:", 0) ==
            0) {  // a board-side value (promo_providers.cpp), not a topic
          char text[32];
          std::snprintf(text, sizeof(text), "%.4f", v);
          promo_provider_set(g.topic.c_str() + 5, text);
        } else {
          nt4_topics_set_double_local(g.topic.c_str(), v);
        }
      }
    }

    // A selectable tap is "sent" to the robot; the robot confirms it a moment later.
    if (promo_published_count() != seen_publishes) {
      seen_publishes = promo_published_count();
      std::string topic = promo_published_topic();
      const size_t pos = topic.rfind("/selected/tune");
      if (pos != std::string::npos) {
        echoes.push_back(
            {t + 350, topic.substr(0, pos) + "/selected/value", promo_published_value()});
        emit("{\"t\":" + std::to_string(t) +
             ",\"type\":\"selectable\",\"value\":" + q(promo_published_value()) + "}");
      }
    }
    for (size_t i = 0; i < echoes.size();) {
      if (t >= echoes[i].due_ms) {
        nt4_topics_set_string_local(echoes[i].topic.c_str(), "string", echoes[i].value.c_str());
        echoes.erase(echoes.begin() + static_cast<long>(i));
      } else {
        ++i;
      }
    }

    page_manager_poll();
    lv_timer_handler();

    const char *page = page_manager_active_page_key();
    if (last_page != page) {
      last_page = page;
      // As src/main.cpp does: a page change nobody here asked for (the connect default) becomes the
      // position the next swipe starts from.
      if (std::strcmp(page, g_last_requested) != 0) {
        remember(g_last_requested, page);
        swipe_tiers_remember(page);
      }
      emit("{\"t\":" + std::to_string(t) + ",\"type\":\"page\",\"key\":" + q(page) + "}");
    }

    const uint32_t frame_t = static_cast<uint32_t>(std::llround(next_frame_index * 1000.0 / fps));
    if (t >= frame_t) {
      if (frame_t >= window_from_ms && frame_t <= window_to_ms) {
        render_frame(t, out);
        if (first_written < 0)
          first_written = next_frame_index;
        ++written;
      }
      ++next_frame_index;
    }
  }
  std::fflush(out);
  std::fclose(out);

  for (const std::string &err : server.errors) {
    std::fprintf(stderr, "[promo] %s\n", err.c_str());
  }

  std::ofstream ev(events_path);
  ev << "{\n \"width\": " << g_width << ", \"height\": " << g_height << ", \"fps\": " << fps
     << ", \"first_frame\": " << (first_written < 0 ? 0 : first_written)
     << ", \"frames\": " << written << ", \"duration_ms\": " << end_ms << ",\n \"events\": [\n"
     << g_events_json << "\n ]\n}\n";
  std::fprintf(stderr, "[promo] %u frames, %u ms\n", next_frame_index, end_ms);
  return 0;
}
