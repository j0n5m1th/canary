// WebAssembly entry points for the web page builder (site/, "Page builder"): the firmware's own
// strict page parser and its own LVGL page code, driven from JavaScript.
//
//   pb_limits()                      JSON: the parser's limits, widget kinds and minimum sizes
//   pb_validate(json, len)           JSON: page_def_parse()'s verdict (the board's exact message)
//   pb_parse(json, len)              JSON: the parsed page (what pb_validate accepted), for opening a file
//   pb_render(json, len, portrait, sample, overrides)   publishes the page through the real page loader, renders it with
//                                    the real page_manager and widgets, and fills the framebuffer
//   pb_width/pb_height/pb_framebuffer/pb_info   read the result of pb_render()
//
// page_manager and the widgets keep file-scope state, so one module instance renders ONE picture
// (golden_render has the same rule); the JavaScript side makes a fresh instance per render from one
// compiled WebAssembly.Module. Nothing here is linked into the firmware.
//
// The same sequence golden_render.cpp's custom-page scenes use, against the same host fakes: NT4
// delivers no values, so every widget shows its documented "pending" state.

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "lvgl.h"

#include "alerts/alerts_protocol.h"
#include "alerts/alerts_table.h"
#include "diagnostics/diagnostics.h"
#include "fake_networktables_ws.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "pages/page_def_json.h"
#include "pages/page_loader.h"
#include "pages/page_manager.h"
#include "pages/page_registry.h"
#include "pages/widget_min_sizes.h"
#include "pico/time.h"
#include "robot_contact/robot_contact.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "widgets/lv_theme_canary.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#define PB_EXPORT extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define PB_EXPORT extern "C"
#endif

// Test hooks implemented by the host fakes (tests/fakes/).
void fake_systemcore_diag_set_faults(const char *value);
void fake_systemcore_diag_set_osver(const char *value);
void fake_systemcore_diag_set_cpu_and_temp(const char *cpu, const char *temp);
void fake_systemcore_diag_set_can_synthetic(bool synthetic);
void fake_systemcore_diag_set_battery(bool has, double volts);
void fake_systemcore_diag_set_code_running(bool has, bool running);
void fake_systemcore_diag_set_hub_demo(bool has);
void fake_systemcore_diag_set_hub_text(int which, bool has, const char *text);
void fake_systemcore_diag_set_channels(int group, bool has, uint8_t fault, uint8_t count,
                                       const uint8_t *states);
void fake_systemcore_diag_set_subsystems(bool has, bool usb_ok, bool rsl_ok, bool io_ok,
                                         bool i2c_ok, bool display_ok, bool imu_ok);

namespace {

// The AMOLED164's logical landscape size; portrait is the same panel turned.
constexpr int32_t kLandscapeWidth = 456;
constexpr int32_t kLandscapeHeight = 280;
constexpr const char *kPageKey = "Builder";

uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

std::vector<uint16_t> g_framebuffer;
int32_t g_width = 0;
int32_t g_height = 0;
std::string g_info;
std::string g_text;  // backing store of the last string handed to JavaScript

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

void advance(uint32_t ms) {
  const uint32_t step_ms = 20;
  for (uint32_t done = 0; done < ms; done += step_ms) {
    g_tick_ms += step_ms;
    page_manager_poll();
    lv_timer_handler();
  }
}

void append_escaped(std::string &out, const char *text) {
  out += '"';
  for (const char *p = text; *p != '\0'; ++p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 0x20) {
      char buf[8];
      std::snprintf(buf, sizeof(buf), "\\u%04x", c);
      out += buf;
    } else {
      out += static_cast<char>(c);
    }
  }
  out += '"';
}

const char *hand_back(std::string text) {
  g_text = std::move(text);
  return g_text.c_str();
}

// Stand-in values for every widget's topic, so the preview shows what the page generally looks like
// instead of the board's "--" for a topic that has no value: 123 for a number, true for a boolean, a
// mid-range value for bars, gauges and sliders, three options for a selectable, a mixed CAN health. These
// go in the fakes (tests/fakes/), exactly where golden_render's scenes put theirs.
// The text a person typed to preview a widget with, `i`-th line of `overrides` ("" = the default).
std::string override_for(const std::string &overrides, uint8_t i) {
  size_t start = 0;
  for (uint8_t line = 0; line < i; ++line) {
    const size_t nl = overrides.find('\n', start);
    if (nl == std::string::npos) {
      return "";
    }
    start = nl + 1;
  }
  const size_t end = overrides.find('\n', start);
  return overrides.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

bool parse_number(const std::string &text, double *out) {
  if (text.empty()) {
    return false;
  }
  char *end = nullptr;
  const double v = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0') {
    return false;
  }
  *out = v;
  return true;
}

// "true"/"false" (also 1/0, yes/no, on/off), anything else keeps the default.
bool parse_flag(const std::string &text, bool fallback) {
  std::string t;
  for (char c : text) {
    t += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  }
  if (t == "true" || t == "1" || t == "yes" || t == "on") {
    return true;
  }
  if (t == "false" || t == "0" || t == "no" || t == "off") {
    return false;
  }
  return fallback;
}

std::vector<std::string> split_commas(const std::string &text) {
  std::vector<std::string> out;
  size_t start = 0;
  while (start <= text.size()) {
    size_t comma = text.find(',', start);
    if (comma == std::string::npos) {
      comma = text.size();
    }
    std::string item = text.substr(start, comma - start);
    const size_t a = item.find_first_not_of(' ');
    const size_t b = item.find_last_not_of(' ');
    item = a == std::string::npos ? "" : item.substr(a, b - a + 1);
    if (!item.empty()) {
      out.push_back(item);
    }
    start = comma + 1;
  }
  return out;
}

// A string kind's override; "(empty)" is the way to ask for an empty string.
std::string text_override(const std::string &text, const char *fallback) {
  if (text.empty()) {
    return fallback;
  }
  return text == "(empty)" ? "" : text;
}

void install_sample_data(const page_def_t &page, const std::string &overrides) {
  fake_nt4_clear_samples();
  fake_nt4_clear_all_strings();
  nt4_clock_sync_reset();  // a selectable dims until the board's clock is synced
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1200);
  fake_systemcore_diag_set_can_synthetic(true);
  bool hub_readings = false;  // some widget reads the Systemcore hub's readouts
  bool crash_widget = false;
  for (uint8_t i = 0; i < page.widget_count; ++i) {
    const page_def_widget_t &w = page.widgets[i];
    const std::string base = w.topic;
    const double mid = w.min + 0.62 * (w.max - w.min);
    const std::string typed = override_for(overrides, i);
    double number = 0.0;
    switch (w.kind) {
      case PAGE_DEF_KIND_BOOLEAN:
      case PAGE_DEF_KIND_TOGGLE_SWITCH:
        fake_nt4_set_sample_bool(w.topic, parse_flag(typed, true));
        break;
      case PAGE_DEF_KIND_NUMERIC:
        fake_nt4_set_sample_double(w.topic, parse_number(typed, &number) ? number : 123.0);
        break;
      case PAGE_DEF_KIND_STRING:
        fake_nt4_set_string(w.topic, text_override(typed, "Sample text").c_str());
        break;
      case PAGE_DEF_KIND_POSE2D: {
        double pose[3] = {3.46, 7.89, 1.5708};  // x, y, heading (radians)
        // "x, y, degrees"
        const std::vector<std::string> parts = split_commas(typed);
        double v[3];
        if (parts.size() == 3 && parse_number(parts[0], &v[0]) && parse_number(parts[1], &v[1]) &&
            parse_number(parts[2], &v[2])) {
          pose[0] = v[0];
          pose[1] = v[1];
          pose[2] = v[2] * 3.14159265358979323846 / 180.0;
        }
        uint8_t raw[sizeof(pose)];
        std::memcpy(raw, pose, sizeof(raw));
        fake_nt4_set_sample_raw(w.topic, raw, sizeof(raw));
        break;
      }
      case PAGE_DEF_KIND_VOLTAGE_VIEW:
        fake_nt4_set_sample_double(w.topic, parse_number(typed, &number) ? number : 12.4);
        break;
      case PAGE_DEF_KIND_NUMBER_BAR:
      case PAGE_DEF_KIND_RADIAL_GAUGE:
      case PAGE_DEF_KIND_NUMBER_SLIDER:
        fake_nt4_set_sample_double(w.topic, parse_number(typed, &number) ? number : mid);
        break;
      case PAGE_DEF_KIND_MATCH_TIME:
        fake_nt4_set_sample_double(w.topic, parse_number(typed, &number) ? number : 83.0);
        break;
      case PAGE_DEF_KIND_COLOR_VIEW:
        fake_nt4_set_string(w.topic, text_override(typed, "#2f9cff").c_str());
        break;
      case PAGE_DEF_KIND_COMMAND_BUTTON:
        fake_nt4_set_sample_bool((base + "/running").c_str(), false);
        break;
      case PAGE_DEF_KIND_SELECTABLE:
      case PAGE_DEF_KIND_BUTTON_GROUP: {
        // The override is the options, comma separated; the second one (else the first) is selected.
        std::vector<std::string> names = split_commas(typed);
        if (names.empty()) {
          names = {"Option A", "Option B", "Option C"};
        }
        std::vector<const char *> options;
        for (size_t o = 0; o < names.size() && o < 16; ++o) {
          options.push_back(names[o].c_str());
        }
        fake_nt4_set_string_array((base + "/options").c_str(), options.data(), options.size());
        fake_nt4_set_string((base + "/default").c_str(), options[0]);
        fake_nt4_set_string((base + "/selected/value").c_str(),
                            options[options.size() > 1 ? 1 : 0]);
        break;
      }
      case PAGE_DEF_KIND_BATTERY:
        fake_systemcore_diag_set_battery(true, 12.4);
        break;
      case PAGE_DEF_KIND_CODE_RUNNING:
        fake_systemcore_diag_set_code_running(true, true);
        break;
      case PAGE_DEF_KIND_IO_STATUS:
      case PAGE_DEF_KIND_USB_STATUS:
      case PAGE_DEF_KIND_I2C_STATUS: {
        // A mixed reading: a fault-free group with some channels active, some idle, one not read.
        const uint8_t states[] = {2, 1, 2, 1, 0, 1};
        fake_systemcore_diag_set_channels(0, true, 1, 6, states);
        fake_systemcore_diag_set_channels(1, true, 1, 4, states);
        fake_systemcore_diag_set_channels(2, true, 3, 2, states);  // no fault word
        break;
      }
      case PAGE_DEF_KIND_USB_OK:
      case PAGE_DEF_KIND_RSL_OK:
      case PAGE_DEF_KIND_IO_OK:
      case PAGE_DEF_KIND_I2C_OK:
      case PAGE_DEF_KIND_DISPLAY_OK:
      case PAGE_DEF_KIND_IMU_OK:
        fake_systemcore_diag_set_subsystems(true, true, true, true, true, true, true);
        break;
      case PAGE_DEF_KIND_DS_CONNECTED:
      case PAGE_DEF_KIND_FMS_CONNECTED: {
        // The control word a robot publishes: DS attached (bit 61) and FMS attached (bit 60).
        const uint64_t word = (1ULL << 61) | (1ULL << 60);
        uint8_t raw[8];
        for (int b = 0; b < 8; ++b) {
          raw[b] = static_cast<uint8_t>(word >> (8 * b));
        }
        fake_nt4_set_sample_raw("/DriverStation/ControlWord", raw, sizeof(raw));
        break;
      }
      case PAGE_DEF_KIND_ALERT_COUNT: {
        alerts_table_reset();
        for (uint64_t index = 1; index <= 2; ++index) {
          const char *path = index == 1 ? "Alerts/1/battery" : "Alerts/2/pigeon";
          uint8_t active[8] = {0, 0, 0, 0, 0, 0, 0, 1};
          alerts_table_apply(ALERTS_MSG_PATH, index, reinterpret_cast<const uint8_t *>(path),
                             std::strlen(path));
          alerts_table_apply(ALERTS_MSG_ACTIVE, index, active, sizeof(active));
        }
        break;
      }
      case PAGE_DEF_KIND_BROWNOUT_OK:
      case PAGE_DEF_KIND_IO_LINK_OK:
      case PAGE_DEF_KIND_CODE_READY:
      case PAGE_DEF_KIND_WATCHDOG_ACTIVE:
      case PAGE_DEF_KIND_RAIL_3V3:
      case PAGE_DEF_KIND_IO_RATE:
      case PAGE_DEF_KIND_CONSOLE_LINE:
      case PAGE_DEF_KIND_CONSOLE_ERROR:
      case PAGE_DEF_KIND_FAULT_COUNTS:
      case PAGE_DEF_KIND_IMU_ATTITUDE:
      case PAGE_DEF_KIND_IMU_MOTION:
      case PAGE_DEF_KIND_NET_WLAN0:
      case PAGE_DEF_KIND_NET_ETH0:
      case PAGE_DEF_KIND_CAN_FPS:
      case PAGE_DEF_KIND_CANIVORE:
      case PAGE_DEF_KIND_ROBOT_INFO:
      case PAGE_DEF_KIND_MC_BANKS:
        hub_readings = true;
        break;
      case PAGE_DEF_KIND_CRASH_INFO:
        hub_readings = crash_widget = true;
        break;
      case PAGE_DEF_KIND_ETH0_IP:
      case PAGE_DEF_KIND_WIFI_IP:
      case PAGE_DEF_KIND_TEAM_NUMBER:
      case PAGE_DEF_KIND_RADIO_SSID:  // the host fakes' providers return fixed sample text
      case PAGE_DEF_KIND_CAN_STATUS:
      case PAGE_DEF_KIND_COUNT:
        break;
    }
  }
  if (hub_readings) {
    fake_systemcore_diag_set_hub_demo(true);  // a healthy bench's readings...
    if (crash_widget) {
      // ...which has no crash on record; the preview shows what one looks like.
      fake_systemcore_diag_set_hub_text(4, true, "CRASH: NullPointerException");
    }
  }
}

}  // namespace

PB_EXPORT const char *pb_limits() {
  char buf[512];
  std::string out;
  std::snprintf(buf, sizeof(buf),
                "{\"version\":%d,\"maxBytes\":%d,\"maxPages\":%d,\"maxWidgets\":%d,\"gridMax\":%d,"
                "\"orderMin\":%d,"
                "\"orderMax\":%d,\"keyMax\":%d,\"topicMax\":%d,\"labelMax\":%d,\"unitMax\":%d,"
                "\"decimalsMax\":%d,\"commandBaseMax\":%d,\"selectableBaseMax\":%d,"
                "\"cameraKeyPrefix\":\"%s\",\"landscape\":[%d,%d],\"safeAreaInset\":%d,"
                "\"kinds\":[",
                PAGE_DEF_VERSION, PAGE_DEF_MAX_BYTES, PAGE_LOADER_MAX_PAGES, PAGE_DEF_MAX_WIDGETS,
                PAGE_DEF_GRID_MAX, PAGE_DEF_ORDER_MIN, PAGE_DEF_ORDER_MAX, PAGE_DEF_KEY_MAX,
                PAGE_DEF_TOPIC_MAX, PAGE_DEF_LABEL_MAX, PAGE_DEF_UNIT_MAX, PAGE_DEF_DECIMALS_MAX,
                PAGE_DEF_COMMAND_BASE_MAX, PAGE_DEF_SELECTABLE_BASE_MAX, PAGE_DEF_CAMERA_KEY_PREFIX,
                static_cast<int>(kLandscapeWidth), static_cast<int>(kLandscapeHeight),
                static_cast<int>(PAGE_MANAGER_SAFE_AREA_INSET_PX));
  out += buf;
  for (int k = 0; k < PAGE_DEF_KIND_COUNT; ++k) {
    const char *name = page_def_kind_name(static_cast<page_def_kind_t>(k));
    const WidgetMinSize *min =
        widget_min_size(page_loader_widget_type(static_cast<page_def_kind_t>(k)));
    const char *default_label = page_def_kind_default_label(static_cast<page_def_kind_t>(k));
    out += k == 0 ? "{" : ",{";
    out += "\"name\":";
    append_escaped(out, name);
    // 0 = the kind forbids the member, 1 = optional, 2 = required (page_def_kind_member_use()).
    out += ",\"use\":{";
    static const char *const kMembers[] = {"topic",    "label", "min",   "max",
                                           "decimals", "unit",  "invert"};
    for (size_t m = 0; m < sizeof(kMembers) / sizeof(kMembers[0]); ++m) {
      std::snprintf(buf, sizeof(buf), "%s\"%s\":%d", m == 0 ? "" : ",", kMembers[m],
                    page_def_kind_member_use(static_cast<page_def_kind_t>(k), kMembers[m]));
      out += buf;
    }
    out += "},\"defaultLabel\":";
    append_escaped(out, default_label != nullptr ? default_label : "");
    std::snprintf(buf, sizeof(buf), ",\"min\":[%d,%d,%d,%d,%d]}", min ? (int)min->min_w : 0,
                  min ? (int)min->min_h : 0, min ? (int)min->min_long : 0,
                  min ? (int)min->alt_w : 0, min ? (int)min->alt_h : 0);
    out += buf;
  }
  out += "],\"errorCodes\":[";
  for (int c = 0; c < PAGE_DEF_ERR_COUNT; ++c) {
    out += c == 0 ? "" : ",";
    append_escaped(out, page_def_error_code_name(static_cast<page_def_error_code_t>(c)));
  }
  out += "]}";
  return hand_back(std::move(out));
}

// The page key's rules (the part of the topic after /Canary/Pages/): page_def_check_key() plus the
// built-in table the loader also refuses a collision with.
PB_EXPORT const char *pb_check_key(const char *key, int len) {
  page_def_error_t err;
  std::string out;
  bool ok = page_def_check_key(key, static_cast<size_t>(len), &err);
  const char *reason = ok ? "" : err.detail;
  if (ok) {
    for (size_t i = 0; i < kBuiltinPageCount; ++i) {
      if (std::strlen(kBuiltinPages[i].key) == static_cast<size_t>(len) &&
          std::memcmp(kBuiltinPages[i].key, key, static_cast<size_t>(len)) == 0) {
        ok = false;
        reason = "that is the key of a built-in page";
      }
    }
  }
  out = ok ? "{\"ok\":true}" : "{\"ok\":false,\"detail\":";
  if (!ok) {
    append_escaped(out, reason);
    out += "}";
  }
  return hand_back(std::move(out));
}

PB_EXPORT const char *pb_validate(const char *json, int len);

// The parsed page as JSON (members as the editor's model wants them), for opening a file: pb_validate()
// says whether a document is acceptable, this says what it contains. {"ok":false,...} as pb_validate().
PB_EXPORT const char *pb_parse(const char *json, int len) {
  static page_def_t page;
  page_def_error_t err;
  if (!page_def_parse(json, static_cast<size_t>(len), &page, &err)) {
    return pb_validate(json, len);
  }
  std::string out;
  char buf[256];
  std::snprintf(buf, sizeof(buf),
                "{\"ok\":true,\"order\":%d,\"hidden\":%s,\"landscape\":[%d,%d],"
                "\"portraitSame\":%s,\"portrait\":[%d,%d],\"widgets\":[",
                page.order, page.hidden ? "true" : "false", page.grid_cols, page.grid_rows,
                page.portrait_same ? "true" : "false", page.portrait_grid_cols,
                page.portrait_grid_rows);
  out += buf;
  const auto cell = [&](const page_def_cell_t &c) {
    std::snprintf(buf, sizeof(buf), "{\"col\":%d,\"row\":%d,\"cols\":%d,\"rows\":%d}", c.col, c.row,
                  c.col_span, c.row_span);
    return std::string(buf);
  };
  for (uint8_t i = 0; i < page.widget_count; ++i) {
    const page_def_widget_t &w = page.widgets[i];
    out += i == 0 ? "{" : ",{";
    out += "\"type\":";
    append_escaped(out, page_def_kind_name(w.kind));
    out += ",\"topic\":";
    append_escaped(out, w.topic);
    out += ",\"label\":";
    append_escaped(out, w.label);
    out += ",\"unit\":";
    append_escaped(out, w.unit);
    std::snprintf(buf, sizeof(buf),
                  ",\"hasRange\":%s,\"min\":%.17g,\"max\":%.17g,\"decimals\":%d,\"invert\":%s,",
                  w.has_range ? "true" : "false", w.min, w.max, w.decimals,
                  w.invert ? "true" : "false");
    out += buf;
    out += "\"landscape\":" + cell(w.landscape) + ",\"portrait\":" + cell(w.portrait) + "}";
  }
  out += "]}";
  return hand_back(std::move(out));
}

PB_EXPORT const char *pb_validate(const char *json, int len) {
  static page_def_t page;
  page_def_error_t err;
  std::string out;
  if (page_def_parse(json, static_cast<size_t>(len), &page, &err)) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "{\"ok\":true,\"widgets\":%d}", page.widget_count);
    out = buf;
  } else {
    char text[PAGE_DEF_ERROR_PATH_MAX + PAGE_DEF_ERROR_DETAIL_MAX + 8];
    page_def_error_format(&err, text, sizeof(text));
    out = "{\"ok\":false,\"code\":";
    append_escaped(out, page_def_error_code_name(err.code));
    out += ",\"path\":";
    append_escaped(out, err.path);
    out += ",\"detail\":";
    append_escaped(out, err.detail);
    out += ",\"text\":";
    append_escaped(out, text);
    out += "}";
  }
  return hand_back(std::move(out));
}

// Returns 0 when the page rendered; nonzero when the real loader refused the definition (pb_info()
// then carries the loader's own status text). `sample` != 0 gives every widget a stand-in value.
PB_EXPORT int pb_render(const char *json, int len, int portrait, int sample,
                        const char *overrides) {
  g_width = portrait ? kLandscapeHeight : kLandscapeWidth;
  g_height = portrait ? kLandscapeWidth : kLandscapeHeight;

  lv_init();
  // The renderers draw a connected, disabled Robot, which the Board's first robot_contact_poll()
  // would unlock; nothing polls here, so clear the fail-closed boot default by hand.
  robot_contact::detail::g_locked = false;
  lv_tick_set_cb(tick_cb);
  lv_display_t *display = lv_display_create(g_width, g_height);
  g_framebuffer.assign(static_cast<size_t>(g_width) * static_cast<size_t>(g_height), 0);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  fake_systemcore_diag_set_cpu_and_temp("20.9%",
                                        "45.0\xC2\xB0"
                                        "C");
  fake_systemcore_diag_set_osver("osr-2027.0.0");
  fake_systemcore_diag_set_faults("none");

  lv_obj_t *screen = lv_screen_active();
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);
  fake_nt4_set_status("Idle");
  page_manager_init(screen, kBuiltinPages, kBuiltinPageCount);

  // Publish the page the way a robot program does, through the real router, parser and loader.
  page_loader_init();
  fake_nt4_set_status("Connected");
  const nt4_router_t *router = page_loader_router();
  const std::string name = std::string(PAGE_LOADER_TOPIC_PREFIX) + kPageKey;
  router->announce(100, name.c_str(), "string");
  router->string_value(100, json, static_cast<size_t>(len));
  page_loader_poll(1000);
  fake_nt4_set_status("Idle");

  size_t count = 0;
  page_loader_pages(&count);
  if (count != 1) {
    char status[1024];
    page_loader_format_status(status, sizeof(status));
    g_info = "{\"ok\":false,\"status\":";
    append_escaped(g_info, status);
    g_info += "}";
    return 1;
  }

  // The Systemcore fakes keep what an earlier render gave them: take it all away, so a render without
  // sample data shows the board's own "--" whatever was rendered before it.
  fake_systemcore_diag_set_battery(false, 0.0);
  fake_systemcore_diag_set_code_running(false, false);
  fake_systemcore_diag_set_subsystems(false, false, false, false, false, false, false);
  for (int group = 0; group < 3; ++group) {
    fake_systemcore_diag_set_channels(group, false, 0, 0, nullptr);
  }
  fake_systemcore_diag_set_hub_demo(false);

  if (sample != 0) {
    page_def_t parsed_for_samples;
    page_def_error_t sample_err;
    if (page_def_parse(json, static_cast<size_t>(len), &parsed_for_samples, &sample_err)) {
      install_sample_data(parsed_for_samples, overrides != nullptr ? overrides : "");
    }
  }

  fake_nt4_set_status("Connected");
  fake_nt4_set_active_page(kPageKey);
  page_manager_poll();
  page_manager_poll();
  if (std::strcmp(page_manager_active_page_key(), kPageKey) != 0) {
    g_info = "{\"ok\":false,\"status\":\"the page did not activate\"}";
    return 2;
  }
  advance(100);
  fake_advance_time_ms(1000);
  advance(100);
  advance(10000);  // the page indicator's hold and fade
  lv_timer_handler();
  lv_refr_now(display);

  // Where each widget's card landed on the panel, from LVGL itself, so the editor's overlay lines up
  // with the picture exactly. The page container is the screen's first child and its children are the
  // cards in widget order.
  char status[1024];
  page_loader_format_status(status, sizeof(status));
  g_info = "{\"ok\":true,\"status\":";
  append_escaped(g_info, status);
  g_info += ",\"widgets\":[";
  page_def_t parsed;
  page_def_error_t err;
  page_def_parse(json, static_cast<size_t>(len), &parsed, &err);
  lv_obj_t *container = lv_obj_get_child(screen, 0);
  const uint32_t cards = container != nullptr ? lv_obj_get_child_count(container) : 0;
  for (uint32_t i = 0; i < parsed.widget_count && i < cards; ++i) {
    lv_area_t area;
    lv_obj_get_coords(lv_obj_get_child(container, static_cast<int32_t>(i)), &area);
    const int32_t w = area.x2 - area.x1 + 1;
    const int32_t h = area.y2 - area.y1 + 1;
    const WidgetMinSize *min = widget_min_size(page_loader_widget_type(parsed.widgets[i].kind));
    const bool too_small = min != nullptr && widget_too_small(*min, w, h);
    char buf[128];
    std::snprintf(buf, sizeof(buf), "%s{\"x\":%d,\"y\":%d,\"w\":%d,\"h\":%d,\"tooSmall\":%s}",
                  i == 0 ? "" : ",", static_cast<int>(area.x1), static_cast<int>(area.y1),
                  static_cast<int>(w), static_cast<int>(h), too_small ? "true" : "false");
    g_info += buf;
  }
  g_info += "]}";
  return 0;
}

PB_EXPORT int pb_width() {
  return g_width;
}
PB_EXPORT int pb_height() {
  return g_height;
}
PB_EXPORT const uint16_t *pb_framebuffer() {
  return g_framebuffer.data();
}
PB_EXPORT const char *pb_info() {
  return g_info.c_str();
}
