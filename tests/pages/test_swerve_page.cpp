// The built-in Swerve and Field pages on each swerve library (CTRE, YAGSL, AdvantageKit), with the
// REAL page manager, Mounted page, swerve source and widgets on a real LVGL display, fed through the
// real topic table and refcounted subscription set (only the transport is faked).
//
// test_swerve_source covers the detection on its own; this covers what a driver sees: after the
// library's module states arrive, the page is rebuilt on that library's topics, shows its pose and
// speeds, holds no subscription for the other libraries, and the Field page follows the same choice.
//
// BEHAVIOR: PAGE-055 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "lvgl.h"

#include "board/board_info.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_subscriptions.h"
#include "nt4/nt4_topics.h"
#include "pages/mounted_page.h"
#include "pages/page_manager.h"
#include "pages/page_registry.h"
#include "pages/swipe_tiers.h"
#include "swerve/swerve_source.h"

#include "fake_nt4_real_table.h"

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

// One main-loop iteration's page work, in the firmware's order.
void poll_at(uint32_t ms) {
  g_now = ms;
  g_drive_clock_us = static_cast<uint64_t>(ms) * 1000;
  page_manager_poll();
  lv_timer_handler();
}

struct Library {
  const char *name;
  const char *pose;
  const char *speeds;
  const char *states;
  double pose_x;  // distinct per library, so a page reading the wrong topic shows the wrong number
  const char *pose_text;
};

constexpr Library kLibraries[] = {
    {"CTRE", "/DriveState/Pose", "/DriveState/Speeds", "/DriveState/ModuleStates", 11.0, "x:11.00"},
    {"YAGSL", "/Mechanisms/swerve/pose", "/Mechanisms/swerve/chassis/current",
     "/Mechanisms/swerve/states/current", 12.0, "x:12.00"},
    {"AdvantageKit", "/AdvantageKit/RealOutputs/Odometry/Robot",
     "/AdvantageKit/RealOutputs/SwerveChassisSpeeds/Measured",
     "/AdvantageKit/RealOutputs/SwerveStates/Measured", 13.0, "x:13.00"},
};
constexpr size_t kLibraryCount = sizeof(kLibraries) / sizeof(kLibraries[0]);
constexpr const char *kSpeedsText = "x:5.5m/s";  // vx published on every library's speeds topic

uint32_t s_next_id = 1;

uint32_t announce(const char *name, const char *type) {
  const uint32_t id = s_next_id++;
  nt4_topics_announce(id, name, type);
  return id;
}

void publish(uint32_t id, std::initializer_list<double> values) {
  uint8_t bytes[64] = {};
  size_t length = 0;
  for (const double value : values) {
    std::memcpy(bytes + length, &value, sizeof(value));
    length += sizeof(value);
  }
  TEST_ASSERT_TRUE(nt4_topics_set_raw(id, bytes, length));
}

bool contains_text(const lv_obj_t *obj, const char *text) {
  if (obj == nullptr) {
    return false;
  }
  if (lv_obj_check_type(obj, &lv_label_class) &&
      std::strstr(lv_label_get_text(obj), text) != nullptr) {
    return true;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    if (contains_text(lv_obj_get_child(obj, i), text)) {
      return true;
    }
  }
  return false;
}

bool on_screen_shows(const char *text) {
  return contains_text(mounted_page::g_page.container, text);
}

bool subscribed(const char *topic) {
  return nt4_subscriptions_contains(topic);
}

// The robot runs `lib`: its topics are announced, `page` (Swerve or Field) comes up, the module
// states arrive and the page settles on that library. Returns the topic ids of the pose and the speeds.
struct Ids {
  uint32_t pose;
  uint32_t speeds;
};

Ids run_robot_and_show(const Library &lib, const char *page) {
  Ids ids{};
  ids.pose = announce(lib.pose, "struct:Pose2d");
  ids.speeds = announce(lib.speeds, "struct:ChassisVelocities");
  const uint32_t states = announce(lib.states, "struct:SwerveModuleVelocity[]");

  TEST_ASSERT_TRUE(page_manager_show_page(page));
  poll_at(g_now + 10);
  TEST_ASSERT_EQUAL_STRING(page, page_manager_active_page_key());

  publish(states, {2.0, 0.2, 1.8, 0.1, 2.2, 0.3, 2.1, 0.25});
  poll_at(g_now + 30);   // the first fresh value: settling (the search reads every 20 ms)
  poll_at(g_now + 600);  // chosen: the page is rebuilt on this library
  poll_at(g_now + 30);
  TEST_ASSERT_EQUAL_STRING(page, page_manager_active_page_key());
  return ids;
}

Ids run_robot_and_show_swerve(const Library &lib) {
  return run_robot_and_show(lib, "Swerve");
}

}  // namespace

void setUp() {
  swerve_source_connection_lost();  // before the set is cleared: it gives back what it holds
  nt4_topics_reset();
  nt4_subscriptions_reset();
  s_next_id = 1;
  drive_fake_set_connected(false);
  swipe_tiers_set(kSwipeTierCustom, nullptr, 0);
  page_manager_init(g_screen, kBuiltinPages, kBuiltinPageCount);
  g_now = 1000;
  poll_at(g_now);
  drive_fake_set_connected(true);
  poll_at(g_now + 10);  // the connection edge: the default page comes up
}

void tearDown() {
  mounted_page::unmount();
}

static void test_the_swerve_page_shows_each_librarys_pose_and_speeds(void) {
  for (const Library &lib : kLibraries) {
    setUp();
    const Ids ids = run_robot_and_show_swerve(lib);
    publish(ids.pose, {lib.pose_x, 4.0, 0.7});
    publish(ids.speeds, {5.5, -0.4, 0.5});
    poll_at(g_now + 50);
    poll_at(g_now + 50);
    TEST_ASSERT_TRUE_MESSAGE(on_screen_shows(lib.pose_text), lib.name);
    TEST_ASSERT_TRUE_MESSAGE(on_screen_shows(kSpeedsText), lib.name);
    tearDown();
  }
}

static void test_the_swerve_page_holds_only_the_detected_librarys_topics(void) {
  for (const Library &lib : kLibraries) {
    setUp();
    run_robot_and_show_swerve(lib);
    TEST_ASSERT_TRUE_MESSAGE(subscribed(lib.pose), lib.name);
    TEST_ASSERT_TRUE_MESSAGE(subscribed(lib.speeds), lib.name);
    TEST_ASSERT_TRUE_MESSAGE(subscribed(lib.states), lib.name);
    for (const Library &other : kLibraries) {
      if (&other == &lib) {
        continue;
      }
      TEST_ASSERT_FALSE_MESSAGE(subscribed(other.pose), other.name);
      TEST_ASSERT_FALSE_MESSAGE(subscribed(other.speeds), other.name);
      TEST_ASSERT_FALSE_MESSAGE(subscribed(other.states), other.name);  // the search is released
    }
    tearDown();
  }
}

static void test_the_field_page_follows_the_detected_library(void) {
  for (const Library &lib : kLibraries) {
    setUp();
    run_robot_and_show_swerve(lib);
    TEST_ASSERT_TRUE(page_manager_show_page("Field"));
    poll_at(g_now + 10);
    TEST_ASSERT_EQUAL_STRING_MESSAGE("Field", page_manager_active_page_key(), lib.name);
    TEST_ASSERT_TRUE_MESSAGE(subscribed(lib.pose), lib.name);
    for (const Library &other : kLibraries) {
      if (&other != &lib) {
        TEST_ASSERT_FALSE_MESSAGE(subscribed(other.pose), other.name);
      }
    }
    tearDown();
  }
}

// Field opened first: it runs the search itself and rebuilds on the library it finds. What it draws
// from the pose is covered by the field_live golden; this pins which topic it reads.
static void test_the_field_page_detects_the_library_on_its_own(void) {
  for (const Library &lib : kLibraries) {
    setUp();
    run_robot_and_show(lib, "Field");
    TEST_ASSERT_TRUE_MESSAGE(subscribed(lib.pose), lib.name);
    TEST_ASSERT_FALSE_MESSAGE(subscribed(lib.states), lib.name);  // the search is released
    for (const Library &other : kLibraries) {
      if (&other != &lib) {
        TEST_ASSERT_FALSE_MESSAGE(subscribed(other.pose), other.name);
        TEST_ASSERT_FALSE_MESSAGE(subscribed(other.states), other.name);
      }
    }
    tearDown();
  }
}

static void test_the_page_goes_back_to_ctre_after_a_disconnect(void) {
  setUp();
  const Library &yagsl = kLibraries[1];
  run_robot_and_show_swerve(yagsl);
  TEST_ASSERT_TRUE(subscribed(yagsl.pose));

  drive_fake_set_connected(false);
  poll_at(g_now + 10);
  drive_fake_set_connected(true);
  poll_at(g_now + 10);
  TEST_ASSERT_TRUE(page_manager_show_page("Swerve"));
  poll_at(g_now + 10);
  // A new session starts from CTRE until a library's module states arrive.
  TEST_ASSERT_TRUE(subscribed(kLibraries[0].pose));
  TEST_ASSERT_FALSE(subscribed(yagsl.pose));
  tearDown();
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
  RUN_TEST(test_the_swerve_page_shows_each_librarys_pose_and_speeds);
  RUN_TEST(test_the_swerve_page_holds_only_the_detected_librarys_topics);
  RUN_TEST(test_the_field_page_follows_the_detected_library);
  RUN_TEST(test_the_field_page_detects_the_library_on_its_own);
  RUN_TEST(test_the_page_goes_back_to_ctre_after_a_disconnect);
  return UNITY_END();
}
