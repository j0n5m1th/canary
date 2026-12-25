// Scripted drive-regression test: replays a robot drive (tests/data/
// drive_scenario.txt) through the board's REAL NT4 receive path and the REAL
// pages and widgets, and asserts what the dashboard would show at checkpoints.
//
// Real: nt4_announce_apply_text_len(), nt4_binary_frame_apply() (msgpack decode,
// struct payloads, string[] filtering, clock-sync pong), the topic table with its
// generation counters, cached refs and unannounce eviction, the refcounted
// subscription set, nt4_clock_sync, page_manager + page_registry, NT4Pose2d,
// NT4ChassisVelocities, NT4SwerveChassis, NT4Field, NT4BooleanBox,
// NT4ControlWordBoolBox (poll-rate limiters and generation gating included), and
// the screen policy's ControlWord feed (display_power_feed.cpp), all on a REAL
// LVGL display. Fake: only the lwIP transport (tests/fakes/fake_nt4_real_table.cpp)
// and the clock, which is hand-driven (tests/fakes/drive_clock/pico/time.h), so a
// run is deterministic and takes no wall-clock time.
//
// The cases below run IN ORDER and share one replay: each runs the timeline up to
// its checkpoint and then asserts. (The page manager and widgets keep file-scope
// state, so a single replay per process is also what the firmware does.)
//
// Two places reach into widget internals instead of the screen:
//  - the swerve diagram draws pixels, so the test reads its layout cache (what it
//    is about to paint) by including nt4_swerve_chassis.cpp into this translation
//    unit, the same technique as test_nt4_swerve_chassis_geometry.cpp;
//  - the Field widget's pose and placement are read from its LVField the same way.
// Both are found through the LVGL object tree (the widgets register their draw
// event with `this` as user data), never through page_manager's private state.
//
// Each case is tagged with the docs/internals/behavior.md rows (DRIVE-001..007) it proves.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#define LV_USE_PRIVATE_API 1
#include "lvgl.h"

#include "board/board_info.h"
#include "canary_nt4/nt4_canary_publishers.h"
#include "drive/nt4_server_sim.h"

#include "diagnostics/diagnostics.h"
#include "display_power/display_power_feed.h"
#include "robot_contact/robot_contact.h"
#include "robot_contact/robot_state.h"
#include "img/field26_img.h"
#include "identity/device_identity.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_topics.h"
#include "pages/page_manager.h"
#include "pages/page_registry.h"
#include "widgets/lv_field_format.h"
#include "widgets/lv_theme_canary.h"

#include "fake_nt4_real_table.h"

// Reach the swerve diagram's and the field map's private state (see above). The
// STL and LVGL headers are all in already, so this only affects these classes.
#define private public
#include "widgets/lv_field.h"
#include "nt4_widgets/nt4_swerve_chassis.cpp"
#undef private

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kScreenWidth = canary_board_info().default_width;
constexpr int32_t kScreenHeight = canary_board_info().default_height;
constexpr double kPiD = 3.14159265358979323846;

// ---- the board: LVGL display, page manager, feed ---------------------------------------

std::vector<uint16_t> g_framebuffer;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}
uint32_t tick_cb() {
  return static_cast<uint32_t>(g_drive_clock_us / 1000);
}

robot_contact::RobotState g_robot_state;

}  // namespace

// The real ones are in board_amoled164.cpp; the feed only needs these calls, and the replay only
// asserts on what the dashboard shows.
void canary_board_set_robot_state(const robot_contact::RobotState &state) {
  g_robot_state = state;
}

void canary_board_note_activity() {}

void canary_board_set_display_held_on(bool) {}

namespace {

// ---- the replay ------------------------------------------------------------------------------

std::unique_ptr<drive::Server> g_server;
uint32_t g_next_ms = 0;                 // the next scenario millisecond to simulate
std::string g_reached;                  // the last checkpoint the timeline passed
std::function<void(uint32_t)> g_on_ms;  // per-millisecond observer (after the polls)

uint32_t scenario_now_ms() {
  return g_next_ms == 0 ? 0 : g_next_ms - 1;
}

void on_host_verb(const drive::Event &e) {
  if (e.verb == "connect") {
    drive_fake_set_connected(true);
    nt4_clock_sync_reset();  // a fresh connection starts a fresh clock measurement
    robot_contact_init();
  } else if (e.verb == "page") {
    nt4_set_active_page(e.args[0].c_str());
  } else if (e.verb == "checkpoint") {
    g_reached = e.args[0];
  }
}

void setup_replay() {
  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_display_t *display = lv_display_create(kScreenWidth, kScreenHeight);
  g_framebuffer.assign(static_cast<size_t>(kScreenWidth) * kScreenHeight, 0);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  nt4_topics_reset();
  nt4_topics_set_clock([]() -> uint32_t { return static_cast<uint32_t>(g_drive_clock_us / 1000); });
  g_drive_clock_us = static_cast<uint64_t>(drive::kBootMs) * 1000;
  drive_fake_set_connected(false);

  std::vector<drive::Event> events;
  std::string error;
  const bool loaded = drive::load_script(DRIVE_SCENARIO_PATH, &events, &error);
  TEST_ASSERT_TRUE_MESSAGE(loaded, error.c_str());
  g_server.reset(new drive::Server(events));
  g_server->host_verb = on_host_verb;

  // Boot, as src/boot_sequence.cpp does: the diagnostics page comes up before NT4 connects.
  page_manager_init(lv_screen_active(), kBuiltinPages, kBuiltinPageCount);
}

// Simulates scenario milliseconds one by one -- server, then the board's main loop
// body (page_manager_poll, the feed, LVGL) -- until the timeline passes the
// checkpoint `name`.
void run_to(const char *name) {
  g_reached.clear();
  while (g_reached != name) {
    TEST_ASSERT_TRUE_MESSAGE(g_next_ms < 60000, "checkpoint never reached");
    const uint32_t t = g_next_ms++;
    g_drive_clock_us = (static_cast<uint64_t>(drive::kBootMs) + t) * 1000;
    g_server->step(t);
    page_manager_poll();
    robot_contact_poll();
    display_power_feed_poll();
    lv_timer_handler();
    if (g_on_ms) {
      g_on_ms(t);
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(g_server->errors.empty(),
                           g_server->errors.empty() ? "" : g_server->errors[0].c_str());
}

// ---- reading the screen ---------------------------------------------------------------------

void collect(lv_obj_t *obj, const std::function<void(lv_obj_t *)> &visit) {
  visit(obj);
  const uint32_t count = lv_obj_get_child_count(obj);
  for (uint32_t i = 0; i < count; ++i) {
    collect(lv_obj_get_child(obj, static_cast<int32_t>(i)), visit);
  }
}

// The text of the one label on screen satisfying pred ("" if none).
std::string label_text(const std::function<bool(const std::string &)> &pred) {
  std::string found;
  collect(lv_screen_active(), [&](lv_obj_t *o) {
    if (found.empty() && lv_obj_check_type(o, &lv_label_class)) {
      const std::string text = lv_label_get_text(o);
      if (pred(text)) {
        found = text;
      }
    }
  });
  return found;
}

std::string pose_card_text() {
  return label_text([](const std::string &t) {
    return t.rfind("x:", 0) == 0 && t.find("m/s") == std::string::npos;
  });
}
std::string speeds_card_text() {
  return label_text([](const std::string &t) {
    return t.rfind("x:", 0) == 0 && t.find("m/s") != std::string::npos;
  });
}

// The color of the LED in the boolean row whose key label reads `key`.
bool led_color_of(const char *key, lv_color_t *out) {
  lv_obj_t *row = nullptr;
  collect(lv_screen_active(), [&](lv_obj_t *o) {
    if (row == nullptr && lv_obj_check_type(o, &lv_label_class) &&
        key == std::string(lv_label_get_text(o))) {
      row = lv_obj_get_parent(o);
    }
  });
  if (row == nullptr) {
    return false;
  }
  bool found = false;
  collect(row, [&](lv_obj_t *o) {
    if (!found && lv_obj_check_type(o, &lv_led_class)) {
      *out = reinterpret_cast<lv_led_t *>(o)->color;
      found = true;
    }
  });
  return found;
}

void expect_led(const char *key, bool on) {
  lv_color_t color;
  char message[96];
  std::snprintf(message, sizeof(message), "no LED row '%s' on screen", key);
  TEST_ASSERT_TRUE_MESSAGE(led_color_of(key, &color), message);
  const lv_color_t want = on ? lv_theme_canary::success() : lv_theme_canary::danger();
  std::snprintf(message, sizeof(message), "'%s' LED should be %s", key,
                on ? "on (success green)" : "off (danger)");
  TEST_ASSERT_TRUE_MESSAGE(lv_color_eq(color, want), message);
}

NT4SwerveChassis *find_swerve() {
  NT4SwerveChassis *found = nullptr;
  collect(lv_screen_active(), [&](lv_obj_t *o) {
    const uint32_t n = lv_obj_get_event_count(o);
    for (uint32_t i = 0; i < n && found == nullptr; ++i) {
      lv_event_dsc_t *dsc = lv_obj_get_event_dsc(o, i);
      if (lv_event_dsc_get_cb(dsc) == &NT4SwerveChassis::draw_event_cb) {
        found = static_cast<NT4SwerveChassis *>(lv_event_dsc_get_user_data(dsc));
      }
    }
  });
  return found;
}

// Only call on the Field page, where no other widget registers an event with itself as
// its object's first member: the LVField is the object some event's user data points back at.
LVField *find_field() {
  LVField *found = nullptr;
  collect(lv_screen_active(), [&](lv_obj_t *o) {
    const uint32_t n = lv_obj_get_event_count(o);
    for (uint32_t i = 0; i < n && found == nullptr; ++i) {
      void *ud = lv_event_dsc_get_user_data(lv_obj_get_event_dsc(o, i));
      if (reinterpret_cast<uintptr_t>(ud) > 0x10000 && static_cast<LVField *>(ud)->root_ == o) {
        found = static_cast<LVField *>(ud);
      }
    }
  });
  return found;
}

// ---- reading the table ----------------------------------------------------------------------

bool read_pose(double *x, double *y, double *h) {
  uint8_t raw[24];
  size_t len = 0;
  if (!nt4_topics_get_raw(drive::kPoseTopic, raw, sizeof(raw), &len) || len != sizeof(raw)) {
    return false;
  }
  std::memcpy(x, raw, 8);
  std::memcpy(y, raw + 8, 8);
  std::memcpy(h, raw + 16, 8);
  return true;
}

uint64_t read_control_word() {
  uint8_t raw[8] = {};
  size_t len = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_raw(drive::kControlWordTopic, raw, sizeof(raw), &len));
  TEST_ASSERT_EQUAL_UINT32(8, static_cast<uint32_t>(len));
  uint64_t word;
  std::memcpy(&word, raw, sizeof(word));
  return word;
}

uint64_t source_ts(const char *topic) {
  uint64_t ts = 0;
  TEST_ASSERT_TRUE(nt4_topics_get_source_timestamp_us(topic, &ts));
  return ts;
}

std::string pose_text(double x, double y, double h_rad) {
  char text[64];
  std::snprintf(text, sizeof(text), "x:%.2f\ny:%.2f\nrot:%.0f\xC2\xB0", x, y, h_rad * 180.0 / kPiD);
  return text;
}

// The truth samples sent in [t - window_ms, t].
std::vector<const drive::Sample *> recent(uint32_t t, uint32_t window_ms) {
  std::vector<const drive::Sample *> out;
  for (const drive::Sample &s : g_server->history()) {
    if (s.t_ms <= t && s.t_ms + window_ms >= t) {
      out.push_back(&s);
    }
  }
  return out;
}

void expect_no_unexpected_frame_damage(uint32_t parser_errors, uint32_t unknown_ids) {
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(parser_errors, g_server->stats.parser_errors, "parser errors");
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(unknown_ids, g_server->stats.unknown_topic_ids,
                                   "unknown topic ids");
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, nt4_topics_dropped_announces(),
                                   "announces dropped (table full)");
}

// What the swerve diagram would paint right now, compared with one truth sample:
// the chassis turned by the robot's heading, each wheel arrow along its steer angle
// (plus the heading) and as long as its speed says.
bool layout_matches(const NT4SwerveChassis &sw, const drive::Sample &s) {
  const DiagramLayout &l = sw.cache_->layout;
  if (!l.valid || std::fabs(l.chassis_rotation_rad - s.heading) > 1e-9) {
    return false;
  }
  for (int i = 0; i < 4; ++i) {
    const double speed = std::fabs(s.speed[i]);
    const double want_len = l.circle_radius + std::min(speed, 5.0) / 5.0 * l.circle_radius;
    if (!l.wheels[i].has_arrow ||
        std::fabs(l.wheels[i].angle_rad - (s.angle[i] + s.heading)) > 1e-9 ||
        std::fabs(l.wheels[i].arrow_length - want_len) > 1e-4) {
      return false;
    }
  }
  return true;
}

// Observations made while the drive is under way (one per simulated millisecond).
struct DriveWatch {
  bool on = false;
  std::vector<std::pair<uint32_t, std::string>> pose_changes;  // (ms, new Pose card text)
  std::vector<uint32_t> swerve_redraws;                        // ms of each diagram repaint
  NT4SwerveChassis *swerve = nullptr;
  uint32_t last_redraw = 0;
  bool seen_redraw = false;
  std::string last_text;
} g_watch;

void watch_ms(uint32_t t) {
  if (!g_watch.on) {
    return;
  }
  const std::string text = pose_card_text();
  if (!text.empty() && text != g_watch.last_text) {
    g_watch.pose_changes.emplace_back(t, text);
    g_watch.last_text = text;
  }
  if (g_watch.swerve == nullptr) {
    g_watch.swerve = find_swerve();
  }
  if (g_watch.swerve != nullptr && g_watch.swerve->has_drawn_once_ &&
      (!g_watch.seen_redraw || g_watch.swerve->last_redraw_ms_ != g_watch.last_redraw)) {
    g_watch.seen_redraw = true;
    g_watch.last_redraw = g_watch.swerve->last_redraw_ms_;
    g_watch.swerve_redraws.push_back(t);
  }
}

uint64_t g_last_pose_source_ts = 0;
void expect_pose_timestamp_monotonic() {
  const uint64_t ts = source_ts(drive::kPoseTopic);
  TEST_ASSERT_TRUE_MESSAGE(ts >= g_last_pose_source_ts,
                           "a topic's source timestamp went backwards");
  g_last_pose_source_ts = ts;
}

}  // namespace

void setUp() {}
void tearDown() {}

// ============================================================================================
// The cases, in timeline order.
// ============================================================================================

// BEHAVIOR: DRIVE-001, DRIVE-002, PAGE-040
static void test_a_disabled_robot_at_rest_shows_on_the_fms_page(void) {
  setup_replay();
  g_on_ms = watch_ms;
  run_to("disabled_idle");

  // Everything the server announced arrived, with its type, and nothing was damaged.
  TEST_ASSERT_EQUAL_UINT32(6, g_server->announcements);
  TEST_ASSERT_EQUAL_size_t(6, nt4_topics_count());
  char type[40];
  TEST_ASSERT_TRUE(nt4_topics_get_announced_type(drive::kModulesTopic, type, sizeof(type)));
  TEST_ASSERT_EQUAL_STRING("struct:SwerveModuleVelocity[]", type);
  expect_no_unexpected_frame_damage(0, 0);

  // The values decoded: a Pose2d at rest on the start pose, the alliance, the string[]
  // (only its mjpg: entry is kept), the driver station attached and nothing else.
  double x, y, h;
  TEST_ASSERT_TRUE(read_pose(&x, &y, &h));
  TEST_ASSERT_EQUAL_DOUBLE(2.0, x);
  TEST_ASSERT_EQUAL_DOUBLE(3.0, y);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, h);
  bool red = false;
  TEST_ASSERT_TRUE(nt4_topics_get_bool("/DriverStation/IsRedAlliance", &red));
  TEST_ASSERT_TRUE(red);
  size_t count = 0;
  char url[96];
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_count("/CameraPublisher/Limelight/streams", &count));
  TEST_ASSERT_EQUAL_size_t(1, count);
  TEST_ASSERT_TRUE(nt4_topics_get_string_array_element("/CameraPublisher/Limelight/streams", 0, url,
                                                       sizeof(url)));
  TEST_ASSERT_EQUAL_STRING("mjpg:http://10.0.0.2:5800/stream.mjpg", url);
  TEST_ASSERT_EQUAL_UINT64(1ull << 61, read_control_word());

  // The NT4.1 clock sync took: the board's timestamp for a value it would publish now is
  // the SERVER's time (not its own small boot-relative clock), so it is at least as new as
  // anything the server has stamped -- "largest timestamp wins" cannot discard it.
  const uint64_t board_ts = drive::Server::board_publish_timestamp_us();
  TEST_ASSERT_EQUAL_UINT64(g_drive_clock_us + drive::kServerOffsetUs, board_ts);
  TEST_ASSERT_TRUE(board_ts >= source_ts(drive::kPoseTopic));
  TEST_ASSERT_TRUE(g_drive_clock_us < source_ts(drive::kPoseTopic));
  expect_pose_timestamp_monotonic();

  // The Pre-Match page (the default once connected) shows the driver station attached and
  // no FMS: DS Link on, FMS Link off. (No robot-code topic was announced, so Code Running has
  // no value and shows pending.)
  TEST_ASSERT_EQUAL_STRING("Pre-Match", page_manager_active_page_key());
  expect_led("DS Link", true);
  expect_led("FMS Link", false);

  // The FMS page shows exactly that too, and is the one the rest of this timeline watches.
  nt4_set_active_page("FMS");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  expect_led("IsRedAlliance", true);
  expect_led("IsEnabled", false);
  expect_led("IsEStopped", false);
  expect_led("IsFMSAttached", false);
  expect_led("IsDSAttached", true);

  // The screen policy's feed read the same word: a known, disabled robot, no FMS.
  TEST_ASSERT_TRUE(g_robot_state.known);
  TEST_ASSERT_FALSE(g_robot_state.enabled);
  TEST_ASSERT_FALSE(g_robot_state.fms_attached);

  // Subscriptions: the common ActivePage and ExcludedPages, this board's own prefix, this page's alliance, and the ControlWord (the FMS boxes and the
  // screen policy's feed share that one).
  TEST_ASSERT_EQUAL_size_t(5, drive_fake_subscription_count());
  TEST_ASSERT_TRUE(drive_fake_is_subscribed(NT4_ACTIVE_PAGE_TOPIC));
  TEST_ASSERT_TRUE(drive_fake_is_subscribed(NT4_EXCLUDED_PAGES_TOPIC));
  TEST_ASSERT_TRUE(drive_fake_is_subscribed(device_topic(DEVICE_TOPIC_PREFIX)));
  TEST_ASSERT_TRUE(drive_fake_is_subscribed("/DriverStation/IsRedAlliance"));
  TEST_ASSERT_TRUE(drive_fake_is_subscribed(drive::kControlWordTopic));
}

// BEHAVIOR: DRIVE-002
static void test_enabling_teleop_lights_enabled_and_reaches_the_screen_policy(void) {
  run_to("enabled_teleop");
  TEST_ASSERT_EQUAL_UINT64((1ull << 61) | (1ull << 58) | (2ull << 56), read_control_word());
  expect_led("IsEnabled", true);
  expect_led("IsEStopped", false);
  expect_led("IsDSAttached", true);
  TEST_ASSERT_TRUE(g_robot_state.known);
  TEST_ASSERT_TRUE(g_robot_state.enabled);
  expect_no_unexpected_frame_damage(0, 0);
}

// BEHAVIOR: DRIVE-003
static void test_the_swerve_page_at_rest_shows_the_start_pose_and_idle_wheels(void) {
  g_watch.on = true;  // the whole drive is observed from here
  run_to("swerve_at_rest");
  TEST_ASSERT_EQUAL_STRING("Swerve", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_STRING(pose_text(2.0, 3.0, 0.0).c_str(), pose_card_text().c_str());
  TEST_ASSERT_EQUAL_STRING("x:2.00\ny:3.00\nrot:0\xC2\xB0", pose_card_text().c_str());
  TEST_ASSERT_EQUAL_STRING("x:0.0m/s\ny:0.0m/s\nrot:0\xC2\xB0/s", speeds_card_text().c_str());

  NT4SwerveChassis *sw = find_swerve();
  TEST_ASSERT_NOT_NULL(sw);
  TEST_ASSERT_TRUE(sw->has_value_ && sw->has_pose_);
  TEST_ASSERT_NOT_NULL(sw->cache_.get());
  TEST_ASSERT_TRUE(layout_matches(*sw, g_server->history().back()));

  // The page's subscriptions: Pose, Speeds, ModuleStates, plus the ControlWord, the permanent page topics, and
  // the other two libraries' module states while the library search settles (CTRE is found by
  // the next checkpoint, which releases them).
  TEST_ASSERT_EQUAL_size_t(9, drive_fake_subscription_count());
  for (const char *topic :
       {drive::kPoseTopic, drive::kSpeedsTopic, drive::kModulesTopic, drive::kControlWordTopic}) {
    TEST_ASSERT_TRUE(drive_fake_is_subscribed(topic));
  }
  TEST_ASSERT_FALSE(
      drive_fake_is_subscribed("/DriverStation/IsRedAlliance"));  // FMS's row left with its page
}

// BEHAVIOR: DRIVE-003
static void test_mid_drive_the_cards_trail_the_robot_by_at_most_the_poll_limit(void) {
  run_to("mid_line");  // 800 ms into the straight line
  const uint32_t t = scenario_now_ms();

  // The Pose card holds one of the last ~200 ms of poses (it repaints at most every 200 ms),
  // on the line y=3 facing +x; the Speeds card says 2 m/s straight ahead.
  const std::string text = pose_card_text();
  double x = 0, y = 0;
  int deg = 99;
  TEST_ASSERT_EQUAL_INT(3, std::sscanf(text.c_str(), "x:%lf\ny:%lf\nrot:%d", &x, &y, &deg));
  const auto window = recent(t, 260);
  TEST_ASSERT_TRUE(window.size() >= 10);
  TEST_ASSERT_TRUE_MESSAGE(x >= window.front()->x - 0.006 && x <= window.back()->x + 0.006,
                           "Pose card x is not from the last 260 ms of the drive");
  TEST_ASSERT_TRUE(x > 2.5);  // and it has really left the start
  TEST_ASSERT_EQUAL_DOUBLE(3.0, y);
  TEST_ASSERT_EQUAL_INT(0, deg);
  TEST_ASSERT_EQUAL_STRING("x:2.0m/s\ny:0.0m/s\nrot:0\xC2\xB0/s", speeds_card_text().c_str());

  // The diagram's wheel arrows: each 1.4 radii long (2 m/s of a 5 m/s scale), pointing along
  // the steer angle, 0 -- and the robot's own heading.
  NT4SwerveChassis *sw = find_swerve();
  TEST_ASSERT_NOT_NULL(sw);
  bool matched = false;
  for (const drive::Sample *s : recent(t, 120)) {
    matched = matched || layout_matches(*sw, *s);
  }
  TEST_ASSERT_TRUE_MESSAGE(matched,
                           "swerve diagram does not match any module state of the last 120 ms");
  TEST_ASSERT_EQUAL_DOUBLE(0.0, sw->cache_->layout.chassis_rotation_rad);
  TEST_ASSERT_FLOAT_WITHIN(1e-3, sw->cache_->layout.circle_radius * 1.4f,
                           sw->cache_->layout.wheels[0].arrow_length);
}

// BEHAVIOR: DRIVE-004, DRIVE-005
static void test_a_stream_is_coalesced_and_damaged_frames_do_not_stop_it(void) {
  run_to("after_line");

  // The line (2000..4000 ms, 100 pose updates): the Pose card repainted at most every
  // 200 ms -- about 10 times, never faster, x only ever growing -- and the diagram at the
  // 30 Hz cap (33 ms), not at the 50 Hz the robot publishes.
  std::vector<std::pair<uint32_t, std::string>> changes;
  for (const auto &c : g_watch.pose_changes) {
    if (c.first >= 2000 && c.first < 4000) {
      changes.push_back(c);
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(changes.size() >= 9 && changes.size() <= 11,
                           "Pose card should repaint about every 200 ms");
  double last_x = -1.0;
  for (size_t i = 0; i < changes.size(); ++i) {
    if (i > 0) {
      TEST_ASSERT_TRUE_MESSAGE(changes[i].first - changes[i - 1].first >= 200,
                               "Pose card repainted faster than its 200 ms limit");
    }
    double x = 0;
    TEST_ASSERT_EQUAL_INT(1, std::sscanf(changes[i].second.c_str(), "x:%lf", &x));
    TEST_ASSERT_TRUE_MESSAGE(x >= last_x, "Pose card x went backwards during a forward drive");
    last_x = x;
  }

  std::vector<uint32_t> redraws;
  for (uint32_t ms : g_watch.swerve_redraws) {
    if (ms >= 2000 && ms < 4000) {
      redraws.push_back(ms);
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(redraws.size() >= 55 && redraws.size() <= 61,
                           "swerve diagram should repaint at ~30 Hz (33 ms)");
  for (size_t i = 1; i < redraws.size(); ++i) {
    TEST_ASSERT_TRUE_MESSAGE(redraws[i] - redraws[i - 1] >= 33,
                             "swerve diagram repainted faster than its 33 ms limit");
  }

  // Stopped at (6, 3).
  TEST_ASSERT_EQUAL_STRING("x:6.00\ny:3.00\nrot:0\xC2\xB0", pose_card_text().c_str());
  TEST_ASSERT_EQUAL_STRING("x:0.0m/s\ny:0.0m/s\nrot:0\xC2\xB0/s", speeds_card_text().c_str());
  expect_pose_timestamp_monotonic();
  g_watch.on = false;  // the diagram this watch holds is deleted with its page later

  // The four damaged/unrecognized frames of the hiccup, each handled by the real parser:
  // a bad marker, a payload cut short, a value for an id nobody announced (the valid
  // Pose after it is still applied), and a record of a type that cannot be decoded
  // (stepped over whole, counted as unsupported; the valid Pose after it still applies).
  const auto &injects = g_server->injects;
  TEST_ASSERT_EQUAL_size_t(4, injects.size());
  for (const auto &r : injects) {
    const uint32_t errors = r.after.parser_errors - r.before.parser_errors;
    const uint32_t unknown = r.after.unknown_topic_ids - r.before.unknown_topic_ids;
    const uint32_t applied = r.after.values_applied - r.before.values_applied;
    const uint32_t unsupported = r.after.unsupported_values - r.before.unsupported_values;
    if (r.kind == "unknown_then_pose") {
      TEST_ASSERT_TRUE(r.parsed_fully);
      TEST_ASSERT_EQUAL_UINT32(0, errors);
      TEST_ASSERT_EQUAL_UINT32(1, unknown);
      TEST_ASSERT_EQUAL_UINT32(1, applied);
    } else if (r.kind == "unsupported_then_pose") {
      TEST_ASSERT_TRUE(r.parsed_fully);
      TEST_ASSERT_EQUAL_UINT32(0, errors);
      TEST_ASSERT_EQUAL_UINT32(1, unsupported);
      TEST_ASSERT_EQUAL_UINT32(1, applied);
    } else {
      TEST_ASSERT_FALSE_MESSAGE(r.parsed_fully, r.kind.c_str());
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, errors, r.kind.c_str());
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, applied, r.kind.c_str());
    }
  }
  expect_no_unexpected_frame_damage(2, 1);

  // Nothing partial or misread was stored: the pose is still exactly (6, 3, 0) -- and the
  // stream after the hiccup went on being applied (values were stored again after the last
  // injected frame).
  double x, y, h;
  TEST_ASSERT_TRUE(read_pose(&x, &y, &h));
  TEST_ASSERT_EQUAL_DOUBLE(6.0, x);
  TEST_ASSERT_EQUAL_DOUBLE(3.0, y);
  TEST_ASSERT_TRUE(g_server->stats.values_applied > injects.back().after.values_applied + 20);
}

// BEHAVIOR: DRIVE-003, DRIVE-005
static void test_an_arc_turns_the_diagram_and_reordered_records_do_not_matter(void) {
  run_to("mid_arc");  // the records of each tick have arrived modules, speeds, pose since 5000 ms
  const uint32_t t = scenario_now_ms();

  // The Speeds card: 2 m/s ahead, turning 45 deg/s to the left.
  TEST_ASSERT_EQUAL_STRING("x:2.0m/s\ny:0.0m/s\nrot:45\xC2\xB0/s", speeds_card_text().c_str());

  // The Pose card is one of the last ~200 ms of the arc, to the formatting's last digit.
  const std::string text = pose_card_text();
  bool from_the_arc = false;
  for (const drive::Sample *s : recent(t, 260)) {
    from_the_arc = from_the_arc || text == pose_text(s->x, s->y, s->heading);
  }
  TEST_ASSERT_TRUE_MESSAGE(from_the_arc, text.c_str());

  // The diagram is turned by the heading of the tick whose modules it shows, and every wheel
  // arrow is that module's own speed and steer angle (they differ: the arc is not a line).
  NT4SwerveChassis *sw = find_swerve();
  TEST_ASSERT_NOT_NULL(sw);
  const drive::Sample *match = nullptr;
  for (const drive::Sample *s : recent(t, 120)) {
    if (layout_matches(*sw, *s)) {
      match = s;
    }
  }
  TEST_ASSERT_NOT_NULL_MESSAGE(match, "swerve diagram matches no module state of the last 120 ms");
  TEST_ASSERT_TRUE(match->heading > 0.7 && match->heading < 1.0);  // 1.1 s into the arc: ~49 deg
  TEST_ASSERT_TRUE(std::fabs(match->angle[0] - match->angle[3]) >
                   0.1);  // wheels do not all point alike
  TEST_ASSERT_TRUE(std::fabs(match->speed[0] - match->speed[3]) > 0.1);
  // The widget's raw copies are that same tick's pose and modules, not a mix of two ticks.
  bool same_tick = false;
  for (const drive::Sample *s : recent(t, 120)) {
    same_tick = same_tick || (std::memcmp(sw->raw_, s->modules, sizeof(s->modules)) == 0 &&
                              std::memcmp(sw->pose_raw_, s->pose, sizeof(s->pose)) == 0);
  }
  TEST_ASSERT_TRUE(same_tick);
  expect_pose_timestamp_monotonic();
}

// BEHAVIOR: DRIVE-003
static void test_at_the_end_of_the_arc_the_pose_and_diagram_say_ninety_degrees(void) {
  run_to("arc_end");
  TEST_ASSERT_EQUAL_STRING("x:8.55\ny:5.55\nrot:90\xC2\xB0", pose_card_text().c_str());
  TEST_ASSERT_EQUAL_STRING("x:0.0m/s\ny:0.0m/s\nrot:0\xC2\xB0/s", speeds_card_text().c_str());
  NT4SwerveChassis *sw = find_swerve();
  TEST_ASSERT_NOT_NULL(sw);
  TEST_ASSERT_TRUE(layout_matches(*sw, g_server->history().back()));
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, kPiD / 2.0, sw->cache_->layout.chassis_rotation_rad);
  TEST_ASSERT_FLOAT_WITHIN(1e-3, sw->cache_->layout.circle_radius,
                           sw->cache_->layout.wheels[1].arrow_length);
  expect_no_unexpected_frame_damage(2, 1);
}

// BEHAVIOR: DRIVE-006
static void test_an_unannounced_pose_reads_as_no_value_and_a_late_frame_is_dropped(void) {
  run_to("pose_evicted");

  // The table: no Pose any more -- by name, by cached ref, by generation -- the other
  // topics intact, one fewer topic (6 announced + the board's own ActivePage mirror, minus
  // Pose), subscriptions (by name) untouched.
  TEST_ASSERT_EQUAL_size_t(6, nt4_topics_count());
  TEST_ASSERT_FALSE(nt4_topics_has_value(drive::kPoseTopic));
  double x, y, h;
  TEST_ASSERT_FALSE(read_pose(&x, &y, &h));
  nt4_topic_ref_t ref = {};
  TEST_ASSERT_EQUAL_UINT32(0, nt4_topics_generation_ref(&ref, drive::kPoseTopic));
  TEST_ASSERT_TRUE(nt4_topics_has_value(drive::kModulesTopic));
  TEST_ASSERT_EQUAL_size_t(7, drive_fake_subscription_count());

  // The late frame still in flight for the old id: counted as unknown, not applied, and
  // the IsRedAlliance record after it in the same frame still was.
  const auto &stale = g_server->injects.back();
  TEST_ASSERT_EQUAL_STRING("stale_id_pose", stale.kind.c_str());
  TEST_ASSERT_TRUE(stale.parsed_fully);
  TEST_ASSERT_EQUAL_UINT32(1, stale.after.unknown_topic_ids - stale.before.unknown_topic_ids);
  TEST_ASSERT_EQUAL_UINT32(1, stale.after.values_applied - stale.before.values_applied);
  expect_no_unexpected_frame_damage(2, 2);

  // The widgets keep showing the last pose they were given (this is how they behave
  // today, not a promise: a widget that blanked would change this expectation) and are
  // still alive for the new publisher.
  TEST_ASSERT_EQUAL_STRING("x:8.55\ny:5.55\nrot:90\xC2\xB0", pose_card_text().c_str());
  NT4SwerveChassis *sw = find_swerve();
  TEST_ASSERT_NOT_NULL(sw);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, kPiD / 2.0, sw->cache_->layout.chassis_rotation_rad);
}

// BEHAVIOR: DRIVE-006
static void test_a_reannounced_pose_under_a_new_id_reaches_the_widgets_again(void) {
  run_to("pose_reannounced");
  TEST_ASSERT_EQUAL_size_t(7, nt4_topics_count());
  double x, y, h;
  TEST_ASSERT_TRUE(read_pose(&x, &y, &h));
  TEST_ASSERT_EQUAL_DOUBLE(1.0, x);
  TEST_ASSERT_EQUAL_DOUBLE(1.0, y);
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, -kPiD / 2.0, h);
  TEST_ASSERT_EQUAL_STRING("x:1.00\ny:1.00\nrot:-90\xC2\xB0", pose_card_text().c_str());
  NT4SwerveChassis *sw = find_swerve();
  TEST_ASSERT_NOT_NULL(sw);
  TEST_ASSERT_TRUE(layout_matches(*sw, g_server->history().back()));
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, -kPiD / 2.0, sw->cache_->layout.chassis_rotation_rad);
  expect_pose_timestamp_monotonic();
  expect_no_unexpected_frame_damage(2, 2);
}

// BEHAVIOR: DRIVE-007
static void test_the_field_page_places_the_robot_where_the_pose_says(void) {
  run_to("field_page");
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_active_page_key());
  // Leaving Swerve gave its subscriptions back; the Field page took its own.
  TEST_ASSERT_EQUAL_size_t(6, drive_fake_subscription_count());
  TEST_ASSERT_TRUE(drive_fake_is_subscribed(drive::kPoseTopic));
  TEST_ASSERT_TRUE(drive_fake_is_subscribed("/DriverStation/IsRedAlliance"));
  TEST_ASSERT_FALSE(drive_fake_is_subscribed(drive::kModulesTopic));

  LVField *field = find_field();
  TEST_ASSERT_NOT_NULL(field);
  TEST_ASSERT_TRUE(field->has_pose_);
  TEST_ASSERT_TRUE(field->has_alliance_);
  TEST_ASSERT_TRUE_MESSAGE(field->is_red_, "IsRedAlliance=true must reach the outline as red");
  TEST_ASSERT_EQUAL_DOUBLE(1.0, field->x_m_);
  TEST_ASSERT_EQUAL_DOUBLE(1.0, field->y_m_);
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, -kPiD / 2.0, field->rotation_rad_);
  TEST_ASSERT_TRUE(field->turn_ == lv_field::MapTurn::kNone);  // the landscape hold

  // Placement on the 456x280 landscape page (the map is drawn unscaled): 1 m right and
  // 1 m up from the blue corner, inside the playing field, which is inside the image.
  lv_area_t area;
  lv_obj_get_coords(field->image_, &area);
  const double scale = static_cast<double>(lv_area_get_height(&area)) / FIELD26_IMAGE_HEIGHT_PX;
  const auto center = lv_field::field_point_to_px(
      area.x1, area.y1, lv_area_get_height(&area), FIELD26_MARGIN_PX * scale,
      FIELD26_PIXELS_PER_METER * scale, field->x_m_, field->y_m_);
  TEST_ASSERT_FLOAT_WITHIN(
      0.01f,
      static_cast<float>(area.x1 + FIELD26_MARGIN_PX * scale + FIELD26_PIXELS_PER_METER * scale),
      center.dx);
  TEST_ASSERT_TRUE(center.dx > area.x1 && center.dx < area.x2);
  TEST_ASSERT_TRUE(center.dy > area.y1 && center.dy < area.y2);
  TEST_ASSERT_TRUE(center.dy > (area.y1 + area.y2) / 2);  // y=1 m is in the lower (blue-wall) half
}

// BEHAVIOR: DRIVE-002, DRIVE-007
static void test_an_estop_shows_on_the_fms_page_and_the_feed_and_subscriptions_balance(void) {
  run_to("estopped");
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_UINT64((1ull << 61) | (1ull << 59), read_control_word());
  expect_led("IsEnabled", false);
  expect_led("IsEStopped", true);
  expect_led("IsDSAttached", true);
  expect_led("IsFMSAttached", false);
  expect_led("IsRedAlliance", true);
  TEST_ASSERT_TRUE(g_robot_state.known);
  TEST_ASSERT_FALSE(g_robot_state.enabled);
  // After three page changes (FMS -> Swerve -> Field -> FMS) the set is back to FMS's own.
  TEST_ASSERT_EQUAL_size_t(5, drive_fake_subscription_count());
  TEST_ASSERT_EQUAL_INT(0, drive_fake_subscribe_rejected_count());
}

// BEHAVIOR: DRIVE-002
static void test_the_alliance_flip_and_the_end_of_the_estop_reach_the_screen(void) {
  run_to("disabled_again");
  TEST_ASSERT_EQUAL_UINT64(1ull << 61, read_control_word());
  expect_led("IsEStopped", false);
  expect_led("IsEnabled", false);
  expect_led("IsRedAlliance", false);  // flipped to blue at 8700 ms
  TEST_ASSERT_TRUE(g_robot_state.known);
  TEST_ASSERT_FALSE(g_robot_state.enabled);
  expect_no_unexpected_frame_damage(2, 2);

  // The whole drive went through one parser without a stray error, and the board stayed
  // within its table and subscription budgets.
  TEST_ASSERT_TRUE(g_server->binary_frames > 400);
  TEST_ASSERT_EQUAL_size_t(5, drive_fake_subscription_count());
  expect_pose_timestamp_monotonic();
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_disabled_robot_at_rest_shows_on_the_fms_page);
  RUN_TEST(test_enabling_teleop_lights_enabled_and_reaches_the_screen_policy);
  RUN_TEST(test_the_swerve_page_at_rest_shows_the_start_pose_and_idle_wheels);
  RUN_TEST(test_mid_drive_the_cards_trail_the_robot_by_at_most_the_poll_limit);
  RUN_TEST(test_a_stream_is_coalesced_and_damaged_frames_do_not_stop_it);
  RUN_TEST(test_an_arc_turns_the_diagram_and_reordered_records_do_not_matter);
  RUN_TEST(test_at_the_end_of_the_arc_the_pose_and_diagram_say_ninety_degrees);
  RUN_TEST(test_an_unannounced_pose_reads_as_no_value_and_a_late_frame_is_dropped);
  RUN_TEST(test_a_reannounced_pose_under_a_new_id_reaches_the_widgets_again);
  RUN_TEST(test_the_field_page_places_the_robot_where_the_pose_says);
  RUN_TEST(test_an_estop_shows_on_the_fms_page_and_the_feed_and_subscriptions_balance);
  RUN_TEST(test_the_alliance_flip_and_the_end_of_the_estop_reach_the_screen);
  return UNITY_END();
}
