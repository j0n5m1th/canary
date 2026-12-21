// Golden-image renderer: draws the REAL built-in pages for the pixel
// regression gate (scripts/golden-images.py). Unlike main.cpp's hand-copied
// scenes, this links the real page_manager.cpp / page_registry.cpp and every
// NT4-bound widget (the same source set as the host tests' canary_pages
// library in tests/cmake/libs.cmake, against the same host fakes in tests/fakes/),
// so a change to a page's layout, a card label, a provider's wiring or the
// theme changes the picture and fails the check.
//
// One process renders one picture, so every run starts from pristine static
// state (page_manager and the widgets keep file-scope state):
//
//   golden_render list                      -- one built-in page key per line
//   golden_render render <out.bmp> <page_key> <landscape|portrait> [variant]
//
// page_key is a kBuiltinPages key, or "Cam:Cam0" for the discovered-camera
// page chrome (no live video: the fake camera stream never produces frames).
// variants:
//   (none)      settled page: the page indicator has long since faded out
//   indicator   the moment after the page appeared, page indicator showing
//   worst       the longest values/fault lists the real providers can produce
//
// The "Connecting" page (the splash shown while NT4 is down) takes: (none) = looking for the
// first server, on its second candidate; reconnecting = a connection dropped, only its server
// listed; nousb = the USB link is not up yet.
//
// System menu scenes (page keys "Sys:Menu", "Sys:Diag" and "Sys:Ring", see system_scene() below):
// Sys:Menu takes idle (every row usable), blocked (the robot is enabled), offline (no Systemcore),
// pressed (a finger just landed on Reboot Systemcore), holding (the same finger 700 ms later, the
// fill running) and sending (Restart Robot Code is on its way); Sys:Diag is the diagnostics page with
// its X; Sys:Ring is the ring filling toward a long press, over a page.
//
// Selectable scenes (page keys "Sel:Auto" and "Sel:Disc", see selectable_prepare() /
// selectable_act() below) take their own variants instead: default, confirmed, unconfirmed,
// noopts, dimmed, picker, pickerfew (Sel:Auto: a custom page with two selectable cards, the second
// with a robot default; the picker variants open the picker on the first / second card) and, for
// Sel:Disc, the card of a selectable built straight on the screen with NT4 down.
//
// Button group scenes (page keys "Btn:Grp", "Btn:Msg" and "Btn:Disc", see button_group_prepare() /
// button_group_act() below) take their own variants: default, selected, unconfirmed, unknown for
// Btn:Grp (three groups of 2, 3 and 4 options on one custom page, as a page author would declare
// them: two one-row groups and a two-row one), messages for Btn:Msg (no options, too many options,
// not announced) and, for Btn:Disc, a group built straight on the screen with NT4 down.
//
// Determinism: LVGL's tick is a counter this file advances by hand (never the
// wall clock), the host fakes return fixed strings, NT4 never delivers a value
// (every NT4-bound widget shows its documented "pending" state), no swipe hint
// is given (so no slide animation), and the burn-in pixel shift is at its
// rest position (step 0) on every render.

#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "lvgl.h"

#include "bmp_writer.h"
#include "board/board_info.h"
#include "nt4/networktables_ws.h"
#include "pages/page_loader.h"
#include "pages/page_manager.h"
#include "pages/page_registry.h"
#include "system_menu/system_menu_state.h"
#include "widgets/lv_connection_splash_format.h"
#include "widgets/lv_exit_button.h"
#include "widgets/lv_hold_ring.h"
#include "system_menu/lv_system_menu.h"
#include "widgets/lv_theme_canary.h"

#include "fake_networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4_widgets/nt4_selectable.h"
#include "pico/time.h"
#include "systemcore_diag/systemcore_diag_client.h"

extern "C" {
#include "alerts/alerts_protocol.h"
#include "alerts/alerts_table.h"
#include "robot_contact/robot_contact.h"
}

// Test hooks implemented by the host fakes (tests/fakes/).
void fake_systemcore_diag_set_faults(const char *value);
void fake_systemcore_diag_set_code_running(bool has, bool running);
void fake_systemcore_diag_set_subsystems(bool has, bool usb_ok, bool rsl_ok, bool io_ok,
                                         bool i2c_ok, bool display_ok, bool imu_ok);
void fake_systemcore_diag_set_hub_demo(bool has);
void fake_systemcore_diag_set_canivore(bool has, const canivore_status_t *status);
void fake_systemcore_diag_set_hub_bool(int which, bool has, bool value);
void fake_systemcore_diag_set_hub_text(int which, bool has, const char *text);
void fake_systemcore_diag_set_readout(int which, bool has, const readout_t *readout);
void fake_systemcore_diag_set_channels(int group, bool has, uint8_t fault, uint8_t count,
                                       const uint8_t *states);
void fake_systemcore_diag_set_osver(const char *value);
void fake_systemcore_diag_set_cpu_and_temp(const char *cpu, const char *temp);
void fake_diagnostics_set_worst_case(bool worst);
void fake_systemcore_diag_set_can_synthetic(bool synthetic);
void fake_connection_status_set(const LVConnectionSplashModel &snapshot);
LVConnectionSplashModel fake_connection_status_default();

namespace {

// The board's logical landscape size; its portrait size is the same turned a quarter.
constexpr int32_t kLandscapeWidth = canary_board_info().default_width;
constexpr int32_t kLandscapeHeight = canary_board_info().default_height;

uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

std::vector<uint16_t> g_framebuffer;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

// Advances the fake clock in small steps, running LVGL's timers each step, so
// every animation (indicator fade, any widget transition) runs to its end
// exactly the same way on every machine.
void advance(uint32_t ms) {
  const uint32_t step_ms = 20;
  for (uint32_t done = 0; done < ms; done += step_ms) {
    g_tick_ms += step_ms;
    page_manager_poll();
    lv_timer_handler();
  }
}

// ---- the Selectable scenes -----------------------------------------------------------

constexpr const char *kAutoBase = "/Tunables/Auto Selectable";

void set_options(const char *topic, std::initializer_list<const char *> items) {
  std::vector<const char *> v(items);
  fake_nt4_set_string_array(topic, v.data(), v.size());
}

// What the robot has published for the scene, and whether the board's clock is synced. Called
// before the page is asked for, so the widgets' first poll sees it.
void selectable_prepare(const char *variant) {
  fake_nt4_clear_all_strings();
  nt4_clock_sync_reset();
  const bool synced = std::strcmp(variant, "dimmed") != 0;
  if (synced) {
    nt4_clock_sync_note_ping_sent(1000);
    nt4_clock_sync_on_pong(5000, 1000, 1200);
  }

  const bool many = std::strcmp(variant, "picker") == 0;
  if (many) {
    // 16 options, one of them longer than the row: scrolling, the scrollbar and the ellipsis.
    set_options("/Tunables/Auto Selectable/options",
                {"Do Nothing", "Leave", "Score 1 Left", "Score 1 Center", "Score 1 Right",
                 "Score 2 Left", "Score 2 Center", "Score 2 Right", "Three Piece Left",
                 "Three Piece Right", "Four Piece Center", "Defense Only", "Mobility Plus Wait",
                 "Steal Neutral Pieces And Return", "Test Path A", "Test Path B"});
  } else if (std::strcmp(variant, "noopts") == 0) {
    set_options("/Tunables/Auto Selectable/options", {});
  } else {
    set_options("/Tunables/Auto Selectable/options",
                {"Do Nothing", "Leave", "Score 1 Left", "Score 2 Center", "Three Piece Right"});
  }
  if (std::strcmp(variant, "noopts") != 0) {
    set_options("/Tunables/Pass Selectable/options", {"NEUTRAL", "ALLIANCE", "OPPONENT"});
    fake_nt4_set_string("/Tunables/Pass Selectable/default", "NEUTRAL");
  }
  fake_nt4_set_string("/Tunables/Auto Selectable/default", "");

  if (std::strcmp(variant, "confirmed") == 0) {
    fake_nt4_set_string("/Tunables/Auto Selectable/selected/value", "Score 2 Center");
    fake_nt4_set_string("/Tunables/Pass Selectable/selected/value", "ALLIANCE");
  } else if (std::strcmp(variant, "unconfirmed") == 0) {
    fake_nt4_set_string("/Tunables/Auto Selectable/selected/value", "Leave");
  } else if (many) {
    fake_nt4_set_string("/Tunables/Auto Selectable/selected/value", "Score 2 Right");
  } else if (std::strcmp(variant, "pickerfew") == 0) {
    fake_nt4_set_string("/Tunables/Pass Selectable/selected/value", "ALLIANCE");
  }
}

// The finger doing what the scene needs, once the page is up: opens a picker, or picks a row.
void selectable_act(const char *variant) {
  lv_obj_t *container = lv_obj_get_child(lv_screen_active(), 0);
  lv_obj_t *auto_card = lv_obj_get_child(container, 0);
  lv_obj_t *pass_card = lv_obj_get_child(container, 1);
  const bool picker = std::strcmp(variant, "picker") == 0;
  const bool few = std::strcmp(variant, "pickerfew") == 0;
  if (picker || few) {
    lv_obj_send_event(few ? pass_card : auto_card, LV_EVENT_CLICKED, nullptr);
    advance(60);
  } else if (std::strcmp(variant, "unconfirmed") == 0) {
    lv_obj_send_event(auto_card, LV_EVENT_CLICKED, nullptr);
    fake_advance_time_ms(SelectableLimits::kSettleMs + 20);
    page_manager_poll();
    lv_obj_t *overlay =
        lv_obj_get_child(lv_layer_top(), lv_obj_get_child_count(lv_layer_top()) - 1);
    lv_obj_t *list = lv_obj_get_child(overlay, 1);
    lv_obj_send_event(lv_obj_get_child(list, 2), LV_EVENT_CLICKED, nullptr);  // "Score 1 Left"
    fake_advance_time_ms(SelectableLimits::kRowFlashMs + 20);
    page_manager_poll();  // the flash is over: the picker closes
    advance(60);
  }
}

// ---- the System menu, the diagnostics X and the hold ring ---------------------------------------

bool g_finger_down = false;
lv_point_t g_finger_point = {0, 0};

void finger_read_cb(lv_indev_t *, lv_indev_data_t *data) {
  data->state = g_finger_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  data->point = g_finger_point;
}

LVSystemMenuModel system_menu_model(const char *variant) {
  using system_menu::Item;
  LVSystemMenuModel model;
  model.firmware = "Running firmware v0.3.2 (a1b2c3d)";
  model.inset_px = PAGE_MANAGER_SAFE_AREA_INSET_PX;
  LVSystemMenuRow &restart = model.rows[static_cast<size_t>(Item::kRestartRobotCode)];
  LVSystemMenuRow &reboot = model.rows[static_cast<size_t>(Item::kRebootSystemcore)];
  if (std::strcmp(variant, "blocked") == 0) {
    restart.enabled = reboot.enabled = false;
    restart.status = reboot.status = system_menu::reason_text(system_menu::Reason::kRobotEnabled);
  } else if (std::strcmp(variant, "offline") == 0) {
    restart.enabled = reboot.enabled = false;
    restart.status = reboot.status = system_menu::reason_text(system_menu::Reason::kNotConnected);
  } else if (std::strcmp(variant, "sending") == 0) {
    restart.busy = true;
    restart.status = "Sending...";
    reboot.enabled = false;
  }
  return model;
}

// One of the System scenes, over the FMS page. Returns false for an unknown scene or variant.
bool system_scene(const char *page_key, const char *variant) {
  using system_menu::Item;
  static const LVSystemMenuListener listener = {nullptr, nullptr, nullptr};
  if (std::strcmp(page_key, "Sys:Menu") == 0) {
    static const char *const known[] = {"idle",    "blocked", "offline",
                                        "pressed", "holding", "sending"};
    bool ok = false;
    for (const char *k : known) {
      ok = ok || std::strcmp(variant, k) == 0;
    }
    if (!ok) {
      return false;
    }
    lv_indev_t *finger = lv_indev_create();
    lv_indev_set_type(finger, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(finger, finger_read_cb);
    lv_timer_set_period(lv_indev_get_read_timer(finger), 10);
    static LVSystemMenu *menu = new LVSystemMenu(listener, system_menu_model(variant));
    advance(system_menu::kSettleMs + 100);  // the menu is listening
    const bool touching =
        std::strcmp(variant, "pressed") == 0 || std::strcmp(variant, "holding") == 0;
    if (touching) {
      lv_obj_t *row = menu->row(Item::kRebootSystemcore);
      lv_obj_update_layout(lv_screen_active());
      lv_area_t area;
      lv_obj_get_coords(row, &area);
      g_finger_point = {(area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2};
      g_finger_down = true;
      advance(std::strcmp(variant, "holding") == 0 ? 720 : 40);
    }
    return true;
  }
  if (std::strcmp(page_key, "Sys:Diag") == 0) {
    page_manager_show_diagnostics();
    advance(100);
    static LVExitButton *button =
        new LVExitButton(PAGE_MANAGER_SAFE_AREA_INSET_PX, nullptr, nullptr);
    (void)button;
    advance(100);
    return true;
  }
  if (std::strcmp(page_key, "Sys:Ring") == 0) {
    advance(10000);  // the page indicator has long since faded: the ring is the only overlay
    static LVHoldRing *ring = new LVHoldRing(228, 140);
    ring->set_percent(60);
    advance(100);
    return true;
  }
  return false;
}

// ---- the button group scenes -----------------------------------------------------------------

constexpr const char *kIntakeBase = "/Tunables/Intake Mode";
constexpr const char *kPassBase = "/Tunables/Pass Selectable";
constexpr const char *kRouteBase = "/Tunables/Auto Route";

void button_group_prepare(const char *page_key, const char *variant) {
  fake_nt4_clear_all_strings();
  nt4_clock_sync_reset();
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1200);

  if (std::strcmp(page_key, "Btn:Msg") == 0) {
    // No options at all, five options (too many for a group), and one never announced.
    set_options("/Tunables/Intake Mode/options", {});
    set_options("/Tunables/Pass Selectable/options", {"A", "B", "C", "D", "E"});
    return;
  }

  set_options("/Tunables/Intake Mode/options", {"Floor", "Source"});
  fake_nt4_set_string("/Tunables/Intake Mode/default", "Floor");
  set_options("/Tunables/Pass Selectable/options", {"NEUTRAL", "ALLIANCE", "OPPONENT"});
  fake_nt4_set_string("/Tunables/Pass Selectable/default", "NEUTRAL");
  set_options("/Tunables/Auto Route/options", {"Left", "Center", "Right", "Far Right Long Name"});
  fake_nt4_set_string("/Tunables/Auto Route/default", "Center");

  if (std::strcmp(variant, "selected") == 0) {
    fake_nt4_set_string("/Tunables/Intake Mode/selected/value", "Source");
    fake_nt4_set_string("/Tunables/Pass Selectable/selected/value", "ALLIANCE");
    fake_nt4_set_string("/Tunables/Auto Route/selected/value", "Far Right Long Name");
  } else if (std::strcmp(variant, "unknown") == 0) {
    // The robot's value is not one of the options: nothing selected, the default stays marked.
    fake_nt4_set_string("/Tunables/Intake Mode/selected/value", "Nope");
    fake_nt4_set_string("/Tunables/Pass Selectable/selected/value", "Nope");
    fake_nt4_set_string("/Tunables/Auto Route/selected/value", "Nope");
  }
}

// The finger on one button of each group: the choice is sent and shows as unconfirmed.
void button_group_act(const char *variant) {
  if (std::strcmp(variant, "unconfirmed") != 0) {
    return;
  }
  lv_obj_t *container = lv_obj_get_child(lv_screen_active(), 0);
  const int32_t picks[3] = {1, 2, 0};
  for (int32_t i = 0; i < 3; ++i) {
    lv_obj_t *group = lv_obj_get_child(lv_obj_get_child(container, i), 1);
    lv_obj_send_event(lv_obj_get_child(group, picks[i]), LV_EVENT_CLICKED, nullptr);
  }
  fake_advance_time_ms(SelectableLimits::kRowFlashMs + 20);
  page_manager_poll();  // the flash is over
  advance(60);
}

// ---- custom-page scenes: JSON definitions fed through the real page loader --------------------
//
// Every synthetic custom page below is written as the JSON a robot program would publish to
// /Canary/Pages/<key> (docs/nt4-api.md), and reaches page_manager only through the real NT4 router, the
// real strict parser (page_def_json.c) and the real page loader, so a scene exercises that whole
// path and a definition the strict format rejects fails the render.

struct Cell {
  int col, row, cols, rows;
};

// One widget of a scene page. `type` is the format's `type` string; decimals < 0 leaves the
// member out (kinds that take none); the strict format has no firmware defaults, so every kind's
// own default is spelled out here.
struct SceneWidget {
  const char *type;
  const char *topic;  // nullptr for can_status
  const char *label;
  int decimals = -1;
  const char *unit = nullptr;
  bool invert = false;
  bool range = false;
  double min = 0.0;
  double max = 100.0;
  Cell land{};
  Cell port{};  // used only on a page with its own portrait grid
};

struct ScenePage {
  std::string key;
  int cols = 8;
  int rows = 4;
  int portrait_cols = 0;  // 0: "portrait": "same"
  int portrait_rows = 0;
  std::vector<SceneWidget> widgets;
};

void append_cell(std::string &out, const char *name, const Cell &c) {
  char buf[96];
  std::snprintf(buf, sizeof(buf), "\"%s\":{\"at\":[%d,%d],\"size\":[%d,%d]}", name, c.col, c.row,
                c.cols, c.rows);
  out += buf;
}

std::string scene_json(const ScenePage &page, int order) {
  char buf[256];
  std::string out;
  std::snprintf(buf, sizeof(buf), "{\"version\":1,\"order\":%d,\"landscape\":{\"grid\":[%d,%d]},",
                order, page.cols, page.rows);
  out += buf;
  if (page.portrait_cols == 0) {
    out += "\"portrait\":\"same\",";
  } else {
    std::snprintf(buf, sizeof(buf), "\"portrait\":{\"grid\":[%d,%d]},", page.portrait_cols,
                  page.portrait_rows);
    out += buf;
  }
  out += "\"widgets\":[";
  for (size_t i = 0; i < page.widgets.size(); ++i) {
    const SceneWidget &w = page.widgets[i];
    out += i == 0 ? "{" : ",{";
    out += std::string("\"type\":\"") + w.type + "\"";
    if (w.topic != nullptr) {
      out += std::string(",\"topic\":\"") + w.topic + "\"";
    }
    out += std::string(",\"label\":\"") + w.label + "\"";
    if (w.range) {
      std::snprintf(buf, sizeof(buf), ",\"min\":%g,\"max\":%g", w.min, w.max);
      out += buf;
    }
    if (w.decimals >= 0) {
      std::snprintf(buf, sizeof(buf), ",\"decimals\":%d", w.decimals);
      out += buf;
    }
    if (w.unit != nullptr) {
      out += std::string(",\"unit\":\"") + w.unit + "\"";
    }
    if (w.invert) {
      out += ",\"invert\":true";
    }
    out += ",";
    append_cell(out, "landscape", w.land);
    if (page.portrait_cols != 0) {
      out += ",";
      append_cell(out, "portrait", w.port);
    }
    out += "}";
  }
  out += "]}";
  return out;
}

// Publishes the pages the way a robot program does: announce each /Canary/Pages/<key> as a string
// topic, deliver its JSON, and let the loader register them. Returns false (and says why) when a
// definition was not accepted.
bool publish_scene_pages(const std::vector<ScenePage> &pages) {
  page_loader_init();
  fake_nt4_set_status("Connected");
  const nt4_router_t *router = page_loader_router();
  uint32_t now_ms = 1000;
  bool ok = true;
  for (size_t i = 0; i < pages.size(); ++i) {
    const std::string name = std::string(PAGE_LOADER_TOPIC_PREFIX) + pages[i].key;
    const uint32_t id = 100 + static_cast<uint32_t>(i);
    if (router->classify(name.c_str(), true) != NT4_ROUTE_CLAIM) {
      std::fprintf(stderr, "[golden_render] '%s' is not claimed by the page loader\n",
                   name.c_str());
      return false;
    }
    router->announce(id, name.c_str(), "string");
    const std::string json = scene_json(pages[i], static_cast<int>(i));
    router->string_value(id, json.data(), json.size());
    page_loader_poll(now_ms);
    now_ms += 1000;
  }
  fake_nt4_set_status("Idle");  // the scene's own "go connected" step comes later
  size_t count = 0;
  page_loader_pages(&count);
  if (count != pages.size()) {
    char status[1024];
    page_loader_format_status(status, sizeof(status));
    std::fprintf(stderr, "[golden_render] the page loader accepted %u of %u scene pages: %s\n",
                 static_cast<unsigned>(count), static_cast<unsigned>(pages.size()), status);
    ok = false;
  }
  return ok;
}

// ---- the size-matrix scenes -------------------------------------------------------------------

constexpr const char *kSizeTopic = "/mx/value";

// The widget for one `kind` at the given span, or false for an unknown kind.
bool size_scene_widget(const char *kind, int cs, int rs, const char *stress, SceneWidget *out) {
  struct Kind {
    const char *name;
    const char *type;
    const char *label;
    const char *topic;
    int decimals;  // the kind's own default
    bool range;
  };
  static const Kind kinds[] = {
      {"bool", "boolean", "Has Target", kSizeTopic, -1, false},
      {"num", "numeric", "Distance", kSizeTopic, 1, false},
      {"str", "string", "Auto State", kSizeTopic, -1, false},
      {"pose", "pose2d", "Pose", kSizeTopic, -1, false},
      {"volt", "voltage_view", "Battery", kSizeTopic, -1, false},
      {"bar", "number_bar", "Arm Angle", kSizeTopic, 1, true},
      {"gauge", "radial_gauge", "RPM", kSizeTopic, 1, true},
      {"match", "match_time", "Match", kSizeTopic, -1, false},
      {"color", "color_view", "Status", kSizeTopic, -1, false},
      {"cmd", "command_button", "Run Auto", "/Tunables/Run Auto", -1, false},
      {"sel", "selectable", "Auto Selectable", "/Tunables/Auto Selectable", -1, false},
      {"group", "button_group", "Pass Selectable", kPassBase, -1, false},
      {"toggle", "toggle_switch", "Shooter Enabled", kSizeTopic, -1, false},
      {"slider", "number_slider", "Hood Angle", kSizeTopic, 0, true},
  };
  // "label": a long key label, to see how each card treats text it cannot fit.
  static const char kLongLabel[] = "Left Side Coral Scoring Level";
  for (const Kind &k : kinds) {
    if (std::strcmp(k.name, kind) == 0) {
      *out = SceneWidget{k.type, k.topic, std::strcmp(stress, "label") == 0 ? kLongLabel : k.label};
      out->decimals = k.decimals;
      out->range = k.range;
      out->land = Cell{0, 0, cs, rs};
      return true;
    }
  }
  return false;
}

// Fixed values for every kind (the fakes serve one numeric, one bool, one raw and per-topic strings).
void size_scene_prepare(const char *kind, const char *stress) {
  fake_nt4_clear_all_strings();
  nt4_clock_sync_reset();
  nt4_clock_sync_note_ping_sent(1000);
  nt4_clock_sync_on_pong(5000, 1000, 1200);
  double number = std::strcmp(kind, "volt") == 0    ? 12.1
                  : std::strcmp(kind, "match") == 0 ? 83.0
                                                    : 63.5;
  const char *text = std::strcmp(kind, "color") == 0 ? "#2f9cff" : "Scoring Left Coral";
  if (std::strcmp(stress, "big") == 0) {
    number = 123456.789;
  } else if (std::strcmp(stress, "neg") == 0) {
    number = -1234.5;
  } else if (std::strcmp(stress, "tiny") == 0) {
    number = 0.0004;
  } else if (std::strcmp(stress, "long") == 0) {
    text = "This is an unreasonably long auto routine name, 12345 characters";
  } else if (std::strcmp(stress, "empty") == 0) {
    text = "";
  }
  fake_nt4_set_numeric_values(kSizeTopic, true, number, false, 0);
  fake_nt4_set_bool(kSizeTopic, true);
  fake_nt4_set_string(kSizeTopic, text);
  uint8_t pose[24];
  const double v[3] = {3.456, 7.89, 1.5708};
  std::memcpy(pose, v, sizeof(pose));
  fake_nt4_set_raw(kSizeTopic, pose, sizeof(pose));
  if (std::strcmp(kind, "sel") == 0) {
    selectable_prepare("confirmed");
  }
  if (std::strcmp(kind, "cmd") == 0) {
    fake_nt4_set_bool("/Tunables/Run Auto/running", false);
  }
  if (std::strcmp(kind, "group") == 0) {
    button_group_prepare("Btn:Grp", "selected");
  }
}

}  // namespace

// What the hub presets are given: "empty" (default would be a healthy bench) is nothing heard yet,
// "alarm" a fault in every reading.
void hub_row(readout_t *r, const char *label, const char *value, uint8_t level) {
  readout_row_t &row = r->row[r->count++];
  std::snprintf(row.label, sizeof(row.label), "%s", label);
  std::snprintf(row.value, sizeof(row.value), "%s", value);
  row.level = level;
}

void hub_scene_prepare(const char *variant) {
  if (std::strcmp(variant, "empty") == 0) {
    fake_systemcore_diag_set_hub_demo(false);
    return;
  }
  fake_systemcore_diag_set_hub_demo(true);
  if (std::strcmp(variant, "alarm") != 0) {
    return;
  }
  fake_systemcore_diag_set_hub_bool(0, true, false);  // brownout_ok: browned out
  fake_systemcore_diag_set_hub_bool(1, true, false);  // io_link_ok: the link has dropped
  fake_systemcore_diag_set_hub_bool(2, true, false);  // code_ready
  fake_systemcore_diag_set_hub_bool(3, true, true);   // watchdog_active
  fake_systemcore_diag_set_hub_text(0, true, "1.20 A");
  fake_systemcore_diag_set_hub_text(1, true, "0 / 0 Hz");
  fake_systemcore_diag_set_hub_text(3, true, "E: Robot code crashed");
  fake_systemcore_diag_set_hub_text(4, true, "CRASH: NullPointerException");
  readout_t r{};
  hub_row(&r, "Brownout", "4", READOUT_FAULT);
  hub_row(&r, "IO", "2", READOUT_WARN);
  hub_row(&r, "RSL", "0", READOUT_NORMAL);
  hub_row(&r, "USB", "31", READOUT_FAULT);
  hub_row(&r, "Display", "123456", READOUT_FAULT);
  hub_row(&r, "IMU", "0", READOUT_NORMAL);
  hub_row(&r, "CAN down", "1", READOUT_WARN);
  hub_row(&r, "CAN n/a", "0", READOUT_NORMAL);
  fake_systemcore_diag_set_readout(0, true, &r);
  r = {};
  hub_row(&r, "Code", "None", READOUT_WARN);
  hub_row(&r, "Watchdog", "Active", READOUT_GOOD);
  hub_row(&r, "Language", "--", READOUT_PENDING);
  hub_row(&r, "Framework", "--", READOUT_PENDING);
  hub_row(&r, "WPILib", "--", READOUT_PENDING);
  fake_systemcore_diag_set_readout(6, true, &r);
  canivore_status_t canivore{};  // the error counters are rising
  canivore.health = CAN_BUS_UNHEALTHY;
  canivore.utilization_known = true;
  canivore.utilization_hundredths_percent = 3500;
  canivore.fps_known = true;
  canivore.frames_per_second = 910;
  fake_systemcore_diag_set_canivore(true, &canivore);
}

int main(int argc, char **argv) {
  if (argc >= 2 && std::strcmp(argv[1], "list") == 0) {
    for (size_t i = 0; i < kBuiltinPageCount; ++i) {
      std::printf("%s\n", kBuiltinPages[i].key);
    }
    return 0;
  }
  if (argc < 5 || std::strcmp(argv[1], "render") != 0) {
    std::fprintf(stderr,
                 "usage: golden_render list | render <out.bmp> <page_key> <landscape|portrait> "
                 "[indicator|worst]\n");
    return 2;
  }
  const char *out_path = argv[2];
  const char *page_key = argv[3];
  const bool portrait = std::strcmp(argv[4], "portrait") == 0;
  const char *variant = argc >= 6 ? argv[5] : "";
  if (!portrait && std::strcmp(argv[4], "landscape") != 0) {
    std::fprintf(stderr, "[golden_render] orientation must be landscape or portrait\n");
    return 2;
  }
  const bool want_indicator = std::strcmp(variant, "indicator") == 0;
  const bool worst = std::strcmp(variant, "worst") == 0;
  // "ready" (Pre-Match and Factory): everything the page can show lit -- the auto selectable found with a
  // routine confirmed, robot code running, the driver station and the FMS linked, two alerts.
  const bool ready = std::strcmp(variant, "ready") == 0;
  // "live" (Swerve and Field): the robot driving, so the pose, speeds and module arrows have values.
  const bool live = std::strcmp(variant, "live") == 0;
  const bool connecting_scene = std::strcmp(page_key, "Connecting") == 0;
  const bool selectable_scene = std::strncmp(page_key, "Sel:", 4) == 0;
  const bool button_scene = std::strncmp(page_key, "Btn:", 4) == 0;
  const bool can_scene = std::strncmp(page_key, "Can:", 4) == 0;
  // "Sz:<kind>:<cols>x<rows>:<gridcols>x<gridrows>": one custom-page widget of <kind> at that span on
  // that grid (see size_scene_widget()), for the size-matrix contact sheets (scripts/widget-sizes.py).
  const bool size_scene = std::strncmp(page_key, "Sz:", 3) == 0;
  const bool portrait_scene = std::strcmp(page_key, "Port:Demo") == 0;
  // "Sys:Menu" / "Sys:Diag" / "Sys:Ring": the System menu, the diagnostics page with its X, the hold ring.
  const bool sys_scene = std::strncmp(page_key, "Sys:", 4) == 0;
  // "Wr:Demo": the writable widgets (toggle switch, number slider) in the states they can show.
  const bool write_scene = std::strncmp(page_key, "Wr:", 3) == 0;
  const bool hub_scene = std::strncmp(page_key, "Hub:", 4) == 0;
  char size_kind[16] = {};
  char size_stress[16] = {};
  std::vector<ScenePage>
      scene_pages;  // the custom pages this scene publishes (JSON, via the loader)
  if (size_scene) {
    int cs = 0, rs = 0, gc = 0, gr = 0;
    const int parsed = std::sscanf(page_key, "Sz:%15[a-z]:%dx%d:%dx%d:%15[a-z]", size_kind, &cs,
                                   &rs, &gc, &gr, size_stress);
    SceneWidget widget{};
    if (parsed < 5 || !size_scene_widget(size_kind, cs, rs, size_stress, &widget)) {
      std::fprintf(stderr, "[golden_render] bad size scene '%s'\n", page_key);
      return 2;
    }
    ScenePage page;
    page.key = page_key;
    page.cols = gc;
    page.rows = gr;
    page.widgets.push_back(widget);
    scene_pages.push_back(page);
  }
  if (variant[0] != '\0' && !want_indicator && !worst && !ready && !live && !selectable_scene &&
      !button_scene && !can_scene && !size_scene && !portrait_scene && !write_scene && !hub_scene &&
      !connecting_scene && !sys_scene) {
    std::fprintf(stderr, "[golden_render] unknown variant '%s'\n", variant);
    return 2;
  }

  const int32_t width = portrait ? kLandscapeHeight : kLandscapeWidth;
  const int32_t height = portrait ? kLandscapeWidth : kLandscapeHeight;

  lv_init();
  // The renderers draw a connected, disabled Robot, which the Board's first robot_contact_poll()
  // would unlock; nothing polls here, so clear the fail-closed boot default by hand.
  robot_contact::detail::g_locked = false;
  lv_tick_set_cb(tick_cb);
  lv_display_t *display = lv_display_create(width, height);
  g_framebuffer.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  // Fixed inputs for the providers the pages show.
  fake_systemcore_diag_set_cpu_and_temp("20.9%",
                                        "45.0\xC2\xB0"
                                        "C");
  fake_systemcore_diag_set_osver("limelightosr-2027.0.0-alpha14");
  fake_systemcore_diag_set_faults(worst ? "Brownout, IO, RSL, USB, Display, IMU" : "none");
  fake_diagnostics_set_worst_case(worst);

  // The DriverStation ControlWord a robot would publish: enabled (bit 58),
  // DS attached (bit 61), little-endian -- so the FMS page shows both lit and
  // unlit boxes instead of four identical "pending" ones.
  const uint64_t control_word =
      ready ? ((1ULL << 60) | (1ULL << 61)) : ((1ULL << 58) | (1ULL << 61));
  uint8_t raw[8];
  for (int i = 0; i < 8; ++i) {
    raw[i] = static_cast<uint8_t>(control_word >> (8 * i));
  }
  fake_nt4_set_raw("/DriverStation/ControlWord", raw, sizeof(raw));

  // The discovered-camera page, as camera/camera_pages.cpp registers it.
  static WidgetDescriptor camera_widgets[] = {
      {"/Canary/Cameras/Cam0/StreamURL", "Cam0", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor camera_pages[] = {
      {"Cam:Cam0", 1, 1, camera_widgets, 1},
  };

  // The Selectable scene's page: two selectable cards, as a custom page would declare them.
  if (selectable_scene) {
    ScenePage page;
    page.key = "Sel:Auto";
    page.widgets = {
        {"selectable", "/Tunables/Auto Selectable", "Auto Selectable", -1, nullptr, false, false, 0,
         100, Cell{0, 0, 8, 1}},
        {"selectable", "/Tunables/Pass Selectable", "Pass Selectable", -1, nullptr, false, false, 0,
         100, Cell{0, 1, 4, 1}},
    };
    scene_pages.push_back(page);
  }

  // The button group scenes' pages: three groups (2, 3 and 4 options) as a custom page would
  // declare them, and one page of the messages a group shows instead of buttons.
  if (button_scene) {
    for (const char *key : {"Btn:Grp", "Btn:Msg"}) {
      ScenePage page;
      page.key = key;
      page.widgets = {
          {"button_group", kIntakeBase, "Intake Mode", -1, nullptr, false, false, 0, 100,
           Cell{0, 0, 8, 1}},
          {"button_group", kPassBase, "Pass Selectable", -1, nullptr, false, false, 0, 100,
           Cell{0, 1, 8, 1}},
          {"button_group", kRouteBase, "Auto Route", -1, nullptr, false, false, 0, 100,
           Cell{0, 2, 8, 2}},
      };
      scene_pages.push_back(page);
    }
  }

  // The CAN widget scenes: a custom page holding two CAN widgets, a big and a small footprint,
  // in four layouts (one widget type: the card chooses readout or LEDs from its size). A custom
  // page names no CAN provider, so page_manager supplies the Systemcore's (the fake, here switched
  // to a different health on every bus).
  if (can_scene) {
    struct CanLayout {
      const char *key;
      int cols, rows;
      Cell a, b;
    };
    // Demo: the default sizes. Tall: one column, many rows. Wide: one row, many columns.
    // Square: as many rows as columns.
    static const CanLayout layouts[] = {
        {"Can:Demo", 8, 4, {0, 0, 8, 2}, {0, 2, 4, 1}},
        {"Can:Tall", 8, 4, {0, 0, 2, 4}, {2, 0, 1, 4}},
        {"Can:Wide", 8, 4, {0, 0, 8, 1}, {0, 1, 8, 1}},
        {"Can:Square", 6, 6, {0, 0, 3, 3}, {3, 0, 3, 3}},
    };
    for (const CanLayout &layout : layouts) {
      ScenePage page;
      page.key = layout.key;
      page.cols = layout.cols;
      page.rows = layout.rows;
      page.widgets = {
          {"can_status", nullptr, "CAN", -1, nullptr, false, false, 0, 100, layout.a},
          {"can_status", nullptr, "CAN", -1, nullptr, false, false, 0, 100, layout.b},
      };
      scene_pages.push_back(page);
    }
  }

  // The portrait-layout scene: one custom page with its own landscape (8x4) and portrait (4x8)
  // layouts, the numeric / gauge / bar / boolean formatting fields (Decimals, Unit, Invert) in use.
  // Every numeric kind reads the one fake numeric topic, so what differs between them is the
  // formatting alone.
  if (portrait_scene) {
    ScenePage page;
    page.key = "Port:Demo";
    page.portrait_cols = 4;
    page.portrait_rows = 8;
    page.widgets = {
        {"numeric", kSizeTopic, "Speed", 2, " m/s", false, false, 0, 100, Cell{0, 0, 4, 1},
         Cell{0, 0, 4, 1}},
        {"radial_gauge", kSizeTopic, "RPM", 0, " rpm", false, true, 0, 100, Cell{4, 0, 2, 2},
         Cell{0, 1, 4, 3}},
        {"boolean", kSizeTopic, "Brownout", -1, nullptr, true, false, 0, 100, Cell{6, 0, 2, 1},
         Cell{0, 4, 4, 1}},
        {"number_bar", kSizeTopic, "Arm", 1, "%", false, true, 0, 100, Cell{0, 1, 4, 1},
         Cell{0, 5, 4, 1}},
        {"numeric", kSizeTopic, "Distance", 1, nullptr, false, false, 0, 100, Cell{0, 2, 8, 1},
         Cell{0, 6, 4, 1}},
    };
    scene_pages.push_back(page);
  }

  // The writable-widget scene: a toggle that is on, one whose topic the robot never published
  // (dimmed), a slider at 63.5 of 0..100 (Decimals 1, a unit), one with no value yet ("--"), a
  // wide-range slider, and a toggle in a cell too narrow for its key. The fake serves one bool and
  // one numeric, both on kSizeTopic.
  if (write_scene) {
    ScenePage page;
    page.key = "Wr:Demo";
    page.widgets = {
        {"toggle_switch", kSizeTopic, "Shooter Enabled", -1, nullptr, false, false, 0, 100,
         Cell{0, 0, 4, 1}},
        {"toggle_switch", "/mx/unseen", "Intake Down", -1, nullptr, false, false, 0, 100,
         Cell{4, 0, 4, 1}},
        {"number_slider", kSizeTopic, "Hood Angle", 1, " deg", false, true, 0, 100,
         Cell{0, 1, 8, 1}},
        {"number_slider", "/mx/unseen2", "Flywheel RPM", 0, " rpm", false, true, 0, 5000,
         Cell{0, 2, 8, 1}},
        {"toggle_switch", kSizeTopic, "Climb", -1, nullptr, false, false, 0, 100, Cell{0, 3, 2, 1}},
        {"number_slider", kSizeTopic, "Pitch", 0, nullptr, false, true, 0, 100, Cell{2, 3, 6, 1}},
    };
    scene_pages.push_back(page);
  }

  // The Systemcore hub readout scenes: the presets that read the internal hub, in two custom pages
  // (the readout cards; the boxes and one-line texts), each with a healthy bench's readings, with a
  // fault in every one, and with nothing heard yet. No preset names a topic: the fake client serves them.
  if (hub_scene) {
    ScenePage cards;
    cards.key = "Hub:Cards";
    cards.portrait_cols = 4;
    cards.portrait_rows = 8;
    cards.widgets = {
        {"fault_counts", nullptr, "Faults", -1, nullptr, false, false, 0, 100, Cell{0, 0, 3, 3},
         Cell{0, 0, 4, 3}},
        {"imu_attitude", nullptr, "IMU", -1, nullptr, false, false, 0, 100, Cell{3, 0, 3, 2},
         Cell{0, 3, 2, 2}},
        {"net_wlan0", nullptr, "WiFi", -1, nullptr, false, false, 0, 100, Cell{6, 0, 2, 2},
         Cell{2, 3, 2, 2}},
        {"can_fps", nullptr, "CAN fps", -1, nullptr, false, false, 0, 100, Cell{3, 2, 2, 2},
         Cell{0, 5, 2, 2}},
        {"robot_info", nullptr, "Robot", -1, nullptr, false, false, 0, 100, Cell{5, 2, 3, 2},
         Cell{2, 5, 2, 2}},
        {"mc_banks", nullptr, "MC Banks", -1, nullptr, false, false, 0, 100, Cell{0, 3, 3, 1},
         Cell{0, 7, 4, 1}},
    };
    scene_pages.push_back(cards);
    ScenePage rows;
    rows.key = "Hub:Rows";
    rows.rows = 6;
    rows.portrait_cols = 4;
    rows.portrait_rows = 8;
    rows.widgets = {
        {"brownout_ok", nullptr, "Brownout", -1, nullptr, false, false, 0, 100, Cell{0, 0, 4, 1},
         Cell{0, 0, 2, 1}},
        {"io_link_ok", nullptr, "IO Link", -1, nullptr, false, false, 0, 100, Cell{4, 0, 4, 1},
         Cell{2, 0, 2, 1}},
        {"code_ready", nullptr, "Code Ready", -1, nullptr, false, false, 0, 100, Cell{0, 1, 4, 1},
         Cell{0, 1, 2, 1}},
        {"watchdog_active", nullptr, "Watchdog", -1, nullptr, false, false, 0, 100,
         Cell{4, 1, 4, 1}, Cell{2, 1, 2, 1}},
        {"rail_3v3", nullptr, "3.3V Rail", -1, nullptr, false, false, 0, 100, Cell{0, 2, 4, 1},
         Cell{0, 2, 4, 1}},
        {"io_rate", nullptr, "IO Rate", -1, nullptr, false, false, 0, 100, Cell{4, 2, 4, 1},
         Cell{0, 3, 4, 1}},
        {"console_line", nullptr, "Console", -1, nullptr, false, false, 0, 100, Cell{0, 3, 8, 1},
         Cell{0, 4, 4, 1}},
        {"console_error", nullptr, "Console Error", -1, nullptr, false, false, 0, 100,
         Cell{0, 4, 4, 2}, Cell{0, 5, 4, 2}},
        {"crash_info", nullptr, "Crash", -1, nullptr, false, false, 0, 100, Cell{4, 4, 4, 2},
         Cell{0, 7, 4, 1}},
    };
    scene_pages.push_back(rows);

    // The CANivore card at the footprints a page gives it: a big one, the usual 2x1, the narrow, the tall,
    // and (in the 8x8 portrait grid, 35 px cells) the LED.
    ScenePage canivore;
    canivore.key = "Hub:Canivore";
    canivore.portrait_cols = 8;
    canivore.portrait_rows = 8;
    canivore.widgets = {
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{0, 0, 4, 2},
         Cell{0, 0, 8, 2}},
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{4, 0, 2, 1},
         Cell{0, 2, 4, 1}},
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{6, 0, 1, 1},
         Cell{4, 2, 2, 1}},
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{7, 0, 1, 1},
         Cell{6, 2, 1, 1}},
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{4, 1, 4, 1},
         Cell{7, 2, 1, 1}},
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{0, 2, 2, 1},
         Cell{0, 3, 2, 2}},
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{2, 2, 1, 2},
         Cell{2, 3, 1, 2}},
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{3, 2, 1, 1},
         Cell{3, 3, 1, 1}},
        {"canivore", nullptr, "canfd", -1, nullptr, false, false, 0, 100, Cell{4, 2, 4, 2},
         Cell{4, 3, 4, 2}},
    };
    scene_pages.push_back(canivore);
  }

  // CANARY_PREVIEW_ACCENT=RRGGBB renders the scene with that accent (what /Canary/AccentColor does);
  // unset leaves the default, so the golden images are unaffected.
  if (const char *accent_env = std::getenv("CANARY_PREVIEW_ACCENT")) {
    uint32_t accent_rgb = 0;
    if (accent_color::parse_hex(accent_env, &accent_rgb)) {
      lv_theme_canary::apply_accent(accent_rgb);
    }
  }

  lv_obj_t *screen = lv_screen_active();
  // src/boot_sequence.cpp's own screen setup, before page_manager_init().
  lv_obj_add_style(screen, &lv_theme_canary::screen_style(), 0);
  fake_nt4_set_status("Idle");
  page_manager_init(screen, kBuiltinPages, kBuiltinPageCount);
  page_manager_register_camera_pages(camera_pages, 1);
  if (!scene_pages.empty()) {
    // Only for the custom-page scenes: a registered custom page adds a swipe tier, which the page
    // indicator of every other golden would show.
    if (!publish_scene_pages(scene_pages)) {
      return 1;
    }
    if (can_scene) {
      fake_systemcore_diag_set_can_synthetic(true);
    }
    if (size_scene) {
      size_scene_prepare(size_kind, size_stress);
    }
    if (portrait_scene) {
      size_scene_prepare("num", "");
    }
    if (write_scene) {
      size_scene_prepare("slider", "");
    }
    if (hub_scene) {
      hub_scene_prepare(variant);
    }
  }

  if (sys_scene) {
    // The page underneath (the menu covers it; the diagnostics scene replaces it).
    fake_nt4_set_status("Connected");
    fake_nt4_set_active_page("FMS");
    page_manager_poll();
    page_manager_poll();
    if (!system_scene(page_key, variant)) {
      std::fprintf(stderr, "[golden_render] unknown System scene %s / %s\n", page_key, variant);
      return 2;
    }
    lv_obj_update_layout(screen);
    lv_timer_handler();
    lv_refr_now(display);
    if (!preview::write_rgb565_bmp(out_path, g_framebuffer.data(), width, height)) {
      std::fprintf(stderr, "[golden_render] failed to write %s\n", out_path);
      return 1;
    }
    std::printf("[golden_render] wrote %s (%dx%d)\n", out_path, static_cast<int>(width),
                static_cast<int>(height));
    return 0;
  }

  if (std::strcmp(page_key, "Btn:Disc") == 0) {
    // NT4 down: a group built straight on the screen (a page switches away to diagnostics when
    // NT4 drops, so the real page never shows it). Landscape or portrait, as the display is.
    lv_obj_add_flag(lv_obj_get_child(screen, 0), LV_OBJ_FLAG_HIDDEN);  // the diagnostics page
    button_group_prepare("Btn:Grp", "selected");
    NT4Selectable group(screen, "Pass Selectable", kPassBase, SelectableMode::kButtonGroup);
    fake_nt4_set_status("Connected");
    group.poll();
    fake_nt4_set_status("Retrying");
    group.poll();
    lv_obj_set_pos(group.object(), 10, 10);
    lv_obj_set_size(group.object(), width - 20, portrait ? 160 : 130);
    lv_obj_update_layout(screen);
    lv_timer_handler();
    lv_refr_now(display);
    if (!preview::write_rgb565_bmp(out_path, g_framebuffer.data(), width, height)) {
      std::fprintf(stderr, "[golden_render] failed to write %s\n", out_path);
      return 1;
    }
    std::printf("[golden_render] wrote %s (%dx%d)\n", out_path, static_cast<int>(width),
                static_cast<int>(height));
    return 0;
  }

  if (std::strcmp(page_key, "Sel:Disc") == 0) {
    // NT4 down: a selectable built straight on the screen (a page switches away to diagnostics when
    // NT4 drops, so the real page never shows this card).
    lv_obj_add_flag(lv_obj_get_child(screen, 0), LV_OBJ_FLAG_HIDDEN);  // the diagnostics page
    selectable_prepare("confirmed");
    NT4Selectable selectable(screen, "Auto Selectable", kAutoBase);
    // Connected while it reads the robot's data, then the link drops.
    fake_nt4_set_status("Connected");
    selectable.poll();
    fake_nt4_set_status("Retrying");
    selectable.poll();
    lv_obj_t *card = selectable.object();
    lv_obj_set_pos(card, 10, 10);
    lv_obj_set_size(card, width - 20, 64);
    lv_obj_update_layout(screen);
    lv_timer_handler();
    lv_refr_now(display);
    if (!preview::write_rgb565_bmp(out_path, g_framebuffer.data(), width, height)) {
      std::fprintf(stderr, "[golden_render] failed to write %s\n", out_path);
      return 1;
    }
    std::printf("[golden_render] wrote %s (%dx%d)\n", out_path, static_cast<int>(width),
                static_cast<int>(height));
    return 0;
  }
  if (selectable_scene) {
    selectable_prepare(variant);
  }
  if (button_scene) {
    button_group_prepare(page_key, variant);
  }
  if (connecting_scene) {
    LVConnectionSplashModel status = fake_connection_status_default();
    if (std::strcmp(variant, "reconnecting") == 0) {
      status.reconnecting = true;
      status.current = 0;
      status.attempt = 3;
      status.seconds_left = 0;
      status.state = LVConnectionSplashState::kRetrying;
    } else if (std::strcmp(variant, "nousb") == 0) {
      status.usb_ready = false;
      status.current = 0;
      status.attempt = 0;
      status.seconds_left = 8;
      status.state = LVConnectionSplashState::kRetrying;
    } else if (variant[0] != '\0') {
      std::fprintf(stderr, "[golden_render] unknown Connecting variant '%s'\n", variant);
      return 2;
    }
    fake_connection_status_set(status);
  }
  if (live) {
    // The CTRE topics, which the Swerve page reads until another library is detected. Pose2d is
    // x, y, rotation; ChassisVelocities is vx, vy, omega; the module states are four
    // (speed, angle) pairs, front left first.
    const auto sample = [](const char *topic, std::initializer_list<double> values) {
      uint8_t bytes[64];
      size_t length = 0;
      for (const double value : values) {
        std::memcpy(bytes + length, &value, sizeof(value));
        length += sizeof(value);
      }
      fake_nt4_set_sample_raw(topic, bytes, length);
    };
    sample("/DriveState/Pose", {8.0, 4.0, 0.7});
    sample("/DriveState/Speeds", {1.8, -0.4, 0.5});
    sample("/DriveState/ModuleStates", {2.0, 0.2, 1.8, 0.1, 2.2, 0.3, 2.1, 0.25});
  }
  if (ready) {
    selectable_prepare("confirmed");  // the selectable's options and the robot's confirmed routine
    fake_nt4_set_string("/Tunables/Auto Selectable/.type", "Selectable");
    fake_systemcore_diag_set_code_running(true, true);
    // The Factory page: every subsystem healthy, with a mix of active / idle channels (two SmartIO pins
    // in use, a device on one USB port, nothing on the I2C buses).
    fake_systemcore_diag_set_subsystems(true, true, true, true, true, true, true);
    const uint8_t io[] = {1, 2, 1, 1, 2, 1};
    const uint8_t usb[] = {1, 1, 2, 1};
    const uint8_t i2c[] = {1, 1};
    fake_systemcore_diag_set_channels(0, true, 1, 6, io);
    fake_systemcore_diag_set_channels(1, true, 1, 4, usb);
    fake_systemcore_diag_set_channels(2, true, CHANNEL_FAULT_NOT_REPORTED, 2, i2c);
    alerts_table_reset();
    for (uint64_t index = 1; index <= 2; ++index) {
      const char *path = index == 1 ? "Alerts/1/battery" : "Alerts/2/pigeon";
      uint8_t active[8] = {0, 0, 0, 0, 0, 0, 0, 1};
      alerts_table_apply(ALERTS_MSG_PATH, index, reinterpret_cast<const uint8_t *>(path),
                         std::strlen(path));
      alerts_table_apply(ALERTS_MSG_ACTIVE, index, active, sizeof(active));
    }
  }

  // Go "connected" (like a real NT4 session) and ask for the page. The poll
  // that sees the connection switches to the default page first, the next one
  // to the requested page.
  fake_nt4_set_status("Connected");
  fake_nt4_set_active_page(page_key);
  page_manager_poll();
  page_manager_poll();
  if (std::strcmp(page_manager_active_page_key(), page_key) != 0) {
    std::fprintf(stderr, "[golden_render] page '%s' did not activate (active: '%s')\n", page_key,
                 page_manager_active_page_key());
    return 1;
  }

  // Let the widgets take their first poll, then (for the settled picture) let
  // the page indicator's hold and fade finish; the indicator variant renders
  // after only a brief step, while the pill is fully shown.
  advance(100);
  if (size_scene || portrait_scene) {
    fake_advance_time_ms(1000);
    advance(100);
  }
  if (!want_indicator) {
    advance(10000);
  }
  if (selectable_scene) {
    selectable_act(variant);
  }
  if (button_scene) {
    button_group_act(variant);
  }
  lv_timer_handler();
  lv_refr_now(display);

  if (!preview::write_rgb565_bmp(out_path, g_framebuffer.data(), width, height)) {
    std::fprintf(stderr, "[golden_render] failed to write %s\n", out_path);
    return 1;
  }
  std::printf("[golden_render] wrote %s (%dx%d)\n", out_path, static_cast<int>(width),
              static_cast<int>(height));
  return 0;
}
