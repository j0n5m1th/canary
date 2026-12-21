// Host-side integration test: links the REAL page_manager.cpp/
// page_registry.cpp and every NT4-aware widget class they construct
// against a REAL LVGL context (this firmware's own lv_conf.h), then
// activates every built-in page the same way src/boot_sequence.cpp's boot
// sequence and NT4 connection handling do -- see tests/CMakeLists.txt's
// test_page_activation_memory target for the full rationale (this exists
// because nothing else would have caught the AMOLED board's diagnostics-
// page boot hang before it reached real hardware).

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <vector>

#include "lvgl.h"

#include "board/board_info.h"
#include "camera/camera_layout.h"
#include "debug_log.h"
#include "robot_contact/robot_contact.h"
#include "diagnostics/diagnostics.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_subscriptions.h"
#include "auto_selectable/auto_selectable_discovery.h"
#include "pages/page_manager.h"
#include "pages/mounted_page.h"
#include "nt4_widgets/nt4_command_button.h"
#include "nt4_widgets/nt4_field.h"
#include "nt4_widgets/nt4_selectable.h"
#include "nt4_widgets/nt4_swerve_chassis.h"
#include "widgets/page_modal.h"
#include "widgets/lv_click_guard.h"
#include "widgets/selectable_state.h"
#include "pages/page_presentation.h"
#include "img/field26_img.h"
#include "pages/swipe_tiers.h"
#include "pages/page_registry.h"
#include "pages/widget_factory.h"
#include "pages/page_transition.h"
#include "drivers/common/display_pixel_shift.h"
#include "nt4/nt4_clock_sync.h"
#include "pico/time.h"
#include "widgets/command_button_state.h"
#include "widgets/number_slider_state.h"
#include "widgets/lv_page_indicator_format.h"
#include "widgets/lv_theme_canary.h"

#include "fake_networktables_ws.h"
#include "pages/swipe_navigation.h"

extern "C" {
#include "unity.h"
}

// Built twice (tests/pages/tests.cmake): against the shipped board's profile, and with
// CANARY_TEST_COMPACT_PROFILE against tests/fakes/boards/compact_board (320x172, the compact layouts).
// The compact run stops after the last test that is about the pages rather than the shipped
// panel's pixels (see main()), and ignores, by name, the cases a compact page fails today. Flip a
// flag to 1 to see its failure.
#if defined(CANARY_TEST_COMPACT_PROFILE)
constexpr bool kCompactProfile = true;
#else
constexpr bool kCompactProfile = false;
#endif
// The diagnostics page's worst-case values cannot fit its 24 px landscape rows or 112 px portrait
// Firmware card at 320x172: it needs a compact layout of its own (stacked or taller rows).
#define COMPACT_DIAGNOSTICS_LAYOUT_LANDED 0
// The Field map asset is converted for the shipped page (436x225): a 320x172 page draws it scaled.
#define COMPACT_FIELD_MAP_ASSET_LANDED 0
#define SKIP_KNOWN_COMPACT_FAILURE(flag)                                           \
  do {                                                                             \
    if (kCompactProfile && !(flag)) {                                              \
      TEST_IGNORE_MESSAGE("known failure on the compact profile: " #flag " is 0"); \
    }                                                                              \
  } while (0)

namespace {

// The shipped board's logical landscape resolution -- the board where the regression this test
// guards against actually happened. Grid cell count (not pixel count) is what drives widget memory
// cost, so it is not chosen for its size, just to match the real board.
constexpr int32_t kScreenWidth = canary_board_info().default_width;
constexpr int32_t kScreenHeight = canary_board_info().default_height;
constexpr int32_t kNativeWidth = canary_board_info().native_width;
constexpr int32_t kNativeHeight = canary_board_info().native_height;

std::vector<uint16_t> g_framebuffer;

void flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *pixel_data) {
  (void)area;
  (void)pixel_data;
  lv_display_flush_ready(display);
}

// Added to the wall clock so a test can move LVGL's tick forward (to let the
// page indicator's hold and fade elapse) without sleeping.
uint32_t g_tick_skew_ms = 0;

uint32_t tick_cb() {
  using namespace std::chrono;
  static const auto start = steady_clock::now();
  return static_cast<uint32_t>(duration_cast<milliseconds>(steady_clock::now() - start).count()) +
         g_tick_skew_ms;
}

// Asserts LVGL's fixed, non-growing memory pool (LV_MEM_SIZE in lv_conf.h)
// hasn't been driven to exhaustion by whatever was just activated. Prints
// the actual free/used/frag numbers either way -- there's no "safe"
// threshold confirmed against real hardware to assert on beyond "not
// reported as fully exhausted", so this is a canary to watch trend on,
// not a hard budget.
//
// If this project's lv_conf.h ever changes LV_USE_ASSERT_MALLOC (currently
// 1) or LV_ASSERT_HANDLER (currently `fflush(stdout); while(1);`), a real
// exhaustion here would either assert cleanly or hang the whole test
// process -- ctest's own timeout on this target (see tests/CMakeLists.txt)
// turns that hang into a reported failure rather than blocking forever.
void assert_heap_healthy(const char *context) {
  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  std::printf("[heap] %-24s free=%6zu used=%3u%% frag=%3u%%\n", context, mon.free_size,
              mon.used_pct, mon.frag_pct);
  TEST_ASSERT_MESSAGE(mon.used_pct < 100, "LVGL memory pool reported as fully used");
}

}  // namespace

void setUp() {
  robot_contact::detail::g_locked =
      false;  // the lock starts set (no poll runs here): these cases test a free board
}
void tearDown() {}

// BEHAVIOR: PAGE-001, PAGE-002, PAGE-005, PAGE-006, PERF-004, CONN-001
static void test_every_built_in_page_activates_within_lvgl_memory_budget(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);

  lv_display_t *display = lv_display_create(kScreenWidth, kScreenHeight);
  g_framebuffer.assign(static_cast<size_t>(kScreenWidth) * static_cast<size_t>(kScreenHeight), 0);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  lv_obj_t *screen = lv_screen_active();

  // Matches src/boot_sequence.cpp exactly: page_manager_init()
  // immediately activates "Connecting" (PAGE_MANAGER_CONNECTING_PAGE_KEY)
  // before any NT4 connection exists.
  fake_nt4_set_status("Idle");
  page_manager_init(screen, kBuiltinPages, kBuiltinPageCount);
  assert_heap_healthy("Connecting (boot)");
  TEST_ASSERT_EQUAL_STRING(PAGE_MANAGER_CONNECTING_PAGE_KEY, page_manager_active_page_key());

  // Cycle through every other built-in page while "connected", the same
  // way a real NT4 session switching pages would -- exercises every
  // widget kind at least once (Overview reaches LVCanStatus; Swerve
  // alone reaches NT4Pose2d,
  // NT4ChassisVelocities, NT4DoubleKeyValue, kLocalKeyValue, and
  // NT4SwerveChassis; FMS reaches NT4BooleanBox/NT4ControlWordBoolBox;
  // Field reaches NT4Field). Repeated a few times, not just once, to also
  // give some signal on progressive fragmentation across many switches of
  // LVGL's fixed, non-growing pool.
  fake_nt4_set_status("Connected");
  for (int cycle = 0; cycle < 3; ++cycle) {
    for (size_t i = 0; i < kBuiltinPageCount; ++i) {
      const PageDescriptor &page = kBuiltinPages[i];
      fake_nt4_set_active_page(page.key);
      page_manager_poll();
      assert_heap_healthy(page.key);
    }

    // Simulate a disconnect (page_manager_poll()'s just_disconnected path,
    // which always switches back to "Connecting" regardless of the last
    // requested page) and back to "Connected" for the next cycle.
    fake_nt4_set_status("Idle");
    page_manager_poll();
    assert_heap_healthy("Connecting (reconnect)");
    fake_nt4_set_status("Connected");
  }
}

// Regression guard for the "more widgets on one page" failure shape
// specifically, independent of which real page it's on: builds a synthetic
// page at PAGE_MAX_WIDGETS (the most any single page can ever have) --
// more than any real built-in page uses -- via
// page_manager_register_custom_pages() (the real, production mechanism for
// a page not in kBuiltinPages), so this never touches page_registry.cpp.
//
// This was written to calibrate the leading theory for the AMOLED board's
// diagnostics-page boot hang: that going from 6 to 8 widgets
// on one page exhausted LVGL's memory pool. Measured result: even a full
// 8-widget page uses only ~29% of the pool on this host build -- nowhere
// close to exhaustion, even accounting for the host-vs-device pointer-width
// caveat on assert_heap_healthy(). That's real evidence AGAINST widget
// count alone being the cause.
// BEHAVIOR: PERF-004
static void test_max_widget_count_page_activates_within_lvgl_memory_budget(void) {
  static WidgetDescriptor widgets[PAGE_MAX_WIDGETS];
  for (uint8_t i = 0; i < PAGE_MAX_WIDGETS; ++i) {
    widgets[i] = {nullptr,
                  "Row",
                  WidgetType::kLocalKeyValue,
                  static_cast<uint8_t>(i % 2),
                  static_cast<uint8_t>(i / 2),
                  1,
                  1,
                  diagnostics_provide_usb_ip};
  }
  static const PageDescriptor pages[] = {
      {"test_max_widgets", 2, (PAGE_MAX_WIDGETS + 1) / 2, widgets, PAGE_MAX_WIDGETS},
  };
  page_manager_register_custom_pages(pages, 1);

  fake_nt4_set_status("Connected");
  fake_nt4_set_active_page("test_max_widgets");
  page_manager_poll();
  assert_heap_healthy("test_max_widgets (max widgets)");
}

// A discovered camera page (camera/camera_pages.cpp's shape: one
// kCameraStream widget filling the page, registered via
// page_manager_register_camera_pages() rather than compiled into
// kBuiltinPages) must activate/tear down cleanly like any other page --
// the old built-in "Camera" page exercised this widget kind here before
// it was replaced by the discovery-driven tier.
// BEHAVIOR: PERF-004
static void test_discovered_camera_page_activates_within_lvgl_memory_budget(void) {
  static WidgetDescriptor widgets[] = {
      {"/Canary/Cameras/Cam0/StreamURL", "Cam0", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor pages[] = {
      {"Cam:Cam0", 1, 1, widgets, 1},
  };
  page_manager_register_camera_pages(pages, 1);

  fake_nt4_set_status("Connected");
  fake_nt4_set_active_page("Cam:Cam0");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Cam:Cam0", page_manager_active_page_key());
  assert_heap_healthy("Cam:Cam0");

  fake_nt4_set_status("Idle");
  page_manager_poll();  // tear down before the next test builds another page
  page_manager_register_camera_pages(nullptr, 0);
}

// --- Subscription balance ---------------------------------------------------
// The NT4 subscription set is refcounted (nt4/nt4_subscriptions.h), and
// fake_networktables_ws.c backs nt4_subscribe()/nt4_unsubscribe() with the
// REAL set -- so these check, against the real page_manager and every real
// widget class, that each page takes exactly its distinct topics while on
// screen and gives every reference back when it leaves. An unbalanced
// release unsubscribes some other holder; a missing one leaks one of only
// NT4_MAX_SUBSCRIPTIONS slots per page visit. (These run after the tests
// above, which already brought up LVGL and page_manager.)

namespace {

// Every NT4 widget kind a custom page can use, including two sharing a
// topic and the command button (which subscribes "<topic>/running", never
// its descriptor topic).
WidgetDescriptor g_all_kinds_widgets[] = {
    {"/C/Bool", "Bool", WidgetType::kNT4BooleanBox, 0, 0, 1, 1},
    {"/C/Num", "Num", WidgetType::kNT4NumericKeyValue, 0, 1, 1, 1},
    {"/C/Num", "Bar", WidgetType::kNT4NumberBar, 0, 2, 1, 1},
    {"/C/Str", "Str", WidgetType::kNT4StringKeyValue, 0, 3, 1, 1},
    {"/C/Time", "Time", WidgetType::kNT4MatchTime, 0, 4, 1, 1},
    {"/C/Color", "Color", WidgetType::kNT4ColorView, 0, 5, 1, 1},
    {"/C/Cmd", "Cmd", WidgetType::kNT4CommandButton, 0, 6, 1, 1},
    {"/C/Gauge", "Gauge", WidgetType::kNT4RadialGauge, 2, 0, 2, 2},
};
// /C/Bool, /C/Num, /C/Str, /C/Time, /C/Color, /C/Cmd/running, /C/Gauge.
constexpr size_t kAllKindsDistinctTopics = 7;

WidgetDescriptor g_one_topic_widget[] = {
    {"/Y", "Y", WidgetType::kNT4BooleanBox, 0, 0, 1, 1},
};

// Three selectables, two on the SAME base path (they share its one prefix subscription) and one on
// another: 2 distinct "<base>/" subscriptions (the descriptor topics themselves are never subscribed) and
// 3 string publishers.
WidgetDescriptor g_selectable_widgets[] = {
    {"/Tunables/Auto Selectable", "Auto", WidgetType::kNT4Selectable, 0, 0, 4, 1},
    {"/Tunables/Auto Selectable", "Auto again", WidgetType::kNT4Selectable, 0, 1, 4, 1},
    {"/Tunables/Pass Selectable", "Pass", WidgetType::kNT4Selectable, 0, 2, 4, 1},
};
constexpr size_t kSelectablesDistinctTopics = 2;

const PageDescriptor g_custom_pages[] = {
    {"all_kinds", 4, 8, g_all_kinds_widgets,
     static_cast<uint8_t>(sizeof(g_all_kinds_widgets) / sizeof(g_all_kinds_widgets[0]))},
    {"one_topic", 1, 1, g_one_topic_widget, 1},
    {"selectables", 8, 4, g_selectable_widgets, 3},
};

// Distinct topics each page subscribes while on screen.
size_t expected_topics(const char *key) {
  if (std::strcmp(key, "FMS") == 0)
    return 2;  // IsRedAlliance + ControlWord (x4)
  // "Pre-Match": ControlWord (x2, one slot) and -- while no auto selectable has been found -- the
  // one "/Tunables/" search prefix. (Found, the search is released and the selectable's own
  // "<base>/" takes its place: also 2.) Code Running reads the hub through a provider.
  if (std::strcmp(key, "Pre-Match") == 0)
    return 2;
  // Both swerve pages also hold the library search (one module-states topic per library) while
  // none is found; CTRE's is the page's own on "Swerve".
  if (std::strcmp(key, "Swerve") == 0)
    return 5;  // Pose, Speeds, ModuleStates + YAGSL's and AdvantageKit's module states
  if (std::strcmp(key, "Field") == 0)
    return 5;  // Pose + IsRedAlliance + the three libraries' module states
  // "Radio" and "Overview" subscribe nothing: their bandwidth bar and battery bar read a
  // LocalDoubleProvider, and every other row is a kLocalKeyValue backed by a radio_provide_* /
  // systemcore_diag_provide_* function. "System" has none either (default 0 below covers it).
  if (std::strcmp(key, "all_kinds") == 0)
    return kAllKindsDistinctTopics;
  if (std::strcmp(key, "selectables") == 0)
    return kSelectablesDistinctTopics;
  return 0;  // diagnostics / Connecting / Alerts / SafeAreaCalibration: local widgets only
}

void show(const char *key) {
  fake_nt4_set_status("Connected");
  fake_nt4_set_active_page(key);
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING(key, page_manager_active_page_key());
}

// Back to "Connecting", which subscribes nothing: the disconnect path.
void show_disconnected() {
  fake_nt4_set_status("Idle");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Connecting", page_manager_active_page_key());
}

}  // namespace

// BEHAVIOR: PAGE-001, SUB-001, SUB-003
static void test_every_page_takes_and_returns_exactly_its_subscriptions(void) {
  page_manager_register_custom_pages(g_custom_pages, 3);  // "all_kinds", "one_topic", "selectables"
  show_disconnected();
  const size_t idle = fake_nt4_subscription_count();

  for (int cycle = 0; cycle < 3; ++cycle) {
    for (size_t i = 0; i < kBuiltinPageCount + 2; ++i) {
      const char *key = i < kBuiltinPageCount    ? kBuiltinPages[i].key
                        : i == kBuiltinPageCount ? "all_kinds"
                                                 : "selectables";
      show(key);  // page -> page switches, not just page -> the disconnected page
      char message[64];
      std::snprintf(message, sizeof(message), "subscriptions while showing '%s'", key);
      TEST_ASSERT_EQUAL_size_t_MESSAGE(idle + expected_topics(key), fake_nt4_subscription_count(),
                                       message);
    }
    show_disconnected();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(),
                                     "a page leaked or over-released subscriptions");
  }
}

// A widget whose subscribe was REJECTED (set full)
// must not release that topic when its page leaves -- if another holder
// has since subscribed the same name, that would unsubscribe them.
// BEHAVIOR: SUB-002
static void test_rejected_widget_subscription_is_never_released(void) {
  page_manager_register_custom_pages(g_custom_pages, 2);
  show_disconnected();

  // Fill the set so the page's "/Y" subscribe is rejected.
  char filler[32];
  size_t fillers = 0;
  while (fake_nt4_subscription_count() < NT4_MAX_SUBSCRIPTIONS) {
    std::snprintf(filler, sizeof(filler), "/Fill/%zu", fillers++);
    TEST_ASSERT_TRUE(nt4_subscribe(filler));
  }
  show("one_topic");
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count());

  // A slot frees up and someone else subscribes "/Y".
  nt4_unsubscribe("/Fill/0");
  TEST_ASSERT_TRUE(nt4_subscribe("/Y"));
  const size_t with_other_holder = fake_nt4_subscription_count();

  show_disconnected();  // the page leaves -- it never held "/Y"
  TEST_ASSERT_EQUAL_size_t_MESSAGE(with_other_holder, fake_nt4_subscription_count(),
                                   "page released a subscription it was never granted");

  nt4_unsubscribe("/Y");
  for (size_t i = 1; i < fillers; ++i) {
    std::snprintf(filler, sizeof(filler), "/Fill/%zu", i);
    nt4_unsubscribe(filler);
  }
}

// Rebuilds the active page in place without changing subscriptions, page key,
// or page change count -- used when theme changes so widgets pick up new colors.
// BEHAVIOR: PAGE-001, SUB-001, SUB-003
// A camera page that vanishes from the registered set WHILE on screen (the
// camera was unplugged -- camera/camera_pages.cpp's expiry path shrinks the
// set under page_manager) must not leave the display frozen on the dead
// page: the next page_manager_register_camera_pages() publishes a fallback
// through nt4_set_active_page() (the same NT4-driven path a swipe uses --
// never a direct switch), and the next poll performs the switch. The
// fallback is the next camera page when one exists, else the default page.
// BEHAVIOR: PAGE-003, PAGE-004, NT4-CONN-005
static void test_vanished_camera_page_falls_back_to_next_camera(void) {
  static WidgetDescriptor widgets_a[] = {
      {"/Canary/Cameras/Cam0/StreamURL", "Cam0", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static WidgetDescriptor widgets_b[] = {
      {"/Canary/Cameras/Cam1/StreamURL", "Cam1", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor both[] = {
      {"Cam:Cam0", 1, 1, widgets_a, 1},
      {"Cam:Cam1", 1, 1, widgets_b, 1},
  };
  static const PageDescriptor only_b[] = {
      {"Cam:Cam1", 1, 1, widgets_b, 1},
  };

  fake_nt4_set_status("Connected");
  page_manager_register_camera_pages(both, 2);
  fake_nt4_set_active_page("Cam:Cam0");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Cam:Cam0", page_manager_active_page_key());
  const size_t subscriptions = fake_nt4_subscription_count();

  // Cam0 is unplugged: camera_pages.cpp rebuilds the set without it while
  // it is the on-screen page.
  page_manager_register_camera_pages(only_b, 1);
  page_manager_poll();  // the published fallback lands here
  TEST_ASSERT_EQUAL_STRING_MESSAGE(
      "Cam:Cam1", page_manager_active_page_key(),
      "vanished camera's page wasn't fallen back off onto the next camera");
  TEST_ASSERT_EQUAL_size_t_MESSAGE(subscriptions, fake_nt4_subscription_count(),
                                   "the dead camera page leaked or over-released its subscription");

  // Cam1 goes too -- with no cameras left, the fallback is the default
  // page, not another camera.
  page_manager_register_camera_pages(nullptr, 0);
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING_MESSAGE("Pre-Match", page_manager_active_page_key(),
                                   "last camera vanishing didn't fall back to the default page");
  show_disconnected();
}

// The runtime collections are arrays their owners rebuild IN PLACE
// (page_loader.cpp / camera_pages.cpp's s_registered): when the set changes,
// another page can land in the entry the page on screen used to occupy. The
// page manager must follow the page by its key, not by that entry's address,
// or a later rotation lays out another page's widgets with another page's
// portrait cells (this one has none: that was a null dereference).
// BEHAVIOR: PAGE-004
static void test_a_page_rebuilt_in_place_by_its_owner_keeps_its_own_layout(void) {
  static WidgetDescriptor widgets_a[] = {
      {"/Reorder/A0", "A0", WidgetType::kNT4BooleanBox, 0, 0, 1, 1},
      {"/Reorder/A1", "A1", WidgetType::kNT4BooleanBox, 1, 0, 1, 1},
  };
  static WidgetDescriptor widgets_b[] = {
      {"/Reorder/B0", "B0", WidgetType::kNT4BooleanBox, 0, 0, 2, 1},
  };
  static const GridCell portrait_b[] = {{0, 0, 1, 2}};
  static PageDescriptor registered[2];  // one array, rewritten in place like s_registered
  const PageDescriptor page_a = {"Reorder_A", 2, 1, widgets_a, 2};
  const PageDescriptor page_b = {"Reorder_B", 2, 1, widgets_b, 1, 1, 2, portrait_b};

  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  registered[0] = page_a;
  registered[1] = page_b;
  page_manager_register_custom_pages(registered, 2);
  show("Reorder_B");
  lv_obj_t *container = lv_obj_get_child(lv_screen_active(), -1);
  TEST_ASSERT_EQUAL_UINT32(1, lv_obj_get_child_count(container));
  lv_obj_t *b0 = lv_obj_get_child(container, 0);

  // The owner re-sorts: B now sits where A was, and A where B was.
  registered[0] = page_b;
  registered[1] = page_a;
  page_manager_register_custom_pages(registered, 2);
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Reorder_B", page_manager_active_page_key());

  // Turned: B's own portrait cell (one column, two rows), not A's (it has none).
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_90);
  page_manager_poll();
  TEST_ASSERT_EQUAL_PTR_MESSAGE(b0, lv_obj_get_child(lv_obj_get_child(lv_screen_active(), -1), 0),
                                "the page was rebuilt instead of re-laid-out");
  TEST_ASSERT_EQUAL_INT32(1, lv_obj_get_style_grid_cell_column_span(b0, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT32(2, lv_obj_get_style_grid_cell_row_span(b0, LV_PART_MAIN));

  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  page_manager_poll();
  TEST_ASSERT_EQUAL_INT32(2, lv_obj_get_style_grid_cell_column_span(b0, LV_PART_MAIN));
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// The same in-place rebuild when the camera on screen expires: the camera that
// moves into its old entry is also the fallback, at the very address the page
// manager last knew the dead page by. Comparing addresses, it would think the
// fallback was already showing and leave the dead camera up for good.
// BEHAVIOR: PAGE-004
static void test_a_vanished_camera_comes_down_when_the_next_one_takes_its_entry(void) {
  static WidgetDescriptor widgets_a[] = {
      {"/Canary/Cameras/Cam0/StreamURL", "Cam0", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static WidgetDescriptor widgets_b[] = {
      {"/Canary/Cameras/Cam1/StreamURL", "Cam1", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static PageDescriptor registered[2];
  registered[0] = {"Cam:Cam0", 1, 1, widgets_a, 1};
  registered[1] = {"Cam:Cam1", 1, 1, widgets_b, 1};

  fake_nt4_set_status("Connected");
  page_manager_register_camera_pages(registered, 2);
  show("Cam:Cam0");
  const size_t subscriptions = fake_nt4_subscription_count();
  const uint32_t changes = page_manager_page_change_count();

  // Cam0 expires: camera_pages.cpp compacts its array, so Cam1 is now entry 0.
  registered[0] = registered[1];
  page_manager_register_camera_pages(registered, 1);
  TEST_ASSERT_EQUAL_STRING_MESSAGE("Cam:Cam1", page_manager_active_page_key(),
                                   "the dead camera page stayed on screen");
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(changes + 1, page_manager_page_change_count(),
                                   "the fallback did not rebuild the page");
  page_manager_poll();  // the published fallback agrees: no further change
  TEST_ASSERT_EQUAL_STRING("Cam:Cam1", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_UINT32(changes + 1, page_manager_page_change_count());
  TEST_ASSERT_EQUAL_size_t_MESSAGE(subscriptions, fake_nt4_subscription_count(),
                                   "the dead camera page leaked or over-released its subscription");
  show_disconnected();
  page_manager_register_camera_pages(nullptr, 0);
}

// ActivePage is checked every main-loop iteration, by value generation only: a
// value that does not move costs no read, and a new value -- even one equal to
// the page already on screen -- is acted on at once.
// BEHAVIOR: PAGE-002
static void test_active_page_changes_are_acted_on_without_rereading_an_unchanged_value(void) {
  show("FMS");
  const uint32_t changes = page_manager_page_change_count();
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
  }
  TEST_ASSERT_EQUAL_UINT32(changes, page_manager_page_change_count());
  fake_nt4_set_active_page("FMS");  // republished, same key: nothing to do
  page_manager_poll();
  TEST_ASSERT_EQUAL_UINT32(changes, page_manager_page_change_count());
  fake_nt4_set_active_page("Field");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_UINT32(changes + 1, page_manager_page_change_count());
  show_disconnected();
}

// The fallback must only fire for the page actually on screen: a camera
// vanishing while the user is looking at a built-in page changes nothing
// -- no switch, and no ActivePage publish that would yank them elsewhere.
// BEHAVIOR: PAGE-004
static void test_vanished_camera_page_does_not_disturb_other_pages(void) {
  static WidgetDescriptor widgets_a[] = {
      {"/Canary/Cameras/Cam0/StreamURL", "Cam0", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor one[] = {
      {"Cam:Cam0", 1, 1, widgets_a, 1},
  };

  show("FMS");
  page_manager_register_camera_pages(one, 1);  // appears while user is on FMS
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());

  page_manager_register_camera_pages(nullptr, 0);  // and vanishes, still on FMS
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING_MESSAGE("FMS", page_manager_active_page_key(),
                                   "a camera vanishing moved a user who wasn't on it");
  show_disconnected();
}

// A page requested before it exists (a custom page whose definition hasn't
// arrived yet) must not be looked up again on every poll while nothing has
// changed -- that cost ~2 us per main-loop iteration on the board -- but
// must still be switched to on the very first poll after it's registered.
// BEHAVIOR: PAGE-002, PAGE-007
static void test_unresolved_request_switches_as_soon_as_page_is_registered(void) {
  static WidgetDescriptor widgets[] = {
      {"/Late/Page/Value", "V", WidgetType::kNT4BooleanBox, 0, 0, 1, 1},
  };
  static const PageDescriptor late_pages[] = {{"late_page", 1, 1, widgets, 1}};

  page_manager_register_custom_pages(nullptr, 0);
  show("FMS");
  fake_nt4_set_active_page("late_page");  // requested, doesn't exist yet
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
    TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  }

  page_manager_register_custom_pages(late_pages, 1);  // its definition lands
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING_MESSAGE("late_page", page_manager_active_page_key(),
                                   "requested page wasn't switched to once registered");
  show_disconnected();
}

// --- Portrait layout ---------------------------------------------------------
// Swerve is data | diagram side by side in landscape and data over
// diagram in portrait (PageDescriptor::portrait_cells). Rotating the
// display must move the page's existing widgets -- the same objects, with
// the same subscriptions -- not rebuild them.

namespace {

struct CtreSwerveObjects {
  lv_obj_t *pose;
  lv_obj_t *speeds;
  lv_obj_t *diagram;
};

CtreSwerveObjects ctre_swerve_objects() {
  // The page's container is the screen's newest child, and its children
  // are the page's widgets in descriptor order: Pose, Speeds, ModuleStates.
  lv_obj_t *container = lv_obj_get_child(lv_screen_active(), -1);
  TEST_ASSERT_NOT_NULL(container);
  TEST_ASSERT_EQUAL_UINT32(3, lv_obj_get_child_count(container));
  return {lv_obj_get_child(container, 0), lv_obj_get_child(container, 1),
          lv_obj_get_child(container, 2)};
}

lv_area_t coords_of(lv_obj_t *object) {
  lv_obj_update_layout(lv_screen_active());
  lv_area_t area;
  lv_obj_get_coords(object, &area);
  return area;
}

void assert_side_by_side(const CtreSwerveObjects &objects) {
  const lv_area_t pose = coords_of(objects.pose);
  const lv_area_t speeds = coords_of(objects.speeds);
  const lv_area_t diagram = coords_of(objects.diagram);
  TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_left(objects.pose, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_right(objects.pose, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_top(objects.pose, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_bottom(objects.pose, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_left(objects.speeds, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_right(objects.speeds, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_top(objects.speeds, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT(8, lv_obj_get_style_pad_bottom(objects.speeds, LV_PART_MAIN));
  TEST_ASSERT_TRUE_MESSAGE(diagram.x1 > pose.x2, "landscape: diagram should be right of the data");
  TEST_ASSERT_TRUE_MESSAGE(diagram.y1 <= pose.y1 && diagram.y2 >= speeds.y2,
                           "landscape: diagram should span both data cards' height");
  TEST_ASSERT_TRUE_MESSAGE(speeds.y1 > pose.y2,
                           "landscape: Pose and Speeds should occupy separate rows");
}

void assert_stacked(const CtreSwerveObjects &objects) {
  const lv_area_t pose = coords_of(objects.pose);
  const lv_area_t speeds = coords_of(objects.speeds);
  const lv_area_t diagram = coords_of(objects.diagram);
  TEST_ASSERT_TRUE_MESSAGE(speeds.y1 > pose.y2, "portrait: Pose and Speeds should stack");
  TEST_ASSERT_TRUE_MESSAGE(diagram.y1 > speeds.y2, "portrait: diagram should be below the data");
  TEST_ASSERT_TRUE_MESSAGE(diagram.x1 == pose.x1 && diagram.x2 == pose.x2,
                           "portrait: diagram and data should share the full width");
  TEST_ASSERT_TRUE_MESSAGE(lv_area_get_height(&diagram) > lv_area_get_height(&speeds),
                           "portrait: diagram should be taller than either data card");
}

}  // namespace

// BEHAVIOR: PAGE-009
static void test_ctre_swerve_restacks_when_the_display_rotates(void) {
  lv_display_t *display = lv_display_get_default();
  show("Swerve");
  const size_t subscriptions = fake_nt4_subscription_count();
  const CtreSwerveObjects objects = ctre_swerve_objects();
  assert_side_by_side(objects);

  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_90);
  page_manager_poll();
  const CtreSwerveObjects rotated = ctre_swerve_objects();
  TEST_ASSERT_TRUE_MESSAGE(rotated.diagram == objects.diagram && rotated.pose == objects.pose &&
                               rotated.speeds == objects.speeds,
                           "rotating rebuilt the widgets instead of moving them");
  assert_stacked(rotated);
  TEST_ASSERT_EQUAL_size_t(subscriptions, fake_nt4_subscription_count());

  // A page shown while already in portrait starts out stacked.
  show("FMS");
  show("Swerve");
  assert_stacked(ctre_swerve_objects());

  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  page_manager_poll();
  assert_side_by_side(ctre_swerve_objects());
  TEST_ASSERT_EQUAL_size_t(subscriptions, fake_nt4_subscription_count());
  show_disconnected();
}

// A swipe publishes through nt4_set_active_page(). The switch must not wait on
// a server echo (a real server never sends one): the very next poll shows the
// page, and the confirmed key is available straight away.
// BEHAVIOR: PAGE-003
static void test_firmware_requested_page_switches_on_the_next_poll(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");

  nt4_set_active_page("Swerve");  // what handle_swipe_navigation() does
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Swerve", page_manager_active_page_key());

  // Several swipes in a row, one poll apiece, each lands immediately.
  const char *sequence[] = {"Field", "Alerts", "Radio", "Overview", "System", "FMS"};
  for (const char *key : sequence) {
    nt4_set_active_page(key);
    page_manager_poll();
    TEST_ASSERT_EQUAL_STRING(key, page_manager_active_page_key());
  }
  show_disconnected();
}

// --- Page indicator ----------------------------------------------------------
// The overlay lives on lv_layer_top() (the first object page_manager_init()
// puts there is its pill, the second its tier column) and must follow what
// page_manager actually does: appear for a swipe target, report the right
// position, stay away from "diagnostics" and camera pages, and expire.

namespace {

lv_obj_t *indicator_pill() {
  return lv_obj_get_child(lv_layer_top(), 0);
}
lv_obj_t *indicator_tiers() {
  return lv_obj_get_child(lv_layer_top(), 1);
}
bool is_shown(lv_obj_t *obj) {
  return !lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

bool has_label(lv_obj_t *obj, const char *text) {
  if (lv_obj_check_type(obj, &lv_label_class) && std::strcmp(lv_label_get_text(obj), text) == 0) {
    return true;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    if (has_label(lv_obj_get_child(obj, static_cast<int32_t>(i)), text)) {
      return true;
    }
  }
  return false;
}

bool is_accent(lv_obj_t *obj) {
  return lv_color_eq(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), lv_theme_canary::accent());
}

// Index of the lit (accent) dot in the pill's dot row, or -1.
int lit_dot_index() {
  lv_obj_t *dot_row = lv_obj_get_child(indicator_pill(), 1);
  for (uint32_t i = 0; i < lv_obj_get_child_count(dot_row); ++i) {
    lv_obj_t *dot = lv_obj_get_child(dot_row, static_cast<int32_t>(i));
    if (is_shown(dot) && is_accent(dot)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

size_t shown_children(lv_obj_t *parent) {
  size_t n = 0;
  for (uint32_t i = 0; i < lv_obj_get_child_count(parent); ++i) {
    n += is_shown(lv_obj_get_child(parent, static_cast<int32_t>(i))) ? 1 : 0;
  }
  return n;
}

uint8_t pill_opacity() {
  return static_cast<uint8_t>(lv_obj_get_style_opa(indicator_pill(), LV_PART_MAIN));
}

}  // namespace

// BEHAVIOR: PAGE-012, CONN-009
static void test_page_indicator_reports_the_page_and_its_position(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show_disconnected();
  TEST_ASSERT_FALSE_MESSAGE(is_shown(indicator_pill()), "indicator shown on the connecting page");

  // Built-in tiers skip "diagnostics" and "Connecting": Pre-Match is the first swipe target.
  show("Pre-Match");
  TEST_ASSERT_TRUE(is_shown(indicator_pill()));
  TEST_ASSERT_TRUE(has_label(indicator_pill(), "Pre-Match"));
  // One dot per swipe target: not "diagnostics", "Connecting" or the calibration page.
  TEST_ASSERT_EQUAL_UINT(lv_page_indicator::dot_count(kBuiltinPageCount - 3),
                         shown_children(lv_obj_get_child(indicator_pill(), 1)));
  TEST_ASSERT_EQUAL_UINT(lv_page_indicator::dot_count(swipe_tiers_target_count(kSwipeTierBuiltin)),
                         shown_children(lv_obj_get_child(indicator_pill(), 1)));
  TEST_ASSERT_EQUAL_INT(0, lit_dot_index());

  // The next page lights the next dot, the way a left swipe would step.
  show("Swerve");
  TEST_ASSERT_TRUE(has_label(indicator_pill(), "Swerve"));
  // Pre-Match, FMS, Swerve: the third page's dot (spread when the tier outgrows the dots).
  TEST_ASSERT_EQUAL_INT(
      lv_page_indicator::active_dot(2, swipe_tiers_target_count(kSwipeTierBuiltin)),
      lit_dot_index());

  // Only one tier exists yet, so there is nothing to swipe up/down to.
  TEST_ASSERT_FALSE(is_shown(indicator_tiers()));
  show_disconnected();
}

// BEHAVIOR: PAGE-012
static void test_page_indicator_expires_and_disconnect_clears_it(void) {
  page_manager_register_custom_pages(nullptr, 0);
  show("FMS");
  TEST_ASSERT_TRUE(is_shown(indicator_pill()));

  // Mid-fade: still up, partly transparent.
  g_tick_skew_ms += lv_page_indicator::kHoldMs + lv_page_indicator::kFadeMs / 2;
  page_manager_poll();
  TEST_ASSERT_TRUE(is_shown(indicator_pill()));
  TEST_ASSERT_TRUE(pill_opacity() < 255);

  // Past the end: gone, by polling alone.
  g_tick_skew_ms += lv_page_indicator::kFadeMs;
  page_manager_poll();
  TEST_ASSERT_FALSE(is_shown(indicator_pill()));

  // A page change restarts it at full opacity; a disconnect (back to
  // "diagnostics") removes it at once.
  show("Swerve");
  TEST_ASSERT_TRUE(is_shown(indicator_pill()));
  TEST_ASSERT_EQUAL_UINT8_MESSAGE(255, pill_opacity(),
                                  "a new page change should restart the hold at full opacity");
  show_disconnected();
  TEST_ASSERT_FALSE(is_shown(indicator_pill()));
}

// BEHAVIOR: PAGE-012
static void test_page_indicator_shows_tier_bars_once_another_tier_exists(void) {
  static WidgetDescriptor widgets[] = {
      {"/Ind/Page/Value", "V", WidgetType::kNT4BooleanBox, 0, 0, 1, 1},
  };
  static const PageDescriptor custom[] = {{"ind_custom", 1, 1, widgets, 1}};
  page_manager_register_camera_pages(nullptr, 0);
  page_manager_register_custom_pages(custom, 1);

  show("FMS");
  TEST_ASSERT_TRUE(is_shown(indicator_tiers()));
  TEST_ASSERT_EQUAL_UINT(2, shown_children(indicator_tiers()));  // standard + custom
  // On the standard tier the first bar is the lit one.
  TEST_ASSERT_TRUE(is_accent(lv_obj_get_child(indicator_tiers(), 0)));
  TEST_ASSERT_FALSE(is_accent(lv_obj_get_child(indicator_tiers(), 1)));

  show("ind_custom");
  TEST_ASSERT_TRUE(has_label(indicator_pill(), "ind_custom"));
  TEST_ASSERT_TRUE(is_accent(lv_obj_get_child(indicator_tiers(), 1)));
  TEST_ASSERT_FALSE(is_accent(lv_obj_get_child(indicator_tiers(), 0)));
  TEST_ASSERT_EQUAL_INT(0, lit_dot_index());  // the only page in its tier

  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// The calibration page is reachable by name and, being a bench tool rather than
// a swipe target, shows no page indicator.
// BEHAVIOR: PAGE-013
static void test_calibration_page_is_reachable_by_name_without_an_indicator(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  TEST_ASSERT_TRUE(is_shown(indicator_pill()));

  show("SafeAreaCalib");
  TEST_ASSERT_FALSE_MESSAGE(is_shown(indicator_pill()), "indicator shown on the calibration page");
  TEST_ASSERT_FALSE(page_manager_active_page_keeps_display_awake());

  show("FMS");
  TEST_ASSERT_TRUE(is_shown(indicator_pill()));
  show_disconnected();
}

// BEHAVIOR: PAGE-012
static void test_page_indicator_stays_off_camera_pages(void) {
  // Camera frames are blitted past LVGL, so an LVGL overlay would flicker.
  static WidgetDescriptor widgets[] = {
      {"/Canary/Cameras/IndCam/StreamURL", "IndCam", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor cameras[] = {{"Cam:IndCam", 1, 1, widgets, 1}};
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(cameras, 1);

  show("FMS");
  TEST_ASSERT_TRUE(is_shown(indicator_pill()));
  show("Cam:IndCam");
  TEST_ASSERT_FALSE_MESSAGE(is_shown(indicator_pill()), "indicator shown over a camera page");
  TEST_ASSERT_FALSE(is_shown(indicator_tiers()));

  show_disconnected();
  page_manager_register_camera_pages(nullptr, 0);
}

// --- Screen dimming and burn-in support ----------------------------------------
// page_manager supplies the board with the two facts it cannot see itself (a
// page just changed; the page is a camera view that should keep the screen
// bright), and nudges the page content a couple of pixels now and then.

namespace {

int shift_x(lv_obj_t *container) {
  return static_cast<int>(lv_obj_get_style_translate_x(container, LV_PART_MAIN));
}
int shift_y(lv_obj_t *container) {
  return static_cast<int>(lv_obj_get_style_translate_y(container, LV_PART_MAIN));
}
// The page's container: the screen's newest child that has children of its own.
// (Not simply the newest child: the calibration page parents its corner bars
// directly to the screen after the container, and those have none.)
lv_obj_t *page_container() {
  lv_obj_t *screen = lv_screen_active();
  for (int32_t i = static_cast<int32_t>(lv_obj_get_child_count(screen)) - 1; i >= 0; --i) {
    lv_obj_t *child = lv_obj_get_child(screen, i);
    if (lv_obj_get_child_count(child) > 0) {
      return child;
    }
  }
  return nullptr;
}

// The clock is only read every 1024 polls (the loop runs tens of thousands of
// times a second), so a test that moves time forward polls enough for that.
void poll_through_a_clock_check() {
  for (int i = 0; i < 1100; ++i) {
    page_manager_poll();
  }
}

bool is_on_the_orbit(int dx, int dy) {
  for (uint32_t step = 0; step < kPixelShiftStepCount; ++step) {
    const PixelShiftOffset o = pixel_shift_for_step(step);
    if (o.dx == dx && o.dy == dy) {
      return true;
    }
  }
  return false;
}

}  // namespace

// BEHAVIOR: DISP-009
static void test_page_changes_are_counted_so_they_can_wake_the_screen(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  const uint32_t before = page_manager_page_change_count();

  page_manager_poll();  // nothing changed
  page_manager_poll();
  TEST_ASSERT_EQUAL_UINT32(before, page_manager_page_change_count());

  show("FMS");  // already there: not a change
  TEST_ASSERT_EQUAL_UINT32(before, page_manager_page_change_count());

  show("Swerve");
  TEST_ASSERT_EQUAL_UINT32(before + 1, page_manager_page_change_count());
  show("Field");
  TEST_ASSERT_EQUAL_UINT32(before + 2, page_manager_page_change_count());

  // A disconnect is a page change too (it switches to "Connecting").
  show_disconnected();
  TEST_ASSERT_EQUAL_UINT32(before + 3, page_manager_page_change_count());
}

// BEHAVIOR: DISP-009
static void test_only_a_camera_view_keeps_the_display_awake(void) {
  static WidgetDescriptor widgets[] = {
      {"/Canary/Cameras/AwakeCam/StreamURL", "AwakeCam", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor cameras[] = {{"Cam:AwakeCam", 1, 1, widgets, 1}};
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(cameras, 1);

  show_disconnected();
  TEST_ASSERT_FALSE(page_manager_active_page_keeps_display_awake());
  show("FMS");
  TEST_ASSERT_FALSE(page_manager_active_page_keeps_display_awake());
  show("Field");
  TEST_ASSERT_FALSE(page_manager_active_page_keeps_display_awake());
  show("Cam:AwakeCam");
  TEST_ASSERT_TRUE(page_manager_active_page_keeps_display_awake());
  show("FMS");
  TEST_ASSERT_FALSE(page_manager_active_page_keeps_display_awake());

  show_disconnected();
  page_manager_register_camera_pages(nullptr, 0);
}

// BEHAVIOR: DISP-011
static void test_page_content_is_nudged_along_the_orbit_on_schedule(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  lv_obj_t *container = page_container();
  TEST_ASSERT_TRUE(is_on_the_orbit(shift_x(container), shift_y(container)));

  // Polling alone, with no time passing, never moves it.
  const int x0 = shift_x(container);
  const int y0 = shift_y(container);
  poll_through_a_clock_check();
  TEST_ASSERT_EQUAL_INT(x0, shift_x(container));
  TEST_ASSERT_EQUAL_INT(y0, shift_y(container));

  // Each interval that elapses moves it to a new place on the orbit, never
  // beyond the amplitude.
  int previous_x = x0;
  int previous_y = y0;
  for (int interval = 0; interval < 4; ++interval) {
    g_tick_skew_ms += kPixelShiftIntervalMs;
    poll_through_a_clock_check();
    const int x = shift_x(container);
    const int y = shift_y(container);
    TEST_ASSERT_TRUE_MESSAGE(x != previous_x || y != previous_y, "the shift never advanced");
    TEST_ASSERT_TRUE(is_on_the_orbit(x, y));
    TEST_ASSERT_TRUE(x >= -kPixelShiftAmplitudePx && x <= kPixelShiftAmplitudePx);
    TEST_ASSERT_TRUE(y >= -kPixelShiftAmplitudePx && y <= kPixelShiftAmplitudePx);
    previous_x = x;
    previous_y = y;
  }
  show_disconnected();
}

// BEHAVIOR: DISP-011
static void test_a_new_page_starts_at_the_current_shift_not_at_rest(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  g_tick_skew_ms += kPixelShiftIntervalMs;
  poll_through_a_clock_check();
  const int x = shift_x(page_container());
  const int y = shift_y(page_container());
  TEST_ASSERT_TRUE_MESSAGE(x != 0 || y != 0, "expected to be off the rest position by now");

  // A page built after the shift started must not jump back to rest (which
  // would undo the point of the shift every time a page changes).
  show("Swerve");
  TEST_ASSERT_EQUAL_INT(x, shift_x(page_container()));
  TEST_ASSERT_EQUAL_INT(y, shift_y(page_container()));
  show("Field");
  TEST_ASSERT_EQUAL_INT(x, shift_x(page_container()));
  TEST_ASSERT_EQUAL_INT(y, shift_y(page_container()));
  show_disconnected();
}

// The burn-in shift must never push content closer to the panel edge than the
// clearance the rounded corners need (measured on hardware with SafeAreaCalib).
// Checked on every built-in page, in both orientations, at every step of the
// orbit. LVGL folds a container's translate into its children's coordinates, so
// the coordinates read here already include the shift.
// BEHAVIOR: DISP-011
static void test_no_page_comes_closer_to_the_bezel_than_its_calibrated_clearance(void) {
  lv_display_t *display = lv_display_get_default();
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);

  for (int portrait = 0; portrait < 2; ++portrait) {
    lv_display_set_rotation(display, portrait ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
    page_manager_poll();
    const int32_t width = lv_display_get_horizontal_resolution(display);
    const int32_t height = lv_display_get_vertical_resolution(display);
    TEST_ASSERT_EQUAL_INT(portrait ? kScreenHeight : kScreenWidth, width);

    for (size_t p = 0; p < kBuiltinPageCount; ++p) {
      const char *key = kBuiltinPages[p].key;
      show(key);

      for (uint32_t step = 0; step < kPixelShiftStepCount; ++step) {
        g_tick_skew_ms += kPixelShiftIntervalMs;
        poll_through_a_clock_check();
        lv_obj_t *container = page_container();
        lv_obj_update_layout(lv_screen_active());
        TEST_ASSERT_TRUE(is_on_the_orbit(shift_x(container), shift_y(container)));

        for (uint32_t i = 0; i < lv_obj_get_child_count(container); ++i) {
          lv_area_t area;
          lv_obj_get_coords(lv_obj_get_child(container, static_cast<int32_t>(i)), &area);
          char message[160];
          std::snprintf(message, sizeof(message),
                        "%s (%s) widget %u at x %d..%d y %d..%d, shift %d,%d, clearance %d", key,
                        portrait ? "portrait" : "landscape", static_cast<unsigned>(i),
                        static_cast<int>(area.x1), static_cast<int>(area.x2),
                        static_cast<int>(area.y1), static_cast<int>(area.y2), shift_x(container),
                        shift_y(container), kPageBezelClearancePx);
          TEST_ASSERT_TRUE_MESSAGE(area.x1 >= kPageBezelClearancePx, message);
          TEST_ASSERT_TRUE_MESSAGE(area.y1 >= kPageBezelClearancePx, message);
          TEST_ASSERT_TRUE_MESSAGE(area.x2 <= width - 1 - kPageBezelClearancePx, message);
          TEST_ASSERT_TRUE_MESSAGE(area.y2 <= height - 1 - kPageBezelClearancePx, message);
        }
      }
    }
  }

  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  show_disconnected();
}

// --- Radio and System on the standard grid ------------------------------------------
// Both pages are laid out on the 8x4 grid (4x8 in portrait). These render them for
// real and check what the registry test cannot: that the cards actually tile the
// screen's content area, that a value sits flush against its card's far edge, that
// ordinary values are not truncated, and that the System page's worst case -- every
// fault at once -- fits its card in both orientations.

void fake_systemcore_diag_set_faults(
    const char *value);  // tests/fakes/fake_systemcore_diag_client.cpp
void fake_systemcore_diag_set_osver(
    const char *value);  // tests/fakes/fake_systemcore_diag_client.cpp
void fake_systemcore_diag_set_cpu_and_temp(const char *cpu, const char *temp);  // same fake
void fake_diagnostics_set_worst_case(bool worst);  // tests/fakes/fake_diagnostics.cpp

namespace {

struct Card {
  lv_obj_t *root;
  lv_obj_t *key;    // null for a widget that is not a key/value row
  lv_obj_t *value;  // null for a widget that is not a key/value row
  lv_area_t area;
};

// The page container's widgets as cards, in descriptor order.
std::vector<Card> cards_on_screen(const PageDescriptor &page) {
  lv_obj_t *container = page_container();
  TEST_ASSERT_NOT_NULL(container);
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_EQUAL_UINT32(page.widget_count, lv_obj_get_child_count(container));
  std::vector<Card> cards;
  for (uint32_t i = 0; i < lv_obj_get_child_count(container); ++i) {
    Card card = {};
    card.root = lv_obj_get_child(container, static_cast<int32_t>(i));
    lv_obj_get_coords(card.root, &card.area);
    if (page.widgets[i].type == WidgetType::kLocalKeyValue) {
      card.key = lv_obj_get_child(card.root, 0);
      card.value = lv_obj_get_child(card.root, 1);
    }
    cards.push_back(card);
  }
  return cards;
}

bool areas_overlap(const lv_area_t &a, const lv_area_t &b) {
  return a.x1 <= b.x2 && b.x1 <= a.x2 && a.y1 <= b.y2 && b.y1 <= a.y2;
}

int32_t label_lines(lv_obj_t *label) {
  const lv_font_t *font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
  return lv_obj_get_height(label) / lv_font_get_line_height(font);
}

// Shows `key` in the given orientation with its values freshly polled.
void show_polled(const char *key, bool portrait) {
  lv_display_set_rotation(lv_display_get_default(),
                          portrait ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
  page_manager_poll();
  show(key);
  poll_through_a_clock_check();
}

const PageDescriptor &built_in_page(const char *key) {
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    if (std::strcmp(kBuiltinPages[i].key, key) == 0) {
      return kBuiltinPages[i];
    }
  }
  TEST_FAIL_MESSAGE("no such built-in page");
  return kBuiltinPages[0];
}

const char *orientation_name(int portrait) {
  return portrait ? "portrait" : "landscape";
}

}  // namespace

// BEHAVIOR: PAGE-018
static void test_radio_and_system_cards_tile_the_content_area_in_both_orientations(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  fake_systemcore_diag_set_faults("none");
  const char *const keys[] = {"Radio", "System"};
  for (int portrait = 0; portrait < 2; ++portrait) {
    const int32_t width = portrait ? kScreenHeight : kScreenWidth;
    const int32_t height = portrait ? kScreenWidth : kScreenHeight;
    for (const char *key : keys) {
      const PageDescriptor &page = built_in_page(key);
      show_polled(key, portrait != 0);
      const std::vector<Card> cards = cards_on_screen(page);
      char message[200];

      int32_t left = cards[0].area.x1;
      int32_t right = cards[0].area.x2;
      int32_t top = cards[0].area.y1;
      int32_t bottom = cards[0].area.y2;
      for (size_t a = 0; a < cards.size(); ++a) {
        left = std::min(left, cards[a].area.x1);
        right = std::max(right, cards[a].area.x2);
        top = std::min(top, cards[a].area.y1);
        bottom = std::max(bottom, cards[a].area.y2);
        for (size_t b = a + 1; b < cards.size(); ++b) {
          std::snprintf(message, sizeof(message), "%s (%s): cards %u and %u overlap", key,
                        orientation_name(portrait), static_cast<unsigned>(a),
                        static_cast<unsigned>(b));
          TEST_ASSERT_FALSE_MESSAGE(areas_overlap(cards[a].area, cards[b].area), message);
        }
      }

      // The grid fills the whole safe area: the cards' bounding box is the screen
      // less the inset on every side (the burn-in shift moves it a pixel or two,
      // not its size).
      std::snprintf(message, sizeof(message), "%s (%s): cards span x %d..%d y %d..%d of %dx%d", key,
                    orientation_name(portrait), static_cast<int>(left), static_cast<int>(right),
                    static_cast<int>(top), static_cast<int>(bottom), static_cast<int>(width),
                    static_cast<int>(height));
      TEST_ASSERT_EQUAL_INT_MESSAGE(width - 2 * PAGE_MANAGER_SAFE_AREA_INSET_PX, right - left + 1,
                                    message);
      TEST_ASSERT_EQUAL_INT_MESSAGE(height - 2 * PAGE_MANAGER_SAFE_AREA_INSET_PX, bottom - top + 1,
                                    message);
    }
  }
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show_disconnected();
}

// BEHAVIOR: PAGE-018
static void test_radio_and_system_values_are_right_aligned_and_ordinary_ones_are_not_truncated(
    void) {
  fake_systemcore_diag_set_faults("none");
  // The SSID gets 5 of its row's 8 columns in landscape so a typical name
  // ("FRC-TEAM-test" here) is shown in full, though a 32-character one would still end
  // in "...". The System page's two long values (OS, Faults) wrap instead, and are
  // checked in full by test_every_system_value_is_shown_in_full_in_both_orientations.
  const char *const keys[] = {"Radio", "System"};
  for (int portrait = 0; portrait < 2; ++portrait) {
    for (const char *key : keys) {
      const PageDescriptor &page = built_in_page(key);
      show_polled(key, portrait != 0);
      const std::vector<Card> cards = cards_on_screen(page);
      for (size_t i = 0; i < cards.size(); ++i) {
        if (cards[i].value == nullptr) {
          continue;
        }
        const char *label = page.widgets[i].label;
        char message[200];
        std::snprintf(message, sizeof(message), "%s/%s (%s)", key, label,
                      orientation_name(portrait));

        lv_area_t value_area;
        lv_obj_get_coords(cards[i].value, &value_area);
        const int32_t inner_right =
            cards[i].area.x2 - lv_obj_get_style_pad_right(cards[i].root, LV_PART_MAIN);
        // The value label grows to fill the row, so it ends at the card's inner
        // edge, and its text is right-justified within it.
        TEST_ASSERT_INT32_WITHIN_MESSAGE(1, inner_right, value_area.x2, message);
        TEST_ASSERT_EQUAL_INT_MESSAGE(LV_TEXT_ALIGN_RIGHT,
                                      lv_obj_get_style_text_align(cards[i].value, LV_PART_MAIN),
                                      message);
        // One line, never two (a taller value would push the row out of its cell),
        // except in a row that is allowed to wrap.
        if (!page.widgets[i].wrap_value) {
          TEST_ASSERT_EQUAL_INT_MESSAGE(1, label_lines(cards[i].value), message);
        }
        // The key and the value do not overlap.
        lv_area_t key_area;
        lv_obj_get_coords(cards[i].key, &key_area);
        TEST_ASSERT_TRUE_MESSAGE(key_area.x2 <= value_area.x1, message);
        std::snprintf(message, sizeof(message), "%s/%s (%s): value is truncated: '%s'", key, label,
                      orientation_name(portrait), lv_label_get_text(cards[i].value));
        TEST_ASSERT_NULL_MESSAGE(std::strstr(lv_label_get_text(cards[i].value), "..."), message);
      }
    }
  }
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show_disconnected();
}

// The pinned question: does a `diagnostics` page with 8 rows (the
// manager's maximum, PAGE_MAX_WIDGETS and PAGE_MANAGER_MAX_GRID_ROWS) still
// hang the board? The shipped page has 7. This builds one with the shipped
// page's exact widget shape (compact wrapping local rows, the same providers
// plus the board's orientation provider as the 8th) in both orientations,
// over and over, and checks the LVGL pool neither runs out nor leaks.
// BEHAVIOR: PERF-004
static void test_a_diagnostics_shaped_page_at_the_row_maximum_builds_repeatedly_without_leaking(
    void) {
  static_assert(PAGE_MAX_WIDGETS >= PAGE_MANAGER_MAX_GRID_ROWS && PAGE_MANAGER_MAX_GRID_ROWS == 8,
                "this test is the row-maximum case; update it with the limits");
  using Provider = bool (*)(char *, size_t);
  static const struct {
    const char *label;
    Provider provider;
  } kRows[PAGE_MANAGER_MAX_GRID_ROWS] = {
      {"RP USB IP", diagnostics_provide_usb_ip},
      {"NT4 Status", diagnostics_provide_nt4_status},
      {"NT4 Diagnostics", diagnostics_provide_nt4_diagnostics},
      {"Network", diagnostics_provide_network_diag},
      {"Firmware", diagnostics_provide_firmware_version},
      {"Uptime", diagnostics_provide_uptime},
      {"Alerts Status", diagnostics_provide_alerts_status},
      {"Orientation", diagnostics_provide_orientation},
  };
  static WidgetDescriptor widgets[PAGE_MANAGER_MAX_GRID_ROWS];
  static GridCell portrait_cells[PAGE_MANAGER_MAX_GRID_ROWS];
  for (uint8_t i = 0; i < PAGE_MANAGER_MAX_GRID_ROWS; ++i) {
    widgets[i] = {nullptr,
                  kRows[i].label,
                  WidgetType::kLocalKeyValue,
                  0,
                  i,
                  1,
                  1,
                  kRows[i].provider,
                  nullptr,
                  0.0,
                  100.0,
                  nullptr,
                  /*wrap_value=*/true,
                  /*compact_text=*/true};
    portrait_cells[i] = {0, i, 1, 1};
  }
  static const PageDescriptor pages[] = {
      {"diag8", 1, PAGE_MANAGER_MAX_GRID_ROWS, widgets, PAGE_MANAGER_MAX_GRID_ROWS, 1,
       PAGE_MANAGER_MAX_GRID_ROWS, portrait_cells},
  };
  page_manager_register_custom_pages(pages, 1);
  fake_diagnostics_set_worst_case(true);

  lv_mem_monitor_t before;
  lv_mem_monitor(&before);
  size_t lowest_free = before.free_size;
  for (int round = 0; round < 25; ++round) {
    for (int portrait = 0; portrait < 2; ++portrait) {
      show_polled("diag8", portrait != 0);
      lv_obj_update_layout(lv_screen_active());
      TEST_ASSERT_EQUAL_UINT32(PAGE_MANAGER_MAX_GRID_ROWS,
                               lv_obj_get_child_count(page_container()));
      lv_mem_monitor_t during;
      lv_mem_monitor(&during);
      if (during.free_size < lowest_free)
        lowest_free = during.free_size;
      if (round == 0) {
        assert_heap_healthy(portrait ? "diag8 portrait" : "diag8 landscape");
      }
    }
    show_disconnected();  // leave: tears the 8 widgets down again
  }
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show_disconnected();
  fake_diagnostics_set_worst_case(false);
  page_manager_register_custom_pages(nullptr, 0);

  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  std::printf("[heap] diag8: free before=%zu lowest while shown=%zu after 25 rounds=%zu\n",
              before.free_size, lowest_free, after.free_size);
  // The page's own worst case never leaves the pool nearly empty ...
  TEST_ASSERT_TRUE_MESSAGE(lowest_free > before.free_size / 4,
                           "the 8-row page used over 3/4 of the free LVGL pool");
  // ... and building and tearing it down 50 times leaves no net growth.
  TEST_ASSERT_TRUE_MESSAGE(after.free_size + 256 >= before.free_size,
                           "the 8-row page leaked LVGL memory across rebuilds");
}

// BEHAVIOR: PAGE-018
static void test_the_worst_case_fault_list_fits_its_card_in_both_orientations(void) {
  const char *worst = "Brownout, IO, RSL, USB, Display, IMU";
  fake_systemcore_diag_set_faults(worst);
  const PageDescriptor &page = built_in_page("System");
  size_t faults_index = page.widget_count;
  for (size_t i = 0; i < page.widget_count; ++i) {
    if (std::strcmp(page.widgets[i].label, "Faults") == 0) {
      faults_index = i;
    }
  }
  TEST_ASSERT_TRUE(faults_index < page.widget_count);

  for (int portrait = 0; portrait < 2; ++portrait) {
    show_polled("System", portrait != 0);
    const std::vector<Card> cards = cards_on_screen(page);
    const Card &faults = cards[faults_index];
    char message[200];

    // Every fault name is shown in full (nothing was cut to "...") ...
    std::snprintf(message, sizeof(message), "%s: faults read '%s'", orientation_name(portrait),
                  lv_label_get_text(faults.value));
    TEST_ASSERT_EQUAL_STRING_MESSAGE(worst, lv_label_get_text(faults.value), message);
    // ... on as many lines as the width needs (portrait's narrower card takes three) ...
    const int32_t lines = label_lines(faults.value);
    std::snprintf(message, sizeof(message), "%s: faults take %d lines", orientation_name(portrait),
                  static_cast<int>(lines));
    TEST_ASSERT_TRUE_MESSAGE(lines >= 1 && lines <= 3, message);
    // ... all of which stay inside the card.
    lv_area_t value_area;
    lv_obj_get_coords(faults.value, &value_area);
    const int32_t inner_top = faults.area.y1 + lv_obj_get_style_pad_top(faults.root, LV_PART_MAIN);
    const int32_t inner_bottom =
        faults.area.y2 - lv_obj_get_style_pad_bottom(faults.root, LV_PART_MAIN);
    std::snprintf(message, sizeof(message), "%s: faults text y %d..%d, card inner y %d..%d",
                  orientation_name(portrait), static_cast<int>(value_area.y1),
                  static_cast<int>(value_area.y2), static_cast<int>(inner_top),
                  static_cast<int>(inner_bottom));
    TEST_ASSERT_TRUE_MESSAGE(value_area.y1 >= inner_top && value_area.y2 <= inner_bottom, message);
    TEST_ASSERT_TRUE_MESSAGE(value_area.x2 <= faults.area.x2, message);
  }
  fake_systemcore_diag_set_faults("none");
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show_disconnected();
}

// The System page's real values, longest plausible ones: the OS image name is the
// critical one (it names the variant, "limelightosr" vs "limelightos", and the
// release) and must never end in "...".
// BEHAVIOR: PAGE-018
static void test_every_system_value_is_shown_in_full_in_both_orientations(void) {
  const char *const worst_faults = "Brownout, IO, RSL, USB, Display, IMU";
  const char *const osvers[] = {"limelightosr-2027.0.0-alpha14", "limelightosr-2027.0.0-beta1-rc2"};
  const PageDescriptor &page = built_in_page("System");
  const int32_t inset = kPageBezelClearancePx;
  for (const char *osver : osvers) {
    for (const char *faults : {"none", worst_faults}) {
      fake_systemcore_diag_set_osver(osver);
      // The longer OS name goes with the CPU and Temp cards at their widest.
      if (osver == osvers[1]) {
        fake_systemcore_diag_set_cpu_and_temp("99.9%",
                                              "100.0\xC2\xB0"
                                              "C");
      } else {
        fake_systemcore_diag_set_cpu_and_temp("20.9%",
                                              "45.0\xC2\xB0"
                                              "C");
      }
      fake_systemcore_diag_set_faults(faults);
      for (int portrait = 0; portrait < 2; ++portrait) {
        const int32_t width = portrait ? kScreenHeight : kScreenWidth;
        const int32_t height = portrait ? kScreenWidth : kScreenHeight;
        show_polled("System", portrait != 0);
        const std::vector<Card> cards = cards_on_screen(page);
        for (size_t i = 0; i < cards.size(); ++i) {
          const char *label = page.widgets[i].label;
          lv_obj_t *value = cards[i].value;
          const char *text = lv_label_get_text(value);
          char message[300];
          // The label's own text may already be cut short; measure what the provider says.
          char full_text[128] = {};
          TEST_ASSERT_TRUE(page.widgets[i].provider(full_text, sizeof(full_text)));

          lv_area_t area;
          lv_obj_get_coords(value, &area);
          const lv_font_t *font = lv_obj_get_style_text_font(value, LV_PART_MAIN);
          const int32_t letter = lv_obj_get_style_text_letter_space(value, LV_PART_MAIN);
          const int32_t line = lv_obj_get_style_text_line_space(value, LV_PART_MAIN);
          lv_point_t one_line;
          lv_text_get_size(&one_line, full_text, font, letter, line, LV_COORD_MAX,
                           LV_TEXT_FLAG_NONE);
          lv_point_t wrapped;
          lv_text_get_size(&wrapped, full_text, font, letter, line, lv_obj_get_width(value),
                           LV_TEXT_FLAG_NONE);
          std::printf(
              "[system] %s %-11s %-9s '%s': needs %3d px, has %3d px (wrapped height %d, has %d)\n",
              orientation_name(portrait), label, std::strcmp(label, "OS") == 0 ? osver : "", text,
              static_cast<int>(one_line.x), static_cast<int>(lv_obj_get_width(value)),
              static_cast<int>(wrapped.y), static_cast<int>(lv_obj_get_height(value)));

          // Nothing was replaced by "...".
          std::snprintf(message, sizeof(message), "System/%s (%s): '%s' is truncated", label,
                        orientation_name(portrait), text);
          TEST_ASSERT_NULL_MESSAGE(std::strstr(text, "..."), message);
          // The text fits the label: on one line, or on the lines the label is tall enough for.
          std::snprintf(
              message, sizeof(message),
              "System/%s (%s): '%s' needs %d px of width on one line but its label has %d", label,
              orientation_name(portrait), text, static_cast<int>(one_line.x),
              static_cast<int>(lv_obj_get_width(value)));
          if (!page.widgets[i].wrap_value) {
            TEST_ASSERT_TRUE_MESSAGE(one_line.x <= lv_obj_get_width(value), message);
          }
          std::snprintf(message, sizeof(message),
                        "System/%s (%s): '%s' needs %d px of height but its label has %d", label,
                        orientation_name(portrait), text, static_cast<int>(wrapped.y),
                        static_cast<int>(lv_obj_get_height(value)));
          TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_height(value) >= wrapped.y, message);
          // The label, and its card, stay inside the safe area.
          std::snprintf(message, sizeof(message),
                        "System/%s (%s): text x %d..%d y %d..%d, card x %d..%d y %d..%d", label,
                        orientation_name(portrait), static_cast<int>(area.x1),
                        static_cast<int>(area.x2), static_cast<int>(area.y1),
                        static_cast<int>(area.y2), static_cast<int>(cards[i].area.x1),
                        static_cast<int>(cards[i].area.x2), static_cast<int>(cards[i].area.y1),
                        static_cast<int>(cards[i].area.y2));
          TEST_ASSERT_TRUE_MESSAGE(area.y1 >= cards[i].area.y1 && area.y2 <= cards[i].area.y2,
                                   message);
          TEST_ASSERT_TRUE_MESSAGE(area.x2 <= cards[i].area.x2, message);
          lv_area_t key_area;
          lv_obj_get_coords(cards[i].key, &key_area);
          TEST_ASSERT_TRUE_MESSAGE(key_area.x2 <= area.x1, message);
          TEST_ASSERT_TRUE_MESSAGE(area.x1 >= inset && area.x2 <= width - 1 - inset, message);
          TEST_ASSERT_TRUE_MESSAGE(area.y1 >= inset && area.y2 <= height - 1 - inset, message);
        }
      }
    }
  }
  fake_systemcore_diag_set_osver("limelightosr-2027.0.0-alpha14");
  fake_systemcore_diag_set_cpu_and_temp("8.5%",
                                        "59.0\xC2\xB0"
                                        "C");
  fake_systemcore_diag_set_faults("none");
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show_disconnected();
}

// BEHAVIOR: PAGE-021
static void test_the_diagnostics_page_shows_its_longest_values_in_full_in_both_orientations(void) {
  SKIP_KNOWN_COMPACT_FAILURE(COMPACT_DIAGNOSTICS_LAYOUT_LANDED);
  fake_diagnostics_set_worst_case(true);
  const PageDescriptor &page = built_in_page("diagnostics");
  for (int portrait = 0; portrait < 2; ++portrait) {
    show_polled("diagnostics", portrait != 0);
    const int32_t width = portrait ? kScreenHeight : kScreenWidth;
    const int32_t height = portrait ? kScreenWidth : kScreenHeight;
    const std::vector<Card> cards = cards_on_screen(page);
    for (size_t i = 0; i < cards.size(); ++i) {
      const char *label = page.widgets[i].label;
      char message[300];
      std::snprintf(message, sizeof(message), "diagnostics/%s (%s)", label,
                    orientation_name(portrait));
      TEST_ASSERT_NOT_NULL_MESSAGE(cards[i].value, message);
      lv_obj_t *value = cards[i].value;
      const char *text = lv_label_get_text(value);

      // Nothing is replaced by "..." (a row that cannot show its value ends in them).
      std::snprintf(message, sizeof(message), "diagnostics/%s (%s): '%s' is truncated", label,
                    orientation_name(portrait), text);
      TEST_ASSERT_NULL_MESSAGE(std::strstr(text, "..."), message);

      // The label is tall enough for every line its text needs at the width it was given ...
      lv_area_t area;
      lv_obj_get_coords(value, &area);
      const lv_font_t *font = lv_obj_get_style_text_font(value, LV_PART_MAIN);
      lv_point_t needed;
      lv_text_get_size(&needed, text, font, lv_obj_get_style_text_letter_space(value, LV_PART_MAIN),
                       lv_obj_get_style_text_line_space(value, LV_PART_MAIN),
                       lv_obj_get_width(value), LV_TEXT_FLAG_NONE);
      std::snprintf(message, sizeof(message),
                    "diagnostics/%s (%s): '%s' needs %d px of height but its label has %d", label,
                    orientation_name(portrait), text, static_cast<int>(needed.y),
                    static_cast<int>(lv_obj_get_height(value)));
      TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_height(value) >= needed.y, message);

      // ... and the whole label, key included, stays inside its card and the safe area.
      const int32_t inset = kPageBezelClearancePx;
      std::snprintf(message, sizeof(message),
                    "diagnostics/%s (%s): text x %d..%d y %d..%d, card x %d..%d y %d..%d", label,
                    orientation_name(portrait), static_cast<int>(area.x1),
                    static_cast<int>(area.x2), static_cast<int>(area.y1), static_cast<int>(area.y2),
                    static_cast<int>(cards[i].area.x1), static_cast<int>(cards[i].area.x2),
                    static_cast<int>(cards[i].area.y1), static_cast<int>(cards[i].area.y2));
      TEST_ASSERT_TRUE_MESSAGE(area.y1 >= cards[i].area.y1 && area.y2 <= cards[i].area.y2, message);
      TEST_ASSERT_TRUE_MESSAGE(area.x2 <= cards[i].area.x2, message);
      lv_area_t key_area;
      lv_obj_get_coords(cards[i].key, &key_area);
      TEST_ASSERT_TRUE_MESSAGE(key_area.x2 <= area.x1, message);
      TEST_ASSERT_TRUE_MESSAGE(area.x1 >= inset && area.x2 <= width - 1 - inset, message);
      TEST_ASSERT_TRUE_MESSAGE(area.y1 >= inset && area.y2 <= height - 1 - inset, message);
    }
  }
  fake_diagnostics_set_worst_case(false);
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show_disconnected();
}

// --- Swipes must not drag the page ---------------------------------------------------
// The real touch driver registers an LVGL pointer input device, so a finger drag
// is seen by LVGL as well as by the gesture classifier. If anything on the page's
// path to the screen is scrollable and has even a pixel of overflow, LVGL drags
// the whole page with the finger and bounces it back on release. (The burn-in
// pixel shift once did exactly that: it moves the page container up to 2 px past
// its parent, which is overflow.) A swipe must only ever be a gesture.
// These tests drive a scripted pointer the same way.

namespace {

bool g_pointer_down = false;
int32_t g_pointer_x = 0;
int32_t g_pointer_y = 0;

// Like the real touch driver, a test can leave the point unset on release (LVGL then keeps the last
// pressed point); by default the point is always set.
bool g_pointer_sets_point_on_release = true;

void scripted_pointer_read(lv_indev_t *, lv_indev_data_t *data) {
  if (g_pointer_down || g_pointer_sets_point_on_release) {
    data->point.x = g_pointer_x;
    data->point.y = g_pointer_y;
  }
  data->state = g_pointer_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

lv_indev_t *scripted_pointer() {
  static lv_indev_t *indev = nullptr;
  if (indev == nullptr) {
    indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, scripted_pointer_read);
  }
  return indev;
}

// Lets LVGL's input timer (30 ms), scrolling and animations run for `ms`.
void run_lvgl(uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 10) {
    g_tick_skew_ms += 10;
    lv_timer_handler();
  }
}

int32_t abs32(int32_t v) {
  return v < 0 ? -v : v;
}

// How far the page has been dragged: how much scrolling any object between the
// page's first widget and the screen has (including the screen), and how far the
// page container's first widget has moved from where it started.
struct PageDrag {
  int32_t scroll;
  int32_t moved;
};

PageDrag measure(lv_obj_t *first_widget, const lv_area_t &rest) {
  PageDrag drag{0, 0};
  for (lv_obj_t *o = lv_obj_get_parent(first_widget); o != nullptr; o = lv_obj_get_parent(o)) {
    drag.scroll += abs32(lv_obj_get_scroll_x(o)) + abs32(lv_obj_get_scroll_y(o));
  }
  lv_area_t now;
  lv_obj_get_coords(first_widget, &now);
  drag.moved = abs32(now.x1 - rest.x1) + abs32(now.y1 - rest.y1);
  return drag;
}

// Drags from (x0,y0) to (x1,y1) in `steps` 30 ms moves, lets go and lets any
// spring-back run. Returns the largest drag seen at any moment.
PageDrag swipe(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int steps = 6) {
  scripted_pointer();
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *first_widget = lv_obj_get_child(page_container(), 0);
  lv_area_t rest;
  lv_obj_get_coords(first_widget, &rest);
  PageDrag worst{0, 0};
  auto sample = [&]() {
    lv_obj_update_layout(lv_screen_active());
    const PageDrag now = measure(first_widget, rest);
    worst.scroll = now.scroll > worst.scroll ? now.scroll : worst.scroll;
    worst.moved = now.moved > worst.moved ? now.moved : worst.moved;
  };

  g_pointer_down = true;
  g_pointer_x = x0;
  g_pointer_y = y0;
  run_lvgl(40);
  for (int i = 1; i <= steps; ++i) {
    g_pointer_x = x0 + (x1 - x0) * i / steps;
    g_pointer_y = y0 + (y1 - y0) * i / steps;
    run_lvgl(30);
    sample();
  }
  g_pointer_down = false;
  run_lvgl(60);
  sample();
  run_lvgl(400);
  sample();
  return worst;
}

// The four swipe directions, scaled to the current display.
struct Direction {
  const char *name;
  float x0, y0, x1, y1;  // fractions of the display
};
const Direction kDirections[] = {
    {"left (next page)", 0.85f, 0.5f, 0.15f, 0.5f},
    {"right (previous page)", 0.15f, 0.5f, 0.85f, 0.5f},
    {"up (next tier)", 0.5f, 0.85f, 0.5f, 0.15f},
    {"down (previous tier)", 0.5f, 0.15f, 0.5f, 0.85f},
};

// Swipes every direction on the page now showing, at the current shift position.
void assert_swipes_do_not_drag(const char *page, const char *orientation, int step) {
  lv_display_t *display = lv_display_get_default();
  const int32_t w = lv_display_get_horizontal_resolution(display);
  const int32_t h = lv_display_get_vertical_resolution(display);
  for (const Direction &d : kDirections) {
    const PageDrag drag = swipe(static_cast<int32_t>(d.x0 * static_cast<float>(w)),
                                static_cast<int32_t>(d.y0 * static_cast<float>(h)),
                                static_cast<int32_t>(d.x1 * static_cast<float>(w)),
                                static_cast<int32_t>(d.y1 * static_cast<float>(h)));
    char message[160];
    std::snprintf(message, sizeof(message),
                  "%s (%s, shift step %d): swiping %s dragged the page (scroll %d, moved %d px)",
                  page, orientation, step, d.name, static_cast<int>(drag.scroll),
                  static_cast<int>(drag.moved));
    TEST_ASSERT_TRUE_MESSAGE(drag.scroll == 0 && drag.moved == 0, message);
  }
}

}  // namespace

// BEHAVIOR: PAGE-014
static void test_swiping_never_drags_any_page_at_any_shift_position(void) {
  lv_display_t *display = lv_display_get_default();
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);

  for (int portrait = 0; portrait < 2; ++portrait) {
    lv_display_set_rotation(display, portrait ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
    page_manager_poll();
    for (size_t p = 0; p < kBuiltinPageCount; ++p) {
      const char *key = kBuiltinPages[p].key;
      show(key);
      // Every step of the burn-in orbit: the page sits at a different offset in
      // each, and the offset is what gives it overflow.
      for (uint32_t step = 0; step < kPixelShiftStepCount; ++step) {
        g_tick_skew_ms += kPixelShiftIntervalMs;
        poll_through_a_clock_check();
        assert_swipes_do_not_drag(key, portrait ? "portrait" : "landscape", static_cast<int>(step));
      }
    }
  }
  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  show_disconnected();
}

// --- Swipe animation ----------------------------------------------------------------
// A swipe that changes the page slides the new page in from the side the swipe is
// heading toward (pages/page_transition.h). These drive the real page manager and
// LVGL's animation engine. The page container's offset from its resting place
// (where the burn-in shift puts it) is the thing that moves.

namespace {

using SwipeDir = page_transition::Direction;
using page_transition::kDurationMs;

struct Slide {
  int32_t start_dx, start_dy;  // offset from rest the moment the page appears
  int32_t mid_dx, mid_dy;      // offset from rest 100 ms in
};

// Swipes to `key` in `direction` and records how the new page moves. Measured
// against the resting place the previous page had, and checked to end there; if
// the burn-in shift happened to step meanwhile (it can, on a long test) the
// measurement is simply taken again.
Slide measure_slide(const char *key, SwipeDir direction) {
  for (int attempt = 0; attempt < 4; ++attempt) {
    run_lvgl(kDurationMs + 100);  // let any earlier slide finish
    lv_obj_t *before = page_container();
    const int32_t base_x = shift_x(before);
    const int32_t base_y = shift_y(before);

    page_manager_request_page(key, direction);
    show(key);
    lv_obj_t *page = page_container();
    Slide slide{};
    slide.start_dx = shift_x(page) - base_x;
    slide.start_dy = shift_y(page) - base_y;
    run_lvgl(100);
    slide.mid_dx = shift_x(page) - base_x;
    slide.mid_dy = shift_y(page) - base_y;
    run_lvgl(kDurationMs + 200);

    if (shift_x(page) == base_x && shift_y(page) == base_y) {
      return slide;
    }
  }
  TEST_FAIL_MESSAGE("the page did not come to rest where the burn-in shift puts it");
  return {};
}

// How far the page now showing is from the resting place of the one before it,
// right after a switch with no swipe involved.
int32_t offset_right_after_switch(const char *key) {
  run_lvgl(kDurationMs + 100);
  lv_obj_t *before = page_container();
  const int32_t base_x = shift_x(before);
  const int32_t base_y = shift_y(before);
  show(key);
  lv_obj_t *page = page_container();
  const int32_t dx = shift_x(page) - base_x;
  const int32_t dy = shift_y(page) - base_y;
  return (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
}

}  // namespace

// BEHAVIOR: PAGE-015
static void test_a_left_swipe_slides_the_new_page_in_from_the_right(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  const Slide slide = measure_slide("Swerve", SwipeDir::kLeft);
  TEST_ASSERT_EQUAL_INT32(page_transition::kHorizontalDistancePx, slide.start_dx);
  TEST_ASSERT_EQUAL_INT32(0, slide.start_dy);
  // Partway in it has moved left (toward rest) but not arrived.
  TEST_ASSERT_TRUE(slide.mid_dx > 0 && slide.mid_dx < slide.start_dx);
  TEST_ASSERT_EQUAL_INT32(0, slide.mid_dy);
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_a_right_swipe_slides_the_new_page_in_from_the_left(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("Swerve");
  const Slide slide = measure_slide("FMS", SwipeDir::kRight);
  TEST_ASSERT_EQUAL_INT32(-page_transition::kHorizontalDistancePx, slide.start_dx);
  TEST_ASSERT_EQUAL_INT32(0, slide.start_dy);
  TEST_ASSERT_TRUE(slide.mid_dx < 0 && slide.mid_dx > slide.start_dx);
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_left_and_right_swipes_are_mirror_images_on_the_real_page_manager(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  const Slide left = measure_slide("Swerve", SwipeDir::kLeft);
  const Slide right = measure_slide("FMS", SwipeDir::kRight);
  TEST_ASSERT_EQUAL_INT32(-left.start_dx, right.start_dx);
  // Partway in. The tick is the real clock plus a skew, so a slow machine spends a few
  // extra milliseconds before the sample; allow for that, but a swipe that did not
  // mirror would be off by the whole distance.
  TEST_ASSERT_INT32_WITHIN(page_transition::kHorizontalDistancePx / 4, -left.mid_dx, right.mid_dx);
  TEST_ASSERT_TRUE(left.mid_dx != 0 && right.mid_dx != 0);
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_vertical_swipes_slide_in_from_below_and_above(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  const Slide up = measure_slide("Swerve", SwipeDir::kUp);
  TEST_ASSERT_EQUAL_INT32(page_transition::kVerticalDistancePx, up.start_dy);
  TEST_ASSERT_EQUAL_INT32(0, up.start_dx);
  const Slide down = measure_slide("FMS", SwipeDir::kDown);
  TEST_ASSERT_EQUAL_INT32(-page_transition::kVerticalDistancePx, down.start_dy);
  TEST_ASSERT_EQUAL_INT32(0, down.start_dx);
  TEST_ASSERT_INT32_WITHIN(page_transition::kVerticalDistancePx / 4, -up.mid_dy, down.mid_dy);
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_a_page_change_that_is_not_a_swipe_is_instant(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  // Robot code selecting a page, a reconnect, a fallback: no swipe hint.
  TEST_ASSERT_EQUAL_INT32(0, offset_right_after_switch("Swerve"));
  TEST_ASSERT_EQUAL_INT32(0, offset_right_after_switch("FMS"));
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_a_swipe_hint_is_spent_by_the_page_change_it_caused(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  const Slide slide = measure_slide("Swerve", SwipeDir::kLeft);
  TEST_ASSERT_TRUE(slide.start_dx != 0);
  // The next change has no new swipe behind it, so it must not reuse the old one.
  TEST_ASSERT_EQUAL_INT32(0, offset_right_after_switch("FMS"));
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_a_stale_swipe_hint_is_ignored(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  run_lvgl(kDurationMs + 100);
  page_manager_request_page("Swerve", SwipeDir::kLeft);
  g_tick_skew_ms += page_transition::kHintValidMs + 50;  // the page change never came
  lv_obj_t *before = page_container();
  const int32_t base_x = shift_x(before);
  show("Swerve");
  TEST_ASSERT_EQUAL_INT32(base_x, shift_x(page_container()));
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_a_camera_page_does_not_animate(void) {
  // Its frames are drawn past LVGL, so there is nothing for a slide to move.
  static WidgetDescriptor widgets[] = {
      {"/Limelight/Cameras/SlideCam/StreamURL", "SlideCam", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor cameras[] = {{"Cam:SlideCam", 1, 1, widgets, 1}};
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(cameras, 1);
  show("FMS");
  run_lvgl(kDurationMs + 100);
  lv_obj_t *before = page_container();
  const int32_t base_x = shift_x(before);
  page_manager_request_page("Cam:SlideCam", SwipeDir::kUp);
  show("Cam:SlideCam");
  TEST_ASSERT_EQUAL_INT32(base_x, shift_x(page_container()));
  show_disconnected();
  page_manager_register_camera_pages(nullptr, 0);
}

// BEHAVIOR: PAGE-015
static void test_swiping_again_mid_slide_restarts_cleanly_and_leaves_nothing_running(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  run_lvgl(kDurationMs + 100);
  const int32_t base_x = shift_x(page_container());
  const int32_t base_y = shift_y(page_container());

  page_manager_request_page("Swerve", SwipeDir::kLeft);
  show("Swerve");
  run_lvgl(60);  // mid-slide
  page_manager_request_page("FMS", SwipeDir::kRight);
  show("FMS");
  page_manager_request_page("Swerve", SwipeDir::kLeft);
  show("Swerve");
  run_lvgl(kDurationMs + 300);

  // However it was interrupted, the page ends where the shift puts it and no
  // animation is left running against a deleted page.
  TEST_ASSERT_EQUAL_INT32(base_x, shift_x(page_container()));
  TEST_ASSERT_EQUAL_INT32(base_y, shift_y(page_container()));
  TEST_ASSERT_EQUAL_UINT32(0, lv_anim_count_running());
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_every_built_in_page_comes_to_rest_after_a_swipe_in_every_direction(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  const SwipeDir directions[] = {SwipeDir::kLeft, SwipeDir::kRight, SwipeDir::kUp, SwipeDir::kDown};
  for (size_t p = 0; p < kBuiltinPageCount; ++p) {
    const char *key = kBuiltinPages[p].key;
    // "diagnostics" and "Connecting" are not swipe targets: nothing slides onto them.
    if (std::strcmp(key, "diagnostics") == 0 || std::strcmp(key, "Connecting") == 0 ||
        std::strcmp(key, "FMS") == 0) {
      continue;
    }
    for (SwipeDir d : directions) {
      measure_slide(key, d);  // fails the test itself if the page doesn't end at rest
      show("FMS");
    }
  }
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_the_field_page_slides_in_like_every_other_page(void) {
  // The map is converted to the exact size it is drawn at (PAGE-016), so LVGL does not
  // re-scale it on every frame and the page slides in all four directions like the rest.
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  const SwipeDir directions[] = {SwipeDir::kLeft, SwipeDir::kRight, SwipeDir::kUp, SwipeDir::kDown};
  for (SwipeDir d : directions) {
    const Slide slide = measure_slide("Field", d);
    const page_transition::Offset want = page_transition::start_offset(d);
    TEST_ASSERT_EQUAL_INT32(want.dx, slide.start_dx);
    TEST_ASSERT_EQUAL_INT32(want.dy, slide.start_dy);
    show("FMS");
  }
  show_disconnected();
}

// BEHAVIOR: PAGE-015
static void test_only_a_page_drawn_outside_lvgl_cannot_slide(void) {
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    TEST_ASSERT_TRUE_MESSAGE(page_can_slide_in(&kBuiltinPages[i]), kBuiltinPages[i].key);
  }
  static WidgetDescriptor widgets[] = {
      {"/Canary/Cameras/NoSlide/StreamURL", "NoSlide", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor camera_page = {"Cam:NoSlide", 1, 1, widgets, 1};
  TEST_ASSERT_FALSE(page_can_slide_in(&camera_page));
}

// --- The Field map is drawn without scaling -------------------------------------------
// A small image LVGL stretched to the screen in software on every redraw would make the
// Field page's swipe slide choppy, so the asset is converted to the exact size the page
// draws it at (scripts/convert-field-image.py) and drawing is a plain copy. This guards that: if the page's content size changes
// (a different safe-area inset, a different panel), the image size no longer matches
// and the test says to regenerate it.

// BEHAVIOR: PAGE-016
static void test_the_field_map_is_drawn_at_its_native_size_so_nothing_is_scaled(void) {
  SKIP_KNOWN_COMPACT_FAILURE(COMPACT_FIELD_MAP_ASSET_LANDED);
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("Field");
  lv_obj_update_layout(lv_screen_active());

  // The page's only widget is the field; its first child is the map image.
  lv_obj_t *field_root = lv_obj_get_child(page_container(), 0);
  TEST_ASSERT_NOT_NULL(field_root);
  lv_obj_t *image = lv_obj_get_child(field_root, 0);
  TEST_ASSERT_NOT_NULL(image);
  TEST_ASSERT_TRUE(lv_obj_check_type(image, &lv_image_class));

  char message[256];
  std::snprintf(
      message, sizeof(message),
      "the map is drawn at %d x %d but the asset is %d x %d, so LVGL scales it every frame; "
      "regenerate it: python scripts/convert-field-image.py --width <page content width>",
      static_cast<int>(lv_obj_get_width(image)), static_cast<int>(lv_obj_get_height(image)),
      static_cast<int>(field26_image.header.w), static_cast<int>(field26_image.header.h));
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(field26_image.header.w),
                                static_cast<int>(lv_obj_get_width(image)), message);
  TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(field26_image.header.h),
                                static_cast<int>(lv_obj_get_height(image)), message);

  // And LVGL agrees it needs no transform: a scale of 256 is 1.0.
  TEST_ASSERT_EQUAL_INT(256, lv_image_get_scale(image));
  show_disconnected();
}

// BEHAVIOR: PAGE-016
static void test_the_field_map_asset_fits_inside_the_page_and_keeps_its_aspect(void) {
  SKIP_KNOWN_COMPACT_FAILURE(COMPACT_FIELD_MAP_ASSET_LANDED);
  // The asset must not be larger than the page's content area (it would be
  // scaled down), and must keep the source field's shape (3508 x 1814).
  const double source_aspect = 3508.0 / 1814.0;
  const double asset_aspect =
      static_cast<double>(field26_image.header.w) / static_cast<double>(field26_image.header.h);
  TEST_ASSERT_DOUBLE_WITHIN(0.01, source_aspect, asset_aspect);
  TEST_ASSERT_TRUE(field26_image.header.w <=
                   static_cast<uint32_t>(kScreenWidth - 2 * PAGE_MANAGER_SAFE_AREA_INSET_PX));
  TEST_ASSERT_TRUE(field26_image.header.h <=
                   static_cast<uint32_t>(kScreenHeight - 2 * PAGE_MANAGER_SAFE_AREA_INSET_PX));
  TEST_ASSERT_EQUAL_INT(LV_COLOR_FORMAT_RGB565, field26_image.header.cf);
}

// BEHAVIOR: PAGE-019
static void test_the_field_page_keeps_the_map_fixed_on_the_panel_and_unscaled_in_every_rotation(
    void) {
  SKIP_KNOWN_COMPACT_FAILURE(COMPACT_FIELD_MAP_ASSET_LANDED);
  // This test display is natively landscape, so rotation 0 shows the map as is; each further
  // quarter-turn of the display is canceled by turning the map back. Rotating while the page
  // is up must reshape the same widget in place, including between the two landscape (0, 180)
  // and the two portrait (90, 270) holds, which resize nothing.
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  lv_display_t *display = lv_display_get_default();
  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  page_manager_poll();
  show("Field");
  const size_t subscriptions = fake_nt4_subscription_count();
  lv_obj_t *field_root = lv_obj_get_child(page_container(), 0);

  const struct {
    lv_display_rotation_t rotation;
    const char *name;
    const lv_image_dsc_t *image;
  } cases[] = {{LV_DISPLAY_ROTATION_0, "0", &field26_image},
               {LV_DISPLAY_ROTATION_180, "180 (no resize)", &field26_image_half},
               {LV_DISPLAY_ROTATION_90, "90", &field26_image_cw},
               {LV_DISPLAY_ROTATION_270, "270 (no resize)", &field26_image_acw},
               {LV_DISPLAY_ROTATION_0, "0 again", &field26_image}};
  for (const auto &c : cases) {
    lv_display_set_rotation(display, c.rotation);
    page_manager_poll();
    lv_obj_update_layout(lv_screen_active());
    char message[160];
    std::snprintf(message, sizeof(message), "rotation %s", c.name);
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_child(page_container(), 0) == field_root, message);
    lv_obj_t *image = lv_obj_get_child(field_root, 0);
    TEST_ASSERT_TRUE_MESSAGE(lv_image_get_src(image) == c.image, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(c.image->header.w), lv_obj_get_width(image),
                                  message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(static_cast<int>(c.image->header.h), lv_obj_get_height(image),
                                  message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(256, lv_image_get_scale(image), message);  // 1.0: a plain copy
    TEST_ASSERT_EQUAL_size_t(subscriptions, fake_nt4_subscription_count());
  }
  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  show_disconnected();
}

// BEHAVIOR: PAGE-022
static void test_a_camera_page_rotates_and_swipes_like_any_other_page(void) {
  // A camera view rotates with the board, so the touch layer classifies a swipe in the same frame
  // as on every other page (pinned to landscape, a physical left/right swipe in a portrait hold
  // would arrive as up/down and step tiers). What is checked here is the page itself
  // following the rotation: its box takes the portrait shape inside the safe area, its video area
  // is a usable even-aligned rectangle in each orientation, and a drag across it moves nothing.
  static WidgetDescriptor widgets[] = {
      {"/Canary/Cameras/RotCam/StreamURL", "RotCam", WidgetType::kCameraStream, 0, 0, 1, 1},
  };
  static const PageDescriptor cameras[] = {{"Cam:RotCam", 1, 1, widgets, 1}};
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(cameras, 1);
  lv_display_t *display = lv_display_get_default();

  for (int portrait = 0; portrait < 2; ++portrait) {
    lv_display_set_rotation(display, portrait ? LV_DISPLAY_ROTATION_90 : LV_DISPLAY_ROTATION_0);
    show("Cam:RotCam");
    page_manager_poll();
    lv_obj_update_layout(lv_screen_active());
    const int32_t w = lv_display_get_horizontal_resolution(display);
    const int32_t h = lv_display_get_vertical_resolution(display);
    TEST_ASSERT_EQUAL_INT_MESSAGE(portrait ? 1 : 0, h > w ? 1 : 0,
                                  "the display did not take the hold");

    lv_area_t box;
    lv_obj_get_coords(lv_obj_get_child(page_container(), 0), &box);
    const char *name = portrait ? "portrait" : "landscape";
    char message[120];
    std::snprintf(message, sizeof(message),
                  "camera page (%s): box (%d,%d)-(%d,%d) on a %dx%d display", name,
                  static_cast<int>(box.x1), static_cast<int>(box.y1), static_cast<int>(box.x2),
                  static_cast<int>(box.y2), static_cast<int>(w), static_cast<int>(h));
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        portrait ? 1 : 0, lv_area_get_height(&box) > lv_area_get_width(&box) ? 1 : 0, message);
    // Inside the display's safe area (the bezel clearance; the burn-in shift moves the page, not
    // the box coordinates the camera draws into).
    TEST_ASSERT_TRUE_MESSAGE(box.x1 >= kPageBezelClearancePx && box.y1 >= kPageBezelClearancePx &&
                                 box.x2 <= w - 1 - kPageBezelClearancePx &&
                                 box.y2 <= h - 1 - kPageBezelClearancePx,
                             message);

    camera_layout::Rect video;
    TEST_ASSERT_TRUE_MESSAGE(
        camera_layout::video_area({box.x1, box.y1, box.x2, box.y2}, /*caption_height=*/32, &video),
        message);
    TEST_ASSERT_TRUE_MESSAGE(
        video.x1 >= box.x1 && video.x2 <= box.x2 && video.y1 > box.y1 && video.y2 <= box.y2,
        message);

    assert_swipes_do_not_drag("Cam:RotCam", name, 0);
  }
  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  page_manager_register_camera_pages(nullptr, 0);
  show_disconnected();
}

// The real clock-sync module (the widget reads nt4_clock_sync_has_offset()): a measurement syncs
// it, a reset (what a disconnect does) un-syncs it.
static void set_nt4_clock_synced(bool synced) {
  nt4_clock_sync_reset();
  if (synced) {
    nt4_clock_sync_note_ping_sent(1000);
    nt4_clock_sync_on_pong(5000, 1000, 1200);
  }
}

// BEHAVIOR: PAGE-020
static void test_a_command_button_acts_on_the_first_tap_at_once(void) {
  static WidgetDescriptor widgets[] = {
      {"/Tunables/hi", "hi", WidgetType::kNT4CommandButton, 0, 0, 4, 1},
  };
  static const PageDescriptor custom[] = {{"Custom:Cmd", 8, 4, widgets, 1}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  show("Custom:Cmd");
  lv_obj_t *button = lv_obj_get_child(page_container(), 0);
  fake_nt4_reset_bool_publishes();
  set_nt4_clock_synced(true);  // a tap is dropped until the NT4 clock is synced

  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, fake_nt4_bool_publish_count(), "a tap did not act at once");
  TEST_ASSERT_TRUE(fake_nt4_last_bool_published());  // it started the command
  // A second tap is a second press (cancel), not swallowed: the button owns a double tap on it.
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_bool_publish_count());
  TEST_ASSERT_FALSE(fake_nt4_last_bool_published());

  set_nt4_clock_synced(false);
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// The pressed color of a command button: accent_dark while running, surface otherwise.
static bool command_button_is_pressed(lv_obj_t *button) {
  const lv_color_t c = lv_obj_get_style_bg_color(button, LV_PART_MAIN);
  return lv_color_eq(c, lv_theme_canary::accent_dark());
}

// BEHAVIOR: PAGE-024
static void test_a_command_button_shows_pressed_while_the_command_runs_and_cancels_on_tap(void) {
  static WidgetDescriptor widgets[] = {
      {"/Tunables/run", "run", WidgetType::kNT4CommandButton, 0, 0, 4, 1},
  };
  static const PageDescriptor custom[] = {{"Custom:CmdState", 8, 4, widgets, 1}};
  const char *running_topic = "/Tunables/run/running";
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  fake_nt4_clear_bool();
  show("Custom:CmdState");
  set_nt4_clock_synced(true);
  lv_obj_t *button = lv_obj_get_child(page_container(), 0);
  fake_nt4_reset_bool_publishes();

  // The cache holds a stale "not running" the server will never correct (it does not echo this
  // board's own write, and the robot's confirming true is suppressed as a duplicate).
  fake_nt4_set_bool(running_topic, false);
  page_manager_poll();
  TEST_ASSERT_FALSE(command_button_is_pressed(button));

  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_bool_publish_count());
  TEST_ASSERT_TRUE(fake_nt4_last_bool_published());
  TEST_ASSERT_TRUE_MESSAGE(command_button_is_pressed(button),
                           "a tap did not show the pressed color");

  // Stale polls, long after the hold, must not revert it: the command is still running.
  fake_advance_time_ms(2000);
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
    fake_advance_time_ms(300);
  }
  TEST_ASSERT_TRUE_MESSAGE(command_button_is_pressed(button),
                           "a stale cached value reverted the button");

  // A tap while it runs cancels (false), and the button is inactive at once.
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_bool_publish_count());
  TEST_ASSERT_FALSE(fake_nt4_last_bool_published());
  TEST_ASSERT_FALSE(command_button_is_pressed(button));
  page_manager_poll();
  TEST_ASSERT_FALSE(command_button_is_pressed(button));

  // The robot started it elsewhere (a trigger): that arrives as an ordinary update and is shown.
  fake_nt4_set_bool(running_topic, true);
  page_manager_poll();
  TEST_ASSERT_TRUE(command_button_is_pressed(button));
  // ...and when the robot ends it, the button goes inactive.
  fake_nt4_set_bool(running_topic, false);
  page_manager_poll();
  TEST_ASSERT_FALSE(command_button_is_pressed(button));

  fake_nt4_clear_bool();
  set_nt4_clock_synced(false);
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// BEHAVIOR: PAGE-024
static void test_a_command_that_ends_at_once_keeps_the_pressed_color_for_the_hold(void) {
  static WidgetDescriptor widgets[] = {
      {"/Tunables/hi", "hi", WidgetType::kNT4CommandButton, 0, 0, 4, 1},
  };
  static const PageDescriptor custom[] = {{"Custom:CmdHold", 8, 4, widgets, 1}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  fake_nt4_clear_bool();
  show("Custom:CmdHold");
  set_nt4_clock_synced(true);
  lv_obj_t *button = lv_obj_get_child(page_container(), 0);
  fake_nt4_reset_bool_publishes();

  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_TRUE(fake_nt4_last_bool_published());
  // The robot's false (an InstantCommand ends within ~10 ms) arrives straight away.
  fake_nt4_set_bool("/Tunables/hi/running", false);
  fake_advance_time_ms(10);
  page_manager_poll();
  TEST_ASSERT_TRUE_MESSAGE(command_button_is_pressed(button),
                           "the pressed color vanished inside the hold");

  // A tap now, with the command already over, starts it again rather than canceling.
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_bool_publish_count());
  TEST_ASSERT_TRUE(fake_nt4_last_bool_published());

  fake_nt4_set_bool("/Tunables/hi/running", false);
  fake_advance_time_ms(CommandButtonState::kPressedHoldMs + 50);
  page_manager_poll();
  TEST_ASSERT_FALSE_MESSAGE(command_button_is_pressed(button),
                            "did not return to inactive after the hold");

  fake_nt4_clear_bool();
  set_nt4_clock_synced(false);
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// BEHAVIOR: PAGE-024
static void test_a_tap_before_the_clock_is_synced_or_while_disconnected_does_nothing(void) {
  static WidgetDescriptor widgets[] = {
      {"/Tunables/hi", "hi", WidgetType::kNT4CommandButton, 0, 0, 4, 1},
  };
  static const PageDescriptor custom[] = {{"Custom:CmdSync", 8, 4, widgets, 1}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  fake_nt4_clear_bool();
  show("Custom:CmdSync");
  lv_obj_t *button = lv_obj_get_child(page_container(), 0);
  fake_nt4_reset_bool_publishes();

  set_nt4_clock_synced(false);  // connected, but no clock offset yet
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_bool_publish_count(),
                                 "published with an unsynced clock");
  TEST_ASSERT_FALSE_MESSAGE(command_button_is_pressed(button), "an ignored tap changed the button");

  set_nt4_clock_synced(true);
  fake_nt4_set_status("Retrying");  // synced flag stale, but the link is down
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_bool_publish_count());
  TEST_ASSERT_FALSE(command_button_is_pressed(button));

  // Once both hold, the very next tap acts and is a start (the ignored ones left no echo behind).
  fake_nt4_set_status("Connected");
  lv_obj_send_event(button, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_bool_publish_count());
  TEST_ASSERT_TRUE(fake_nt4_last_bool_published());

  set_nt4_clock_synced(false);
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// BEHAVIOR: PAGE-020
static void test_the_last_touch_is_on_a_long_press_owner_only_when_it_landed_on_a_command_button(
    void) {
  static WidgetDescriptor widgets[] = {
      {"/Tunables/hi", "hi", WidgetType::kNT4CommandButton, 0, 0, 4, 1},
  };
  static const PageDescriptor custom[] = {{"Custom:Cmd2", 8, 4, widgets, 1}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show("Custom:Cmd2");
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *button = lv_obj_get_child(page_container(), 0);
  lv_area_t area;
  lv_obj_get_coords(button, &area);

  scripted_pointer();
  g_pointer_sets_point_on_release = false;  // like the real touch driver
  const auto tap_at = [](int32_t x, int32_t y) {
    g_pointer_x = x;
    g_pointer_y = y;
    g_pointer_down = true;
    run_lvgl(60);
    g_pointer_down = false;
    run_lvgl(60);
  };

  tap_at((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2);
  TEST_ASSERT_TRUE_MESSAGE(page_manager_last_touch_is_on_long_press_owner(), "a tap on the button");
  // Empty page, well below and to the right of the button: not on a widget.
  tap_at(area.x2 + 40, area.y2 + 120);
  TEST_ASSERT_FALSE_MESSAGE(page_manager_last_touch_is_on_long_press_owner(),
                            "a tap beside the button");
  tap_at((area.x1 + area.x2) / 2, area.y2 + 5);
  TEST_ASSERT_FALSE_MESSAGE(page_manager_last_touch_is_on_long_press_owner(),
                            "a tap just under the button");

  // A page with no command button is never actionable, wherever the touch is.
  show("FMS");
  lv_obj_update_layout(lv_screen_active());
  tap_at(100, 60);
  TEST_ASSERT_FALSE(page_manager_last_touch_is_on_long_press_owner());

  g_pointer_sets_point_on_release = true;
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// --- The selectable (NT4Selectable) ---------------------------------
// Built directly on the screen (not through a page) where a test needs the widget's own actions
// (select(), the picker), and through the real page manager where the page wiring is the point.

namespace {

// A custom page of one widget, shown through the page manager (so the Mounted page builds it and takes
// its subscriptions, as in production). Returns the widget; the test ends with show_disconnected(),
// which unmounts the page, giving back what it was granted and destroying the widget.
template <class W>
W &show_one(WidgetType type, const char *label, const char *topic) {
  static WidgetDescriptor widget;
  static PageDescriptor page;
  widget = {topic, label, type, 0, 0, 8, 4};
  page = {"one_widget", 8, 4, &widget, 1};
  page_manager_register_custom_pages(&page, 1);
  show("one_widget");
  TEST_ASSERT_EQUAL_size_t(1, mounted_page::g_page.widget_count);
  return *static_cast<W *>(mounted_page::g_page.widget_instances[0]);
}

constexpr const char *kAutoBase = "/Tunables/Auto Selectable";
constexpr const char *kAutoOptions = "/Tunables/Auto Selectable/options";
constexpr const char *kAutoValue = "/Tunables/Auto Selectable/selected/value";
constexpr const char *kAutoDefault = "/Tunables/Auto Selectable/default";
constexpr const char *kAutoTune = "/Tunables/Auto Selectable/selected/tune";

void sel_set_options(std::initializer_list<const char *> items) {
  std::vector<const char *> v(items);
  fake_nt4_set_string_array(kAutoOptions, v.data(), v.size());
}

// Connected, clock synced, nothing published by the robot yet.
void sel_fresh_link() {
  fake_nt4_clear_all_strings();
  fake_nt4_reset_string_publishes();
  fake_nt4_set_status("Connected");
  set_nt4_clock_synced(true);
}

void sel_teardown_link() {
  fake_nt4_clear_all_strings();
  fake_nt4_set_string_publisher_pool_full(false);
  set_nt4_clock_synced(false);
  fake_nt4_set_status("Idle");
}

// What the card shows as the value: the card root's child 0 is the key label, child 1 the body row
// whose first child is the value label.
const char *sel_card_text(const NT4Selectable &w) {
  return lv_label_get_text(lv_obj_get_child(lv_obj_get_child(w.object(), 1), 0));
}

const char *sel_card_key(const NT4Selectable &w) {
  return lv_label_get_text(lv_obj_get_child(w.object(), 0));
}

// Opens the picker and waits out the 300 ms settle guard.
void sel_open_and_settle(NT4Selectable &w) {
  TEST_ASSERT_TRUE(w.request_open());
  fake_advance_time_ms(SelectableLimits::kSettleMs + 5);
}

}  // namespace

// BEHAVIOR: PAGE-029, SUB-001, NT4-CONN-012
static void test_a_selectable_takes_one_prefix_subscription_and_one_publisher_and_returns_them(
    void) {
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  const unsigned live = fake_nt4_string_publisher_live_count();
  {
    // The widget subscribes to nothing itself: the page takes its one subscription.
    NT4Selectable &w =
        show_one<NT4Selectable>(WidgetType::kNT4Selectable, "Auto Selectable", kAutoBase);
    TEST_ASSERT_EQUAL_size_t(idle + 1, fake_nt4_subscription_count());
    // The one subscription is the base path plus a slash: a prefix match of every leaf.
    TEST_ASSERT_TRUE(nt4_subscribe("/Tunables/Auto Selectable/"));  // joins the page's (refcount 2)
    nt4_unsubscribe("/Tunables/Auto Selectable/");
    TEST_ASSERT_EQUAL_size_t(idle + 1, fake_nt4_subscription_count());
    TEST_ASSERT_EQUAL_UINT(live + 1, fake_nt4_string_publisher_live_count());
    TEST_ASSERT_EQUAL_STRING("Auto Selectable", sel_card_key(w));
    TEST_ASSERT_EQUAL_STRING("--", sel_card_text(w));
    show_disconnected();
  }
  TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(), "subscriptions leaked");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(live, fake_nt4_string_publisher_live_count(), "publisher leaked");
  sel_teardown_link();
}

// BEHAVIOR: SUB-002
static void test_a_selectable_never_releases_a_subscription_it_was_refused(void) {
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  // Fill the set completely: the widget's one subscription is refused.
  char filler[32];
  size_t fillers = 0;
  while (fake_nt4_subscription_count() < NT4_MAX_SUBSCRIPTIONS) {
    std::snprintf(filler, sizeof(filler), "/SelFill/%zu", fillers++);
    TEST_ASSERT_TRUE(nt4_subscribe(filler));
  }
  {
    TEST_ASSERT_EQUAL_size_t(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count());
    NT4Selectable &w =
        show_one<NT4Selectable>(WidgetType::kNT4Selectable, "Auto Selectable", kAutoBase);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count(),
                                     "the full set granted a subscription");
    w.poll();
    TEST_ASSERT_EQUAL_STRING("--", sel_card_text(w));
    // Someone else takes one freed-up slot with the very name the page was refused: giving back
    // what the page was granted (nothing) must not release THEIR reference.
    nt4_unsubscribe("/SelFill/0");
    TEST_ASSERT_TRUE(nt4_subscribe("/Tunables/Auto Selectable/"));
    show_disconnected();
  }
  TEST_ASSERT_EQUAL_size_t_MESSAGE(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count(),
                                   "the refused widget released a reference it never held");
  nt4_unsubscribe("/Tunables/Auto Selectable/");
  for (size_t i = 1; i < fillers; ++i) {
    std::snprintf(filler, sizeof(filler), "/SelFill/%zu", i);
    nt4_unsubscribe(filler);
  }
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  sel_teardown_link();
}

// The factory's rule for what each widget kind reads (the page subscribes exactly these).
// BEHAVIOR: SUB-001
static void test_the_factory_names_what_each_widget_kind_reads(void) {
  const char *topics[kMaxWidgetTopics] = {};
  // Most kinds read their descriptor topic and nothing else; a kind with no topic reads nothing.
  TEST_ASSERT_EQUAL_size_t(
      1, widget_factory_topics("/A/Num", WidgetType::kNT4NumericKeyValue, nullptr, topics));
  TEST_ASSERT_EQUAL_STRING("/A/Num", topics[0]);
  TEST_ASSERT_EQUAL_size_t(
      0, widget_factory_topics(nullptr, WidgetType::kNT4NumericKeyValue, nullptr, topics));
  TEST_ASSERT_EQUAL_size_t(
      0, widget_factory_topics("/A/ignored", WidgetType::kLocalReadout, nullptr, topics));
  TEST_ASSERT_EQUAL_size_t(
      0, widget_factory_topics(nullptr, WidgetType::kNT4AutoSelectable, nullptr, topics));
  // The field and the swerve diagram read a second, fixed topic after their descriptor topic.
  TEST_ASSERT_EQUAL_size_t(
      2, widget_factory_topics("/A/Pose", WidgetType::kNT4Field, nullptr, topics));
  TEST_ASSERT_EQUAL_STRING("/A/Pose", topics[0]);
  TEST_ASSERT_EQUAL_STRING("/DriverStation/IsRedAlliance", topics[1]);
  TEST_ASSERT_EQUAL_size_t(
      2, widget_factory_topics("/A/States", WidgetType::kNT4SwerveChassis, nullptr, topics));
  TEST_ASSERT_EQUAL_STRING("/A/States", topics[0]);
  TEST_ASSERT_EQUAL_STRING("/DriveState/Pose", topics[1]);
  // The selectable reads one prefix subscription its own widget names; with no widget there is none.
  TEST_ASSERT_EQUAL_size_t(
      0, widget_factory_topics("/A/Sel", WidgetType::kNT4Selectable, nullptr, topics));
  sel_fresh_link();
  {
    NT4Selectable w(lv_screen_active(), "Sel", "/A/Sel");
    TEST_ASSERT_EQUAL_size_t(
        1, widget_factory_topics("/A/Sel", WidgetType::kNT4Selectable, &w, topics));
    TEST_ASSERT_EQUAL_STRING("/A/Sel/", topics[0]);
  }
  sel_teardown_link();
}

namespace {
char g_trace[512];
void capture_trace(const char *line, size_t len) {
  const size_t used = std::strlen(g_trace);
  if (used + len < sizeof g_trace) {
    std::memcpy(g_trace + used, line, len + 1);
  }
}
}  // namespace

// The widgets hold no subscriptions: the Mounted page takes the field's two (its pose and the alliance), the swerve
// diagram's two (its states and the pose) and the command button's one ("<topic>/running"), and gives
// every one back.
// BEHAVIOR: SUB-001
static void
test_the_page_takes_and_returns_the_subscriptions_of_a_field_a_swerve_and_a_command_button(void) {
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  {
    show_one<NT4Field>(WidgetType::kNT4Field, "Field", "/A/Pose");
    TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());
    show_disconnected();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(),
                                     "the field's were not given back");
  }
  {
    show_one<NT4SwerveChassis>(WidgetType::kNT4SwerveChassis, "Swerve", "/A/States");
    TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());
    show_disconnected();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(),
                                     "the swerve's were not given back");
  }
  {
    // Its descriptor topic is never subscribed, only "<topic>/running".
    show_one<NT4CommandButton>(WidgetType::kNT4CommandButton, "Cmd", "/A/Cmd");
    TEST_ASSERT_EQUAL_size_t(idle + 1, fake_nt4_subscription_count());
    TEST_ASSERT_FALSE(nt4_subscriptions_contains("/A/Cmd"));
    TEST_ASSERT_TRUE(nt4_subscriptions_contains("/A/Cmd/running"));
    show_disconnected();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(),
                                     "the button's were not given back");
  }
  sel_teardown_link();
}

// A full set refuses the field's subscriptions: the page records none as granted, says so on the trace
// channel, and giving back what it was granted releases nothing that another holder took meanwhile.
// BEHAVIOR: SUB-002
static void test_a_refused_field_subscription_is_traced_and_never_released(void) {
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  char filler[32];
  size_t fillers = 0;
  while (fake_nt4_subscription_count() < NT4_MAX_SUBSCRIPTIONS) {
    std::snprintf(filler, sizeof(filler), "/FldFill/%zu", fillers++);
    TEST_ASSERT_TRUE(nt4_subscribe(filler));
  }
  g_trace[0] = '\0';
  debug_log_set_transport(capture_trace);
  {
    show_one<NT4Field>(WidgetType::kNT4Field, "Field", "/A/Pose");
    TEST_ASSERT_EQUAL_size_t_MESSAGE(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count(),
                                     "the full set granted a subscription");
    TEST_ASSERT_NOT_NULL(std::strstr(g_trace, "no free subscription for '/A/Pose'"));
    TEST_ASSERT_NOT_NULL(
        std::strstr(g_trace, "no free subscription for '/DriverStation/IsRedAlliance'"));
    // Someone else takes a freed slot with a name the page was refused: the page must not release it.
    nt4_unsubscribe("/FldFill/0");
    TEST_ASSERT_TRUE(nt4_subscribe("/DriverStation/IsRedAlliance"));
    show_disconnected();
  }
  debug_log_set_transport(nullptr);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count(),
                                   "the page released a reference it never held");
  nt4_unsubscribe("/DriverStation/IsRedAlliance");
  for (size_t i = 1; i < fillers; ++i) {
    std::snprintf(filler, sizeof(filler), "/FldFill/%zu", i);
    nt4_unsubscribe(filler);
  }
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  sel_teardown_link();
}

// BEHAVIOR: PAGE-029
static void test_a_selectable_whose_base_path_is_too_long_takes_nothing(void) {
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  const unsigned starts = fake_nt4_string_publisher_start_count();
  // 54 characters: its "/selected/value" leaf would not fit a 67-character topic name.
  const char *base = "/Tunables/AVeryLongSelectableNameThatCannotFitLeaves1xxxxx";
  TEST_ASSERT_TRUE(std::strlen(base) + std::strlen("/selected/value") >= NT4_TOPIC_NAME_MAX);
  {
    NT4Selectable &w = show_one<NT4Selectable>(WidgetType::kNT4Selectable, "Long", base);
    TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
    TEST_ASSERT_EQUAL_UINT(starts, fake_nt4_string_publisher_start_count());
    w.poll();
    TEST_ASSERT_FALSE(w.request_open());  // no publisher: nothing can be sent
    TEST_ASSERT_EQUAL_STRING("--", sel_card_text(w));
    show_disconnected();
  }
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  sel_teardown_link();
}

// Two selectables on the same base share the one topic (refcounted) and each has its own publisher; the page
// manager never subscribes the descriptor topics themselves and gives every reference and publisher back.
// BEHAVIOR: PAGE-029, SUB-001, NT4-CONN-012
static void test_selectables_on_a_page_are_balanced_by_the_page_manager(void) {
  page_manager_register_custom_pages(g_custom_pages, 3);  // "selectables" is the third
  page_manager_register_camera_pages(nullptr, 0);
  show_disconnected();
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  const unsigned live = fake_nt4_string_publisher_live_count();

  for (int cycle = 0; cycle < 3; ++cycle) {
    show("selectables");
    // 2 bases x 1 prefix subscription (the second widget shares the first's), and one publisher per widget.
    TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());
    TEST_ASSERT_EQUAL_UINT(live + 3, fake_nt4_string_publisher_live_count());
    for (int i = 0; i < 20; ++i) {
      page_manager_poll();
    }
    show_disconnected();
    sel_fresh_link();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(),
                                     "a selectable page leaked");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(live, fake_nt4_string_publisher_live_count(),
                                   "a publisher leaked");
  }
  sel_teardown_link();
  page_manager_register_custom_pages(nullptr, 0);
}

// BEHAVIOR: PAGE-025
static void test_the_card_shows_the_robots_options_value_and_default(void) {
  sel_fresh_link();
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();
  TEST_ASSERT_EQUAL_STRING("--", sel_card_text(w));
  TEST_ASSERT_FALSE(w.request_open());  // no options yet

  sel_set_options({});
  w.poll();
  TEST_ASSERT_EQUAL_STRING("no options", sel_card_text(w));
  TEST_ASSERT_FALSE(w.request_open());

  sel_set_options({"Left", "Center", "Right"});
  w.poll();
  TEST_ASSERT_EQUAL_STRING("--", sel_card_text(w));  // options, no value, no default

  fake_nt4_set_string(kAutoDefault, "Center");
  w.poll();
  TEST_ASSERT_EQUAL_STRING("Center", sel_card_text(w));
  TEST_ASSERT_TRUE(w.state().card().default_marker);

  fake_nt4_set_string(kAutoValue, "Right");
  w.poll();
  TEST_ASSERT_EQUAL_STRING("Right", sel_card_text(w));
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)w.state().card().state);

  fake_nt4_set_string(kAutoValue, "Not An Option");
  w.poll();
  TEST_ASSERT_EQUAL_STRING("Not An Option", sel_card_text(w));
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kNotInOptions, (int)w.state().card().state);

  fake_nt4_set_string(kAutoValue, "");  // the robot restarted
  w.poll();
  TEST_ASSERT_EQUAL_STRING("Center", sel_card_text(w));

  // Disconnected: the last value stays readable, dimmed.
  fake_nt4_set_status("Retrying");
  w.poll();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kDisconnected, (int)w.state().card().state);
  TEST_ASSERT_EQUAL_STRING("Center", sel_card_text(w));
  sel_teardown_link();
}

// A tap on a row publishes the option's exact string to <base>/selected/tune and shows it unconfirmed until the
// robot's selected/value changes.
// BEHAVIOR: PAGE-025, NT4-CONN-012
static void test_a_row_tap_publishes_the_exact_string_and_waits_for_the_robot(void) {
  sel_fresh_link();
  const std::string longest(31, 'q');
  sel_set_options({"Left Start", "Center", longest.c_str()});
  fake_nt4_set_string(kAutoValue, "Center");
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();
  TEST_ASSERT_EQUAL_STRING("Center", sel_card_text(w));

  sel_open_and_settle(w);
  TEST_ASSERT_TRUE(w.picker_open());
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kSent, (int)w.select(0));
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());
  TEST_ASSERT_EQUAL_STRING("Left Start", fake_nt4_last_string_published());
  TEST_ASSERT_EQUAL_STRING(kAutoTune, fake_nt4_last_string_published_topic());
  TEST_ASSERT_EQUAL_STRING("Left Start", sel_card_text(w));
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kUnconfirmed, (int)w.state().card().state);
  TEST_ASSERT_EQUAL_INT(0, w.flash_index());

  // The robot's reply moves selected/value: confirmed. (Polls alone, with no reply, never end it.)
  for (int i = 0; i < 50; ++i) {
    fake_advance_time_ms(5);
    w.poll();
  }
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kUnconfirmed, (int)w.state().card().state);
  fake_nt4_set_string(kAutoValue, "Left Start");
  w.poll();
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)w.state().card().state);

  // A different robot value wins over a later unconfirmed choice, and the longest legal name is sent whole.
  sel_open_and_settle(w);
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kSent, (int)w.select(2));
  TEST_ASSERT_EQUAL_STRING(longest.c_str(), fake_nt4_last_string_published());
  fake_nt4_set_string(kAutoValue, "Center");
  w.poll();
  TEST_ASSERT_EQUAL_STRING("Center", sel_card_text(w));
  TEST_ASSERT_EQUAL_INT((int)SelectableCardState::kConfirmed, (int)w.state().card().state);
  sel_teardown_link();
}

// BEHAVIOR: PAGE-027
static void test_row_taps_are_ignored_during_the_settle_guard_and_while_flashing(void) {
  sel_fresh_link();
  sel_set_options({"A", "B", "C"});
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();

  TEST_ASSERT_TRUE(w.request_open());
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kIgnored,
                        (int)w.select(1));  // second tap of a double tap
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());
  TEST_ASSERT_FALSE(w.request_open());  // and it does not reopen or restart anything
  fake_advance_time_ms(SelectableLimits::kSettleMs + 5);
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kBadIndex, (int)w.select(7));
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kSent, (int)w.select(1));
  // A second pick while the chosen row flashes is ignored.
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kIgnored, (int)w.select(2));
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());

  // The flash runs for kRowFlashMs, then the picker closes.
  w.poll();
  TEST_ASSERT_TRUE(w.picker_open());
  fake_advance_time_ms(SelectableLimits::kRowFlashMs + 5);
  w.poll();
  TEST_ASSERT_FALSE(w.picker_open());
  TEST_ASSERT_EQUAL_INT(-1, w.flash_index());
  sel_teardown_link();
}

// BEHAVIOR: PAGE-027
static void test_the_picker_closes_by_itself_after_30_seconds_without_touch(void) {
  sel_fresh_link();
  sel_set_options({"A", "B"});
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();
  TEST_ASSERT_TRUE(w.request_open());
  fake_advance_time_ms(20000);
  w.poll();
  TEST_ASSERT_TRUE(w.picker_open());
  w.touch_picker();  // a drag in the list restarts the timer
  fake_advance_time_ms(20000);
  w.poll();
  TEST_ASSERT_TRUE_MESSAGE(w.picker_open(), "a touch did not restart the idle timer");
  fake_advance_time_ms(SelectableLimits::kIdleCloseMs - 20000 + 100);
  w.poll();
  TEST_ASSERT_FALSE(w.picker_open());
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());  // closed with no change

  // The close button closes at once, and the picker can be reopened.
  TEST_ASSERT_TRUE(w.request_open());
  w.close_picker();
  TEST_ASSERT_FALSE(w.picker_open());
  TEST_ASSERT_TRUE(w.request_open());
  sel_teardown_link();
}

// BEHAVIOR: PAGE-027
static void test_the_picker_closes_when_the_robot_disconnects_or_the_options_empty(void) {
  sel_fresh_link();
  sel_set_options({"A", "B"});
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();

  TEST_ASSERT_TRUE(w.request_open());
  fake_nt4_set_status("Retrying");
  w.poll();
  TEST_ASSERT_FALSE(w.picker_open());

  fake_nt4_set_status("Connected");
  w.poll();
  TEST_ASSERT_TRUE(w.request_open());
  sel_set_options({});
  w.poll();
  TEST_ASSERT_FALSE(w.picker_open());
  TEST_ASSERT_EQUAL_STRING("no options", sel_card_text(w));
  sel_teardown_link();
}

// Options that change while the picker is open update the widget's list (and keep the picker open) as long as
// some option remains.
// BEHAVIOR: PAGE-027
static void test_options_changing_while_the_picker_is_open_are_followed(void) {
  sel_fresh_link();
  sel_set_options({"A", "B"});
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();
  sel_open_and_settle(w);
  sel_set_options({"X", "Y", "Z"});
  w.poll();
  TEST_ASSERT_TRUE(w.picker_open());
  TEST_ASSERT_EQUAL_UINT32(3, w.state().options().count());
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kSent, (int)w.select(2));
  TEST_ASSERT_EQUAL_STRING("Z", fake_nt4_last_string_published());
  sel_teardown_link();
}

// BEHAVIOR: PAGE-025, NT4-CONN-012
static void test_taps_do_nothing_until_connected_synced_and_a_publisher_exists(void) {
  sel_fresh_link();
  sel_set_options({"A", "B"});
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();

  set_nt4_clock_synced(false);  // connected, but no clock offset yet
  TEST_ASSERT_FALSE(w.request_open());
  TEST_ASSERT_FALSE(w.picker_open());
  TEST_ASSERT_TRUE(w.state().card().dimmed);

  set_nt4_clock_synced(true);
  fake_nt4_set_status("Retrying");  // synced flag stale, link down
  TEST_ASSERT_FALSE(w.request_open());

  fake_nt4_set_status("Connected");
  TEST_ASSERT_TRUE(w.request_open());
  fake_advance_time_ms(SelectableLimits::kSettleMs + 5);
  // The link drops between opening and the row tap, before any poll noticed: the row tap must not publish.
  set_nt4_clock_synced(false);
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kIgnored, (int)w.select(0));
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());
  TEST_ASSERT_FALSE(w.state().unconfirmed());
  sel_teardown_link();
}

// BEHAVIOR: NT4-CONN-012
static void test_a_selectable_without_a_publisher_keeps_its_card_but_never_opens(void) {
  sel_fresh_link();
  sel_set_options({"A", "B"});
  fake_nt4_set_string_publisher_pool_full(true);
  const size_t idle = fake_nt4_subscription_count();
  {
    NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
    fake_nt4_set_string(kAutoValue, "B");
    w.poll();
    TEST_ASSERT_EQUAL_STRING("B", sel_card_text(w));  // still shows the robot's value
    TEST_ASSERT_FALSE(w.request_open());              // but cannot choose
    TEST_ASSERT_TRUE(w.state().card().dimmed);
  }
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  sel_teardown_link();
}

// The most the store can hold, 16 options: all of them are shown and sent exactly.
// BEHAVIOR: PAGE-026
static void test_a_full_list_of_16_options_works(void) {
  sel_fresh_link();
  std::vector<const char *> items;
  static char names[16][12];
  for (int i = 0; i < 16; ++i) {
    std::snprintf(names[i], sizeof(names[i]), "opt%d", i);
    items.push_back(names[i]);
  }
  fake_nt4_set_string_array(kAutoOptions, items.data(), items.size());
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();
  TEST_ASSERT_EQUAL_UINT32(16, w.state().options().count());
  TEST_ASSERT_FALSE(w.state().options().truncated());
  sel_open_and_settle(w);
  TEST_ASSERT_EQUAL_INT((int)SelectableTapResult::kSent, (int)w.select(15));
  TEST_ASSERT_EQUAL_STRING("opt15", fake_nt4_last_string_published());
  sel_teardown_link();
}

// Destroying a selectable with its picker open (a page change, a disconnect) is clean and balanced.
// BEHAVIOR: PAGE-027, SUB-001
static void test_destroying_a_selectable_with_its_picker_open_is_clean(void) {
  sel_fresh_link();
  sel_set_options({"A", "B"});
  const size_t idle = fake_nt4_subscription_count();
  const unsigned live = fake_nt4_string_publisher_live_count();
  {
    NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
    w.poll();
    TEST_ASSERT_TRUE(w.request_open());
  }
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  TEST_ASSERT_EQUAL_UINT(live, fake_nt4_string_publisher_live_count());
  sel_teardown_link();
}

// A (synthetic) click on the card through LVGL, i.e. the view's click handler, opens the picker.
// BEHAVIOR: PAGE-025
static void test_clicking_the_card_opens_the_picker_through_the_view(void) {
  sel_fresh_link();
  sel_set_options({"A", "B"});
  NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase);
  w.poll();
  lv_obj_send_event(w.object(), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_TRUE(w.picker_open());
  sel_teardown_link();
}

// The double-tap exemption: the last touch landing on a selectable card counts as on an actionable widget.
// BEHAVIOR: PAGE-020
static void test_the_last_touch_is_on_a_long_press_owner_when_it_landed_on_a_selectable_card(void) {
  static WidgetDescriptor widgets[] = {
      {kAutoBase, "Auto Selectable", WidgetType::kNT4Selectable, 0, 0, 4, 1},
  };
  static const PageDescriptor custom[] = {{"Custom:Sel2", 8, 4, widgets, 1}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show("Custom:Sel2");
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *card = lv_obj_get_child(page_container(), 0);
  lv_area_t area;
  lv_obj_get_coords(card, &area);

  scripted_pointer();
  g_pointer_sets_point_on_release = false;  // like the real touch driver
  const auto tap_at = [](int32_t x, int32_t y) {
    g_pointer_x = x;
    g_pointer_y = y;
    g_pointer_down = true;
    run_lvgl(60);
    g_pointer_down = false;
    run_lvgl(60);
  };
  tap_at((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2);
  TEST_ASSERT_TRUE_MESSAGE(page_manager_last_touch_is_on_long_press_owner(),
                           "a tap on the selectable card");
  tap_at(area.x2 + 40, area.y2 + 120);
  TEST_ASSERT_FALSE_MESSAGE(page_manager_last_touch_is_on_long_press_owner(),
                            "a tap beside the selectable card");

  g_pointer_sets_point_on_release = true;
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// --- The picker on a real page, driven by a real (scripted) touch pointer ---------------------
// Everything here goes through LVGL's own input path: a press, moves and a release on the pointer,
// the card's click handler, the click guard, the overlay on the top layer, the real NT4Selectable
// and the real page manager (see test_lv_selectable.cpp for the presentation on its own).

namespace {

constexpr const char *kPassBase = "/Tunables/Pass Selectable";
constexpr const char *kPassOptions = "/Tunables/Pass Selectable/options";

WidgetDescriptor g_sel_page_widgets[] = {
    {kAutoBase, "Auto Selectable", WidgetType::kNT4Selectable, 0, 0, 8, 1},
    {kPassBase, "Pass Selectable", WidgetType::kNT4Selectable, 0, 1, 8, 1},
};
const PageDescriptor g_sel_page[] = {{"Custom:SelPage", 8, 4, g_sel_page_widgets, 2}};

uint32_t top_count() {
  return lv_obj_get_child_count(lv_layer_top());
}

// What is on the top layer with no picker open: the page indicator's objects.
uint32_t g_top_base = 0;

// The picker's overlay (the newest object on the top layer, above the page indicator), or null.
lv_obj_t *sel_overlay() {
  const uint32_t n = top_count();
  return n > g_top_base ? lv_obj_get_child(lv_layer_top(), static_cast<int32_t>(n) - 1) : nullptr;
}
lv_obj_t *sel_list() {
  return lv_obj_get_child(sel_overlay(), 1);
}
lv_obj_t *sel_row(int32_t i) {
  return lv_obj_get_child(sel_list(), i);
}
size_t sel_row_count() {
  return lv_obj_get_child_count(sel_list());
}
lv_obj_t *sel_close_button() {
  return lv_obj_get_child(lv_obj_get_child(sel_overlay(), 0), 0);
}

lv_obj_t *sel_card(int32_t i) {
  return lv_obj_get_child(page_container(), i);
}
lv_obj_t *sel_card_value_label(int32_t i) {
  return lv_obj_get_child(lv_obj_get_child(sel_card(i), 1), 0);
}
const char *sel_card_value(int32_t i) {
  return lv_label_get_text(sel_card_value_label(i));
}

lv_point_t center(lv_obj_t *obj) {
  lv_obj_update_layout(lv_layer_top());
  lv_obj_update_layout(lv_screen_active());
  lv_area_t a;
  lv_obj_get_coords(obj, &a);
  return {(a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2};
}

void ptr_press(int32_t x, int32_t y) {
  // Read every 10 ms like the real driver (kTouchReadPeriodMs): with LVGL's default 33 ms a fast
  // scripted move can fall between two reads, and the release would then sit where the last read left it.
  lv_timer_set_period(lv_indev_get_read_timer(scripted_pointer()), 10);
  g_pointer_sets_point_on_release = false;  // like the real touch driver
  g_pointer_x = x;
  g_pointer_y = y;
  g_pointer_down = true;
  run_lvgl(40);
}
void ptr_move(int32_t x, int32_t y) {
  g_pointer_x = x;
  g_pointer_y = y;
  run_lvgl(20);
}
void ptr_release() {
  g_pointer_down = false;
  run_lvgl(40);
}
void ptr_tap(lv_point_t p) {
  ptr_press(p.x, p.y);
  ptr_release();
}
void ptr_drag(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int steps = 8) {
  ptr_press(x0, y0);
  for (int i = 1; i <= steps; ++i) {
    ptr_move(x0 + (x1 - x0) * i / steps, y0 + (y1 - y0) * i / steps);
  }
  ptr_release();
}

void sel_set_pass_options(std::initializer_list<const char *> items) {
  std::vector<const char *> v(items);
  fake_nt4_set_string_array(kPassOptions, v.data(), v.size());
}

// A custom page with two full-width selectables, NT4 connected and the clock synced, the robot's options
// published (Auto: `options`; Pass: NEUTRAL/ALLIANCE/OPPONENT), and the page on screen.
void sel_page_up(std::initializer_list<const char *> options) {
  page_manager_register_custom_pages(g_sel_page, 1);
  page_manager_register_camera_pages(nullptr, 0);
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  sel_fresh_link();
  sel_set_options(options);
  sel_set_pass_options({"NEUTRAL", "ALLIANCE", "OPPONENT"});
  page_modal_reset();
  show("Custom:SelPage");
  page_manager_poll();
  lv_obj_update_layout(lv_screen_active());
  g_top_base = top_count();
}

void sel_page_down() {
  show_disconnected();
  sel_teardown_link();
  g_pointer_down = false;
  g_pointer_sets_point_on_release = true;
  lv_click_guard_set_dark_touch_source(nullptr);
  page_manager_register_custom_pages(nullptr, 0);
  page_modal_reset();
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(g_top_base, top_count(), "something was left on the top layer");
}

// Opens the picker of card `i` with a real tap and waits out the settle guard.
void sel_open(int32_t i, bool settle = true) {
  ptr_tap(center(sel_card(i)));
  TEST_ASSERT_TRUE_MESSAGE(page_modal_is_open(), "the tap did not open the picker");
  if (settle) {
    fake_advance_time_ms(SelectableLimits::kSettleMs + 20);
    page_manager_poll();
  }
}

uint32_t clock_ms() {
  return to_ms_since_boot(get_absolute_time());
}

bool g_sel_dark = false;
bool sel_dark_source() {
  return g_sel_dark;
}

}  // namespace

// BEHAVIOR: PAGE-027, PAGE-030
static void test_a_real_tap_opens_the_picker_and_a_row_tap_publishes_the_exact_string(void) {
  sel_page_up({"Do Nothing", "Leave", "Score 2 Center"});
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_EQUAL_STRING("--", sel_card_value(0));

  ptr_tap(center(sel_card(0)));
  TEST_ASSERT_TRUE(page_modal_is_open());
  TEST_ASSERT_EQUAL_UINT32(g_top_base + 1, top_count());
  TEST_ASSERT_EQUAL_size_t(3, sel_row_count());
  // Above the page indicator, which was showing from the page change.
  TEST_ASSERT_EQUAL_PTR(sel_overlay(), lv_obj_get_child(lv_layer_top(), -1));

  // A row tap inside the 300 ms settle guard (the second tap of a double tap) selects nothing.
  ptr_tap(center(sel_row(1)));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_string_publish_count(),
                                 "a tap inside the settle guard published");
  TEST_ASSERT_TRUE(page_modal_is_open());

  // Past it, a tap publishes the option's exact string to .../selected/tune, and the row flashes.
  fake_advance_time_ms(SelectableLimits::kSettleMs + 20);
  page_manager_poll();
  ptr_tap(center(sel_row(2)));
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());
  TEST_ASSERT_EQUAL_STRING("Score 2 Center", fake_nt4_last_string_published());
  TEST_ASSERT_EQUAL_STRING(kAutoTune, fake_nt4_last_string_published_topic());
  TEST_ASSERT_TRUE_MESSAGE(page_modal_is_open(), "the picker closed before its flash");
  TEST_ASSERT_TRUE(
      lv_color_eq(lv_obj_get_style_bg_color(sel_row(2), LV_PART_MAIN), lv_theme_canary::accent()));

  // A second tap during the flash does nothing.
  ptr_tap(center(sel_row(0)));
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());

  fake_advance_time_ms(SelectableLimits::kRowFlashMs + 20);
  page_manager_poll();
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(g_top_base, top_count(), "the overlay outlived the picker");
  // The card shows our choice, unconfirmed (warning color), until the robot answers.
  TEST_ASSERT_EQUAL_STRING("Score 2 Center", sel_card_value(0));
  TEST_ASSERT_TRUE(lv_color_eq(lv_obj_get_style_text_color(sel_card_value_label(0), LV_PART_MAIN),
                               lv_theme_canary::warning()));
  fake_nt4_set_string(kAutoValue, "Score 2 Center");
  page_manager_poll();
  TEST_ASSERT_TRUE(lv_color_eq(lv_obj_get_style_text_color(sel_card_value_label(0), LV_PART_MAIN),
                               lv_theme_canary::text_primary()));
  sel_page_down();
}

// BEHAVIOR: PAGE-030
static void test_a_drag_in_the_open_picker_scrolls_and_never_selects(void) {
  sel_page_up({"o0", "o1", "o2", "o3", "o4", "o5", "o6", "o7", "o8", "o9", "o10", "o11", "o12",
               "o13", "o14", "o15"});
  sel_open(0);
  TEST_ASSERT_EQUAL_size_t(16, sel_row_count());
  const lv_point_t p = center(sel_row(1));
  ptr_drag(p.x, p.y + 40, p.x, p.y - 110);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_string_publish_count(), "a drag selected a row");
  TEST_ASSERT_TRUE(page_modal_is_open());
  TEST_ASSERT_GREATER_THAN_INT32_MESSAGE(20, lv_obj_get_scroll_y(sel_list()),
                                         "a drag did not scroll the list");
  // The page behind it was never dragged.
  TEST_ASSERT_EQUAL_INT32(0, lv_obj_get_scroll_y(page_container()));
  sel_page_down();
}

// BEHAVIOR: PAGE-030
static void test_the_close_button_closes_without_changing_anything(void) {
  sel_page_up({"A", "B", "C"});
  fake_nt4_set_string(kAutoValue, "B");
  page_manager_poll();
  sel_open(0);
  ptr_tap(center(sel_close_button()));
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_EQUAL_UINT32(g_top_base, top_count());
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());
  TEST_ASSERT_EQUAL_STRING("B", sel_card_value(0));
  sel_page_down();
}

// BEHAVIOR: PAGE-027, PAGE-030
static void test_the_picker_closes_after_30_seconds_without_touch_and_a_touch_restarts_the_timer(
    void) {
  sel_page_up({"A", "B"});
  sel_open(0);
  fake_advance_time_ms(20000);
  page_manager_poll();
  TEST_ASSERT_TRUE(page_modal_is_open());
  ptr_tap({228, 265});  // a bare spot of the overlay: no row, no button
  TEST_ASSERT_TRUE(page_modal_is_open());
  fake_advance_time_ms(20000);  // 40 s since opening, 20 s since the touch
  page_manager_poll();
  TEST_ASSERT_TRUE_MESSAGE(page_modal_is_open(), "a touch did not restart the idle timer");
  fake_advance_time_ms(SelectableLimits::kIdleCloseMs - 20000 + 100);
  page_manager_poll();
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(g_top_base, top_count(),
                                   "the idle close left the overlay behind");
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());
  sel_page_down();
}

// BEHAVIOR: PAGE-027, PAGE-030
static void test_a_disconnect_or_a_page_change_with_the_picker_open_leaves_nothing_behind(void) {
  // Disconnect: the page manager goes to the connecting page and destroys the widget.
  sel_page_up({"A", "B", "C"});
  sel_open(0);
  fake_nt4_set_status("Retrying");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Connecting", page_manager_active_page_key());
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(g_top_base, top_count(), "a disconnect orphaned the overlay");
  sel_page_down();

  // The robot (or a swipe) selects another page.
  sel_page_up({"A", "B", "C"});
  sel_open(1);
  fake_nt4_set_active_page("FMS");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(g_top_base, top_count(), "a page change orphaned the overlay");
  // A tap where the rows were reaches only the FMS page, never a stale picker.
  ptr_tap({228, 100});
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());
  sel_page_down();
}

// BEHAVIOR: PAGE-028
static void test_navigation_is_suppressed_while_the_picker_is_open_and_for_450_ms_after(void) {
  sel_page_up({"A", "B", "C"});
  TEST_ASSERT_FALSE(page_modal_active());
  TEST_ASSERT_FALSE(page_modal_suppress_navigation(1000));
  sel_open(0);
  TEST_ASSERT_TRUE(page_modal_active());
  TEST_ASSERT_TRUE(page_modal_is_open());
  TEST_ASSERT_TRUE(page_modal_suppress_navigation(2000));
  TEST_ASSERT_TRUE(page_modal_suppress_navigation(60000));  // as long as it is open

  ptr_tap(center(sel_close_button()));
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_TRUE_MESSAGE(page_modal_suppress_navigation(61000),
                           "navigation not held off after the close");
  TEST_ASSERT_TRUE(
      page_modal_suppress_navigation(61000 + SelectableLimits::kNavigationHoldoffMs - 1));
  TEST_ASSERT_FALSE(page_modal_suppress_navigation(61000 + SelectableLimits::kNavigationHoldoffMs));
  TEST_ASSERT_FALSE(page_modal_active());
  sel_page_down();
}

// BEHAVIOR: PAGE-028
static void test_a_page_change_that_destroys_the_picker_still_owes_the_navigation_holdoff(void) {
  sel_page_up({"A", "B", "C"});
  sel_open(0);
  TEST_ASSERT_TRUE(page_modal_suppress_navigation(5000));
  fake_nt4_set_active_page("FMS");
  page_manager_poll();
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_TRUE(page_modal_suppress_navigation(5100));
  TEST_ASSERT_TRUE(
      page_modal_suppress_navigation(5100 + SelectableLimits::kNavigationHoldoffMs - 1));
  TEST_ASSERT_FALSE(page_modal_suppress_navigation(5100 + SelectableLimits::kNavigationHoldoffMs));
  sel_page_down();
}

// BEHAVIOR: PAGE-020, PAGE-027
static void
test_a_double_tap_on_a_selectable_card_opens_the_picker_and_the_second_tap_selects_nothing(void) {
  sel_page_up({"A", "B", "C"});
  // The Pass selectable's card sits where a row of the picker will be, so the second tap of a double tap
  // lands on a row.
  const lv_point_t card = center(sel_card(1));
  ptr_tap(card);
  TEST_ASSERT_TRUE(page_modal_is_open());
  fake_advance_time_ms(100);  // a double tap's gap
  page_manager_poll();
  lv_obj_update_layout(lv_layer_top());
  lv_area_t row_area;
  lv_obj_get_coords(sel_row(1), &row_area);
  TEST_ASSERT_TRUE_MESSAGE(card.y >= row_area.y1 && card.y <= row_area.y2,
                           "the test's second tap must land on a row");
  ptr_tap(card);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_string_publish_count(),
                                 "the second tap of a double tap picked a row");
  TEST_ASSERT_TRUE(page_modal_is_open());
  // It is not a diagnostics shortcut either: the touch still counts as on the actionable card, and
  // navigation is suppressed while the picker is open.
  TEST_ASSERT_TRUE(page_manager_last_touch_is_on_long_press_owner());
  TEST_ASSERT_TRUE(page_modal_suppress_navigation(clock_ms()));
  sel_page_down();
}

// BEHAVIOR: PAGE-031
static void test_a_swipe_that_starts_on_a_selectable_card_never_opens_the_picker(void) {
  sel_page_up({"A", "B", "C"});
  const lv_point_t c = center(sel_card(0));
  ptr_drag(c.x - 100, c.y, c.x + 100,
           c.y);  // a left-to-right swipe, starting and ending on the card
  TEST_ASSERT_FALSE_MESSAGE(page_modal_is_open(), "a swipe opened the picker");
  ptr_drag(c.x + 100, c.y, c.x - 100, c.y);
  TEST_ASSERT_FALSE(page_modal_is_open());
  ptr_drag(c.x, c.y - 12, c.x, c.y + 20, 4);  // a short slide (>= 24 px): not a tap either
  TEST_ASSERT_FALSE(page_modal_is_open());
  // The card is not stuck: a tap with a little finger roll opens it.
  ptr_press(c.x, c.y);
  ptr_move(c.x + 9, c.y + 7);
  ptr_release();
  TEST_ASSERT_TRUE(page_modal_is_open());
  sel_page_down();
}

// BEHAVIOR: PAGE-031
static void test_a_swipe_that_starts_on_a_command_button_does_not_run_the_command(void) {
  static WidgetDescriptor widgets[] = {
      {"/Tunables/hi", "hi", WidgetType::kNT4CommandButton, 0, 0, 8, 1},
  };
  static const PageDescriptor custom[] = {{"Custom:CmdSwipe", 8, 4, widgets, 1}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show("Custom:CmdSwipe");
  set_nt4_clock_synced(true);
  fake_nt4_reset_bool_publishes();
  lv_obj_update_layout(lv_screen_active());
  const lv_point_t c = center(lv_obj_get_child(page_container(), 0));

  ptr_drag(c.x - 100, c.y, c.x + 100, c.y);
  ptr_drag(c.x, c.y - 15, c.x, c.y + 15, 4);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_bool_publish_count(), "a swipe ran the command");
  ptr_tap(c);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, fake_nt4_bool_publish_count(), "a tap must still run it");
  TEST_ASSERT_TRUE(fake_nt4_last_bool_published());

  g_pointer_sets_point_on_release = true;
  set_nt4_clock_synced(false);
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// BEHAVIOR: PAGE-032
static void test_a_touch_that_only_woke_a_dark_screen_does_not_open_the_picker_or_run_a_command(
    void) {
  sel_page_up({"A", "B", "C"});
  lv_click_guard_set_dark_touch_source(sel_dark_source);
  g_sel_dark = true;
  ptr_tap(center(sel_card(0)));
  TEST_ASSERT_FALSE_MESSAGE(page_modal_is_open(), "a dark-wake touch opened the picker");
  g_sel_dark = false;
  ptr_tap(center(sel_card(0)));
  TEST_ASSERT_TRUE(page_modal_is_open());
  sel_page_down();
  g_sel_dark = false;

  static WidgetDescriptor widgets[] = {
      {"/Tunables/hi", "hi", WidgetType::kNT4CommandButton, 0, 0, 8, 1},
  };
  static const PageDescriptor custom[] = {{"Custom:CmdDark", 8, 4, widgets, 1}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  show("Custom:CmdDark");
  set_nt4_clock_synced(true);
  fake_nt4_reset_bool_publishes();
  lv_obj_update_layout(lv_screen_active());
  lv_click_guard_set_dark_touch_source(sel_dark_source);
  g_sel_dark = true;
  ptr_tap(center(lv_obj_get_child(page_container(), 0)));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_bool_publish_count(),
                                 "a dark-wake touch ran the command");
  g_sel_dark = false;
  ptr_tap(center(lv_obj_get_child(page_container(), 0)));
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_bool_publish_count());

  g_pointer_sets_point_on_release = true;
  lv_click_guard_set_dark_touch_source(nullptr);
  set_nt4_clock_synced(false);
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

// BEHAVIOR: PAGE-030
static void test_an_options_change_while_the_picker_is_open_rebuilds_its_rows(void) {
  sel_page_up({"A", "B", "C"});
  sel_open(0);
  TEST_ASSERT_EQUAL_size_t(3, sel_row_count());
  sel_set_options({"A", "B", "C", "D", "E"});
  page_manager_poll();
  TEST_ASSERT_TRUE(page_modal_is_open());
  TEST_ASSERT_EQUAL_size_t(5, sel_row_count());
  fake_nt4_set_string(kAutoValue, "D");  // the robot's value moves the check
  page_manager_poll();
  lv_obj_t *check = nullptr;
  for (uint32_t i = 0; i < lv_obj_get_child_count(sel_row(3)); ++i) {
    lv_obj_t *c = lv_obj_get_child(sel_row(3), static_cast<int32_t>(i));
    if (lv_obj_check_type(c, &lv_label_class) &&
        std::strcmp(lv_label_get_text(c), LV_SYMBOL_OK) == 0) {
      check = c;
    }
  }
  TEST_ASSERT_NOT_NULL_MESSAGE(check, "the check did not follow the robot's value");
  // The list shrinking to nothing closes the picker.
  sel_set_options({});
  page_manager_poll();
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_EQUAL_UINT32(g_top_base, top_count());
  sel_page_down();
}

// BEHAVIOR: PAGE-030
static void test_a_display_rotation_with_the_picker_open_relays_it_out_in_place(void) {
  sel_page_up({"A", "B", "C", "D", "E", "F"});
  sel_open(0);
  lv_obj_t *overlay = sel_overlay();
  lv_display_t *display = lv_display_get_default();
  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_90);
  page_manager_poll();
  run_lvgl(100);
  lv_obj_update_layout(lv_layer_top());
  TEST_ASSERT_TRUE(page_modal_is_open());
  TEST_ASSERT_EQUAL_PTR_MESSAGE(overlay, sel_overlay(), "the overlay was rebuilt on rotation");
  TEST_ASSERT_EQUAL_INT32(kNativeWidth, lv_obj_get_width(overlay));
  TEST_ASSERT_EQUAL_INT32(kNativeHeight, lv_obj_get_height(overlay));
  TEST_ASSERT_EQUAL_size_t(6, sel_row_count());
  lv_area_t list_a;
  lv_obj_get_coords(sel_list(), &list_a);
  TEST_ASSERT_TRUE(list_a.x1 >= PAGE_MANAGER_SAFE_AREA_INSET_PX &&
                   list_a.x2 <= kNativeWidth - PAGE_MANAGER_SAFE_AREA_INSET_PX);
  TEST_ASSERT_TRUE(list_a.y2 <= kNativeHeight - PAGE_MANAGER_SAFE_AREA_INSET_PX);
  // Still working in the new orientation (a synthetic click: the pointer's coordinates are raw panel ones).
  fake_advance_time_ms(SelectableLimits::kSettleMs + 20);
  page_manager_poll();
  lv_obj_send_event(sel_row(4), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_STRING("E", fake_nt4_last_string_published());

  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  page_manager_poll();
  fake_advance_time_ms(SelectableLimits::kRowFlashMs + 20);
  page_manager_poll();
  TEST_ASSERT_FALSE(page_modal_is_open());
  sel_page_down();
}

// ---- Four selectables on one page ----------------------------------------------------------------------------

namespace {

const char *const kFourBases[4] = {"/Tunables/Auto Selectable", "/Tunables/Pass Selectable",
                                   "/Tunables/Shooter Mode", "/Tunables/Intake Mode"};
const char *const kFourOptions[4] = {
    "/Tunables/Auto Selectable/options", "/Tunables/Pass Selectable/options",
    "/Tunables/Shooter Mode/options", "/Tunables/Intake Mode/options"};
const char *const kFourDefaults[4] = {
    "/Tunables/Auto Selectable/default", "/Tunables/Pass Selectable/default",
    "/Tunables/Shooter Mode/default", "/Tunables/Intake Mode/default"};

// Four 8-wide, one-row cards stacked on the landscape grid (8 x 4).
WidgetDescriptor g_four_widgets[] = {
    {kFourBases[0], "Auto", WidgetType::kNT4Selectable, 0, 0, 8, 1},
    {kFourBases[1], "Pass", WidgetType::kNT4Selectable, 0, 1, 8, 1},
    {kFourBases[2], "Shooter", WidgetType::kNT4Selectable, 0, 2, 8, 1},
    {kFourBases[3], "Intake", WidgetType::kNT4Selectable, 0, 3, 8, 1},
};
const PageDescriptor g_four_page[] = {{"Custom:FourSelectables", 8, 4, g_four_widgets, 4}};

}  // namespace

// BEHAVIOR: PAGE-033, SUB-001
static void
test_four_selectables_on_one_page_each_get_a_slot_decode_their_options_and_release_everything(
    void) {
  page_manager_register_custom_pages(g_four_page, 1);
  page_manager_register_camera_pages(nullptr, 0);
  show_disconnected();
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  const unsigned live = fake_nt4_string_publisher_live_count();
  static const char *const kItems[4][3] = {{"Left", "Center", "Right"},
                                           {"Near", "Far", "Mid"},
                                           {"Fast", "Slow", "Off"},
                                           {"In", "Out", "Hold"}};
  for (int w = 0; w < 4; ++w) {
    fake_nt4_set_string_array(kFourOptions[w], kItems[w], 3);
    fake_nt4_set_string(kFourDefaults[w], kItems[w][1]);
  }
  for (int cycle = 0; cycle < 3; ++cycle) {
    show("Custom:FourSelectables");
    page_manager_poll();
    // One prefix subscription each: 4 of the page's 8 slots; one publisher each.
    TEST_ASSERT_EQUAL_size_t(idle + 4, fake_nt4_subscription_count());
    TEST_ASSERT_EQUAL_UINT(live + 4, fake_nt4_string_publisher_live_count());
    for (int w = 0; w < 4; ++w) {
      // Every card decoded its option list and shows its default.
      TEST_ASSERT_EQUAL_STRING_MESSAGE(kItems[w][1], sel_card_value(w), kFourBases[w]);
    }
    show_disconnected();
    sel_fresh_link();
    for (int w = 0; w < 4; ++w) {
      fake_nt4_set_string_array(kFourOptions[w], kItems[w], 3);
      fake_nt4_set_string(kFourDefaults[w], kItems[w][1]);
    }
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(),
                                     "a four-selectable page leaked");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(live, fake_nt4_string_publisher_live_count(),
                                   "a publisher leaked");
  }
  sel_teardown_link();
  page_manager_register_custom_pages(nullptr, 0);
}

// A selectable that is refused its slot never releases one it was not granted, shows "--", and the others are fine.
// BEHAVIOR: PAGE-033, SUB-002
static void
test_a_fourth_selectable_over_the_subscription_budget_shows_dashes_and_releases_nothing_it_never_held(
    void) {
  page_manager_register_custom_pages(g_four_page, 1);
  page_manager_register_camera_pages(nullptr, 0);
  show_disconnected();
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  // Leave room for exactly three more subscriptions.
  char filler[32];
  size_t fillers = 0;
  while (fake_nt4_subscription_count() < NT4_MAX_SUBSCRIPTIONS - 3) {
    std::snprintf(filler, sizeof(filler), "/SelFill/%zu", fillers++);
    TEST_ASSERT_TRUE(nt4_subscribe(filler));
  }
  const size_t full_but_three = fake_nt4_subscription_count();
  static const char *const kItems[3] = {"A", "B", "C"};
  for (int w = 0; w < 3;
       ++w) {  // the robot's data only ever reaches subscribed topics: the 4th gets none
    fake_nt4_set_string_array(kFourOptions[w], kItems, 3);
  }
  show("Custom:FourSelectables");
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
  }
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count());
  TEST_ASSERT_EQUAL_STRING("--", sel_card_value(0));  // options, no value, no default
  TEST_ASSERT_EQUAL_STRING("--", sel_card_value(3));  // refused: nothing ever arrives
  show_disconnected();
  sel_fresh_link();
  TEST_ASSERT_EQUAL_size_t_MESSAGE(
      full_but_three, fake_nt4_subscription_count(),
      "the page released a reference it was never granted (or leaked one)");
  for (size_t i = 0; i < fillers; ++i) {
    std::snprintf(filler, sizeof(filler), "/SelFill/%zu", i);
    nt4_unsubscribe(filler);
  }
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  sel_teardown_link();
  page_manager_register_custom_pages(nullptr, 0);
}

// Four full-size option lists with the first picker open: the LVGL pool still has room.
// BEHAVIOR: PAGE-033
static void test_four_selectables_of_sixteen_options_with_a_picker_open_fit_the_lvgl_pool(void) {
  page_manager_register_custom_pages(g_four_page, 1);
  page_manager_register_camera_pages(nullptr, 0);
  sel_fresh_link();
  std::vector<std::string> names;
  for (int i = 0; i < 16; ++i) {
    names.push_back("Option name that is " + std::string(i < 10 ? "0" : "") + std::to_string(i) +
                    " chars...");
  }
  std::vector<const char *> items;
  for (const auto &n : names) {
    items.push_back(n.c_str());
  }
  for (int w = 0; w < 4; ++w) {
    fake_nt4_set_string_array(kFourOptions[w], items.data(), items.size());
  }
  page_modal_reset();
  show_disconnected();
  lv_mem_monitor_t before, open;
  lv_mem_monitor(&before);
  show("Custom:FourSelectables");
  page_manager_poll();
  g_top_base = top_count();
  sel_open(0);
  TEST_ASSERT_EQUAL_size_t(16, sel_row_count());
  lv_mem_monitor(&open);
  const size_t used = before.free_size - open.free_size;
  std::printf(
      "[heap] page with 4 selectables + a 16-row picker: %zu bytes of the pool (free %zu -> %zu)\n",
      used, before.free_size, open.free_size);
  assert_heap_healthy("4 selectables + picker");
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(
      48 * 1024, used, "a four-selectable page with its picker open takes too much of the pool");
  TEST_ASSERT_GREATER_THAN_size_t_MESSAGE(8 * 1024, open.free_size,
                                          "less than 8 KiB of the pool left");
  sel_page_down();
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(
      256, before.free_size > after.free_size ? before.free_size - after.free_size : 0,
      "building and closing the picker leaked pool memory");
}

// BEHAVIOR: PAGE-030, PERF-004
static void test_two_selectables_of_sixteen_options_with_the_picker_open_fit_the_lvgl_pool(void) {
  page_manager_register_custom_pages(g_sel_page, 1);
  page_manager_register_camera_pages(nullptr, 0);
  sel_fresh_link();
  std::vector<std::string> names;
  for (int i = 0; i < 16; ++i) {
    names.push_back("Option name that is " + std::string(i < 10 ? "0" : "") + std::to_string(i) +
                    " chars...");
    TEST_ASSERT_EQUAL_size_t(31, names.back().size());
  }
  std::vector<const char *> items;
  for (const auto &n : names) {
    items.push_back(n.c_str());
  }
  fake_nt4_set_string_array(kAutoOptions, items.data(), items.size());
  fake_nt4_set_string_array(kPassOptions, items.data(), items.size());
  page_modal_reset();
  show_disconnected();
  lv_mem_monitor_t before, open;
  lv_mem_monitor(&before);
  show("Custom:SelPage");
  page_manager_poll();
  g_top_base = top_count();
  sel_open(0);
  TEST_ASSERT_EQUAL_size_t(16, sel_row_count());
  lv_mem_monitor(&open);
  const size_t used = before.free_size - open.free_size;
  std::printf(
      "[heap] page with 2 selectables + a 16-row picker: %zu bytes of the pool (free %zu -> %zu)\n",
      used, before.free_size, open.free_size);
  assert_heap_healthy("2 selectables + picker");
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(
      40 * 1024, used, "a selectable page with its picker open takes too much of the pool");
  TEST_ASSERT_GREATER_THAN_size_t_MESSAGE(8 * 1024, open.free_size,
                                          "less than 8 KiB of the pool left");
  sel_page_down();
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(
      256, before.free_size > after.free_size ? before.free_size - after.free_size : 0,
      "building and closing the picker leaked pool memory");
}

// BEHAVIOR: PAGE-030
static void test_the_picker_overlay_is_not_part_of_the_page_container_and_gets_no_burn_in_shift(
    void) {
  sel_page_up({"A", "B", "C"});
  sel_open(0);
  lv_obj_t *overlay = sel_overlay();
  TEST_ASSERT_EQUAL_PTR(lv_layer_top(), lv_obj_get_parent(overlay));
  TEST_ASSERT_TRUE(page_container() != lv_obj_get_parent(overlay));
  TEST_ASSERT_EQUAL_INT32(0, lv_obj_get_style_translate_x(overlay, LV_PART_MAIN));
  TEST_ASSERT_EQUAL_INT32(0, lv_obj_get_style_translate_y(overlay, LV_PART_MAIN));
  sel_page_down();
}

// ---- The Selectable BUTTON GROUP (NT4Selectable in SelectableMode::kButtonGroup) -----------------------------
// The same owner as the selectable with a different view: every option its own button, one tap selects at once.
// The presentation on its own is tested in tests/widgets/test_lv_button_group.cpp.

namespace {

WidgetDescriptor g_grp_page_widgets[] = {
    {kAutoBase, "Auto Selectable", WidgetType::kNT4ButtonGroup, 0, 0, 8, 2},
    {kPassBase, "Pass Selectable", WidgetType::kNT4ButtonGroup, 0, 2, 8, 2},
};
const PageDescriptor g_grp_page[] = {{"Custom:GroupPage", 8, 4, g_grp_page_widgets, 2}};

// Two groups and two selectables on one page (four option lists: all the string[] pool holds).
WidgetDescriptor g_grp_mix_widgets[] = {
    {kFourBases[0], "Auto", WidgetType::kNT4ButtonGroup, 0, 0, 8, 1},
    {kFourBases[1], "Pass", WidgetType::kNT4Selectable, 0, 1, 8, 1},
    {kFourBases[2], "Shooter", WidgetType::kNT4ButtonGroup, 0, 2, 8, 1},
    {kFourBases[3], "Intake", WidgetType::kNT4Selectable, 0, 3, 8, 1},
};
const PageDescriptor g_grp_mix_page[] = {{"Custom:GroupMix", 8, 4, g_grp_mix_widgets, 4}};

// Four groups: the most the board's option-list pool allows.
WidgetDescriptor g_grp_four_widgets[] = {
    {kFourBases[0], "Auto", WidgetType::kNT4ButtonGroup, 0, 0, 8, 1},
    {kFourBases[1], "Pass", WidgetType::kNT4ButtonGroup, 0, 1, 8, 1},
    {kFourBases[2], "Shooter", WidgetType::kNT4ButtonGroup, 0, 2, 8, 1},
    {kFourBases[3], "Intake", WidgetType::kNT4ButtonGroup, 0, 3, 8, 1},
};
const PageDescriptor g_grp_four_page[] = {{"Custom:FourGroups", 8, 4, g_grp_four_widgets, 4}};

lv_obj_t *grp_root(int32_t i) {
  return lv_obj_get_child(page_container(), i);
}
lv_obj_t *grp_group(int32_t i) {
  return lv_obj_get_child(grp_root(i), 1);
}  // root: key label, buttons, message
lv_obj_t *grp_message(int32_t i) {
  return lv_obj_get_child(grp_root(i), 2);
}
size_t grp_button_count(int32_t i) {
  return lv_obj_get_child_count(grp_group(i));
}
lv_obj_t *grp_button(int32_t i, int32_t b) {
  return lv_obj_get_child(grp_group(i), b);
}

// The button's option text: its only label that is not the check glyph.
const char *grp_button_text(int32_t i, int32_t b) {
  lv_obj_t *button = grp_button(i, b);
  for (uint32_t c = 0; c < lv_obj_get_child_count(button); ++c) {
    lv_obj_t *child = lv_obj_get_child(button, static_cast<int32_t>(c));
    if (lv_obj_check_type(child, &lv_label_class) &&
        std::strcmp(lv_label_get_text(child), LV_SYMBOL_OK) != 0) {
      return lv_label_get_text(child);
    }
  }
  return "";
}
bool grp_button_has_check(int32_t i, int32_t b) {
  lv_obj_t *button = grp_button(i, b);
  for (uint32_t c = 0; c < lv_obj_get_child_count(button); ++c) {
    lv_obj_t *child = lv_obj_get_child(button, static_cast<int32_t>(c));
    if (lv_obj_check_type(child, &lv_label_class) &&
        std::strcmp(lv_label_get_text(child), LV_SYMBOL_OK) == 0) {
      return true;
    }
  }
  return false;
}
bool grp_color(lv_obj_t *obj, lv_color_t expect) {
  return lv_color_eq(lv_obj_get_style_bg_color(obj, LV_PART_MAIN), expect);
}
bool grp_text_color(lv_obj_t *obj, lv_color_t expect) {
  return lv_color_eq(lv_obj_get_style_text_color(obj, LV_PART_MAIN), expect);
}

// Two button groups on a custom page, NT4 connected and the clock synced, the robot's options published
// (Auto: `options`; Pass: NEUTRAL/ALLIANCE/OPPONENT), and the page on screen.
void grp_page_up(std::initializer_list<const char *> options) {
  page_manager_register_custom_pages(g_grp_page, 1);
  page_manager_register_camera_pages(nullptr, 0);
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  sel_fresh_link();
  sel_set_options(options);
  sel_set_pass_options({"NEUTRAL", "ALLIANCE", "OPPONENT"});
  page_modal_reset();
  show("Custom:GroupPage");
  page_manager_poll();
  lv_obj_update_layout(lv_screen_active());
  g_top_base = top_count();
}

}  // namespace

// BEHAVIOR: PAGE-036, SUB-001
static void test_a_button_group_takes_one_prefix_subscription_and_one_publisher_and_returns_them(
    void) {
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  const unsigned live = fake_nt4_string_publisher_live_count();
  {
    // The page subscribes, not the widget.
    NT4Selectable &w =
        show_one<NT4Selectable>(WidgetType::kNT4ButtonGroup, "Auto Selectable", kAutoBase);
    TEST_ASSERT_TRUE(w.button_group_mode());
    TEST_ASSERT_EQUAL_size_t(idle + 1, fake_nt4_subscription_count());
    TEST_ASSERT_TRUE(nt4_subscribe("/Tunables/Auto Selectable/"));  // joins the page's (refcount 2)
    nt4_unsubscribe("/Tunables/Auto Selectable/");
    TEST_ASSERT_EQUAL_size_t(idle + 1, fake_nt4_subscription_count());
    TEST_ASSERT_EQUAL_UINT(live + 1, fake_nt4_string_publisher_live_count());
    TEST_ASSERT_EQUAL_STRING("Auto Selectable", lv_label_get_text(lv_obj_get_child(w.object(), 0)));
    TEST_ASSERT_EQUAL_STRING(
        "--", lv_label_get_text(lv_obj_get_child(w.object(), 2)));  // not announced yet
    show_disconnected();
  }
  TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(), "subscriptions leaked");
  TEST_ASSERT_EQUAL_UINT_MESSAGE(live, fake_nt4_string_publisher_live_count(), "publisher leaked");
  sel_teardown_link();
}

// A group that is refused its slot never releases one it was not granted, and shows "--".
// BEHAVIOR: PAGE-036, SUB-002
static void test_a_button_group_never_releases_a_subscription_it_was_refused(void) {
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  char filler[32];
  size_t fillers = 0;
  while (fake_nt4_subscription_count() < NT4_MAX_SUBSCRIPTIONS) {
    std::snprintf(filler, sizeof(filler), "/GrpFill/%zu", fillers++);
    TEST_ASSERT_TRUE(nt4_subscribe(filler));
  }
  {
    NT4Selectable &w =
        show_one<NT4Selectable>(WidgetType::kNT4ButtonGroup, "Auto Selectable", kAutoBase);
    TEST_ASSERT_EQUAL_size_t_MESSAGE(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count(),
                                     "the full set granted a subscription");
    w.poll();
    TEST_ASSERT_EQUAL_STRING("--", lv_label_get_text(lv_obj_get_child(w.object(), 2)));
    nt4_unsubscribe("/GrpFill/0");
    TEST_ASSERT_TRUE(nt4_subscribe("/Tunables/Auto Selectable/"));  // someone else takes the name
    show_disconnected();
  }
  TEST_ASSERT_EQUAL_size_t_MESSAGE(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count(),
                                   "the refused group released a reference it never held");
  nt4_unsubscribe("/Tunables/Auto Selectable/");
  for (size_t i = 1; i < fillers; ++i) {
    std::snprintf(filler, sizeof(filler), "/GrpFill/%zu", i);
    nt4_unsubscribe(filler);
  }
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  sel_teardown_link();
}

// BEHAVIOR: PAGE-036, SUB-001
static void test_button_groups_on_a_page_are_balanced_by_the_page_manager(void) {
  page_manager_register_custom_pages(g_grp_page, 1);
  page_manager_register_camera_pages(nullptr, 0);
  show_disconnected();
  sel_fresh_link();
  const size_t idle = fake_nt4_subscription_count();
  const unsigned live = fake_nt4_string_publisher_live_count();
  for (int cycle = 0; cycle < 3; ++cycle) {
    show("Custom:GroupPage");
    // The page manager never subscribes the descriptor topics: one prefix subscription and one
    // publisher per group.
    TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());
    TEST_ASSERT_EQUAL_UINT(live + 2, fake_nt4_string_publisher_live_count());
    for (int i = 0; i < 20; ++i) {
      page_manager_poll();
    }
    show_disconnected();
    sel_fresh_link();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(),
                                     "a button group page leaked");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(live, fake_nt4_string_publisher_live_count(),
                                   "a publisher leaked");
  }
  sel_teardown_link();
  page_manager_register_custom_pages(nullptr, 0);
}

// Four groups on one page, and a mix of groups and selectables, each take one slot and one publisher.
// BEHAVIOR: PAGE-034, PAGE-036, SUB-001
static void
test_four_button_groups_and_a_group_selectable_mix_each_get_a_slot_and_release_everything(void) {
  static const char *const kItems[4][3] = {{"Left", "Center", "Right"},
                                           {"Near", "Far", "Mid"},
                                           {"Fast", "Slow", "Off"},
                                           {"In", "Out", "Hold"}};
  const PageDescriptor *pages[2] = {g_grp_four_page, g_grp_mix_page};
  const char *keys[2] = {"Custom:FourGroups", "Custom:GroupMix"};
  for (int variant = 0; variant < 2; ++variant) {
    page_manager_register_custom_pages(pages[variant], 1);
    page_manager_register_camera_pages(nullptr, 0);
    show_disconnected();
    sel_fresh_link();
    const size_t idle = fake_nt4_subscription_count();
    const unsigned live = fake_nt4_string_publisher_live_count();
    for (int w = 0; w < 4; ++w) {
      fake_nt4_set_string_array(kFourOptions[w], kItems[w], 3);
      fake_nt4_set_string(kFourDefaults[w], kItems[w][1]);
    }
    for (int cycle = 0; cycle < 2; ++cycle) {
      show(keys[variant]);
      page_manager_poll();
      TEST_ASSERT_EQUAL_size_t(idle + 4, fake_nt4_subscription_count());
      TEST_ASSERT_EQUAL_UINT(live + 4, fake_nt4_string_publisher_live_count());
      for (int w = 0; w < 4; ++w) {
        const bool group = variant == 0 || w % 2 == 0;
        if (group) {
          // Three buttons in the robot's order, the default selected (nothing chosen yet).
          TEST_ASSERT_EQUAL_size_t_MESSAGE(3, grp_button_count(w), kFourBases[w]);
          TEST_ASSERT_EQUAL_STRING(kItems[w][0], grp_button_text(w, 0));
          TEST_ASSERT_EQUAL_STRING(kItems[w][2], grp_button_text(w, 2));
          TEST_ASSERT_TRUE_MESSAGE(grp_color(grp_button(w, 1), lv_theme_canary::accent_dark()),
                                   kFourBases[w]);
          TEST_ASSERT_TRUE(grp_button_has_check(w, 1));
        } else {
          TEST_ASSERT_EQUAL_STRING_MESSAGE(kItems[w][1], sel_card_value(w),
                                           kFourBases[w]);  // a selectable card
        }
      }
      show_disconnected();
      sel_fresh_link();
      for (int w = 0; w < 4; ++w) {
        fake_nt4_set_string_array(kFourOptions[w], kItems[w], 3);
        fake_nt4_set_string(kFourDefaults[w], kItems[w][1]);
      }
      TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(), "a group page leaked");
      TEST_ASSERT_EQUAL_UINT_MESSAGE(live, fake_nt4_string_publisher_live_count(),
                                     "a publisher leaked");
    }
    sel_teardown_link();
    page_manager_register_custom_pages(nullptr, 0);
  }
}

// BEHAVIOR: PAGE-034
static void test_the_group_shows_the_robots_options_value_and_default_as_buttons(void) {
  grp_page_up({"Do Nothing", "Leave", "Score 2 Center"});
  fake_nt4_set_string(kAutoDefault, "Leave");
  page_manager_poll();
  TEST_ASSERT_EQUAL_size_t(3, grp_button_count(0));
  TEST_ASSERT_EQUAL_STRING("Do Nothing", grp_button_text(0, 0));
  // A long option is cut with dots for display only (the owner writes the whole string).
  TEST_ASSERT_EQUAL_INT(0, std::strncmp("Score 2 C", grp_button_text(0, 2), 9));
  // The default is the selection while the robot has no value.
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 1), lv_theme_canary::accent_dark()));
  // The robot picks another: the selection follows.
  fake_nt4_set_string(kAutoValue, "Score 2 Center");
  page_manager_poll();
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 2), lv_theme_canary::accent_dark()));
  TEST_ASSERT_TRUE(grp_button_has_check(0, 2));
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 1), lv_theme_canary::surface()));
  TEST_ASSERT_FALSE(grp_button_has_check(0, 1));
  // A value that is not an option selects nothing.
  fake_nt4_set_string(kAutoValue, "Something Else");
  page_manager_poll();
  for (int b = 0; b < 3; ++b) {
    TEST_ASSERT_TRUE(grp_color(grp_button(0, b), lv_theme_canary::surface()));
  }
  // The robot's options change: the buttons are rebuilt.
  sel_set_options({"A", "B"});
  page_manager_poll();
  TEST_ASSERT_EQUAL_size_t(2, grp_button_count(0));
  sel_page_down();
}

// BEHAVIOR: PAGE-034, PAGE-036
static void test_more_than_four_options_show_too_many_options_and_nothing_is_tappable(void) {
  grp_page_up({"A", "B", "C", "D", "E"});
  TEST_ASSERT_EQUAL_size_t(0, grp_button_count(0));
  lv_obj_t *message = grp_message(0);
  TEST_ASSERT_FALSE(lv_obj_has_flag(message, LV_OBJ_FLAG_HIDDEN));
  TEST_ASSERT_EQUAL_STRING("Too many options (5)", lv_label_get_text(message));
  TEST_ASSERT_TRUE(grp_text_color(message, lv_theme_canary::warning()));
  ptr_tap(center(grp_root(0)));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_string_publish_count(),
                                 "a too-many group published something");
  // Back to four: the buttons return.
  sel_set_options({"A", "B", "C", "D"});
  page_manager_poll();
  TEST_ASSERT_EQUAL_size_t(4, grp_button_count(0));
  // More than the 16 options the board keeps: the count says so.
  std::vector<std::string> names;
  for (int i = 0; i < 17; ++i) {
    names.push_back("opt" + std::to_string(i));
  }
  std::vector<const char *> items;
  for (const auto &n : names) {
    items.push_back(n.c_str());
  }
  fake_nt4_set_string_array(kAutoOptions, items.data(), items.size());
  page_manager_poll();
  TEST_ASSERT_EQUAL_size_t(0, grp_button_count(0));
  TEST_ASSERT_TRUE(std::strncmp(lv_label_get_text(grp_message(0)), "Too many options (1", 19) == 0);
  sel_set_options({});
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("no options", lv_label_get_text(grp_message(0)));
  sel_page_down();
}

// BEHAVIOR: PAGE-036
static void test_a_tap_on_a_button_publishes_the_exact_string_and_waits_for_the_robot(void) {
  grp_page_up({"Do Nothing", "Leave", "Score 2 Center"});
  fake_nt4_reset_string_publishes();
  fake_nt4_set_string(kAutoValue, "Do Nothing");
  page_manager_poll();
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 0), lv_theme_canary::accent_dark()));

  ptr_tap(center(grp_button(0, 2)));
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());
  TEST_ASSERT_EQUAL_STRING("Score 2 Center", fake_nt4_last_string_published());
  TEST_ASSERT_EQUAL_STRING("/Tunables/Auto Selectable/selected/tune",
                           fake_nt4_last_string_published_topic());
  // No picker, no overlay, no modal: nothing opened, nothing was suppressed.
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_EQUAL_UINT32(g_top_base, top_count());

  // Our own, unconfirmed choice: warning text and a hollow ring, the old selection gone.
  fake_advance_time_ms(SelectableLimits::kRowFlashMs + 20);
  page_manager_poll();
  TEST_ASSERT_TRUE(grp_text_color(grp_button(0, 2), lv_theme_canary::warning()));
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 2), lv_theme_canary::surface()));
  TEST_ASSERT_FALSE(grp_button_has_check(0, 2));
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 0), lv_theme_canary::surface()));
  // The robot confirms: the check.
  fake_nt4_set_string(kAutoValue, "Score 2 Center");
  page_manager_poll();
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 2), lv_theme_canary::accent_dark()));
  TEST_ASSERT_TRUE(grp_button_has_check(0, 2));
  // The robot says something else than we sent: its word wins.
  ptr_tap(center(grp_button(0, 1)));
  fake_nt4_set_string(kAutoValue, "Do Nothing");
  fake_advance_time_ms(SelectableLimits::kRowFlashMs + 20);
  page_manager_poll();
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 0), lv_theme_canary::accent_dark()));
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 1), lv_theme_canary::surface()));
  sel_page_down();
}

// BEHAVIOR: PAGE-036
static void test_a_tap_on_the_already_selected_button_publishes_it_again_and_stays_confirmed(void) {
  grp_page_up({"Do Nothing", "Leave", "Score 2 Center"});
  fake_nt4_set_string(kAutoValue, "Leave");
  page_manager_poll();
  fake_nt4_reset_string_publishes();
  ptr_tap(center(grp_button(0, 1)));
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());
  TEST_ASSERT_EQUAL_STRING("Leave", fake_nt4_last_string_published());
  fake_advance_time_ms(SelectableLimits::kRowFlashMs + 20);
  page_manager_poll();
  // No echo exists for a write of the value already selected: it stays confirmed.
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 1), lv_theme_canary::accent_dark()));
  TEST_ASSERT_TRUE(grp_button_has_check(0, 1));
  ptr_tap(center(grp_button(0, 1)));
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_string_publish_count());
  sel_page_down();
}

// The tap's feedback is plain tick/poll based: ~120 ms, then the button returns to its state.
// BEHAVIOR: PAGE-036
static void test_the_tapped_button_flashes_for_120_ms_and_then_shows_its_state(void) {
  grp_page_up({"Do Nothing", "Leave", "Score 2 Center"});
  fake_nt4_set_string(kAutoValue, "Do Nothing");
  page_manager_poll();
  lv_obj_send_event(grp_button(0, 1), LV_EVENT_CLICKED,
                    nullptr);  // synthetic: no press feedback of its own
  TEST_ASSERT_TRUE_MESSAGE(grp_color(grp_button(0, 1), lv_theme_canary::accent()),
                           "no flash right after the tap");
  TEST_ASSERT_TRUE(grp_text_color(grp_button(0, 1), lv_theme_canary::background()));
  fake_advance_time_ms(SelectableLimits::kRowFlashMs - 30);
  page_manager_poll();
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 1), lv_theme_canary::accent()));
  fake_advance_time_ms(60);
  page_manager_poll();
  TEST_ASSERT_TRUE_MESSAGE(grp_color(grp_button(0, 1), lv_theme_canary::surface()),
                           "the flash did not end");
  TEST_ASSERT_TRUE(
      grp_text_color(grp_button(0, 1), lv_theme_canary::warning()));  // unconfirmed now
  sel_page_down();
}

// A double tap on the group is two selections: it never opens the diagnostics page.
// BEHAVIOR: PAGE-020, PAGE-036
static void test_a_double_tap_on_a_button_group_is_two_selections_and_not_a_navigation(void) {
  grp_page_up({"Do Nothing", "Leave", "Score 2 Center"});
  fake_nt4_reset_string_publishes();
  ptr_tap(center(grp_button(0, 0)));
  fake_advance_time_ms(100);  // a double tap's gap
  page_manager_poll();
  ptr_tap(center(grp_button(0, 2)));
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_string_publish_count());
  TEST_ASSERT_EQUAL_STRING("Score 2 Center", fake_nt4_last_string_published());
  TEST_ASSERT_TRUE_MESSAGE(page_manager_last_touch_is_on_long_press_owner(),
                           "the shortcut is not exempt on a group");
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_FALSE(
      page_modal_suppress_navigation(clock_ms()));  // nothing suppresses navigation: no picker
  // On the key strip too (the whole widget is exempt), but not beside it.
  ptr_tap(center(lv_obj_get_child(grp_root(0), 0)));
  TEST_ASSERT_TRUE(page_manager_last_touch_is_on_long_press_owner());
  lv_area_t area;
  lv_obj_get_coords(grp_root(0), &area);
  ptr_tap({area.x2 + 40, area.y2 + 150});
  TEST_ASSERT_FALSE(page_manager_last_touch_is_on_long_press_owner());
  sel_page_down();
}

// BEHAVIOR: PAGE-031
static void test_a_swipe_that_starts_on_a_group_button_never_selects_it(void) {
  grp_page_up({"Do Nothing", "Leave", "Score 2 Center"});
  fake_nt4_reset_string_publishes();
  const lv_point_t c = center(grp_button(0, 1));
  ptr_drag(c.x - 60, c.y, c.x + 60, c.y);
  ptr_drag(c.x + 60, c.y, c.x - 60, c.y);
  ptr_drag(c.x, c.y - 12, c.x, c.y + 20, 4);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_string_publish_count(), "a swipe selected a button");
  ptr_press(c.x, c.y);  // a tap with a little finger roll still selects
  ptr_move(c.x + 9, c.y + 7);
  ptr_release();
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());
  TEST_ASSERT_EQUAL_STRING("Leave", fake_nt4_last_string_published());
  sel_page_down();
}

// BEHAVIOR: PAGE-032
static void test_a_touch_that_only_woke_a_dark_screen_does_not_select_a_group_button(void) {
  grp_page_up({"Do Nothing", "Leave", "Score 2 Center"});
  fake_nt4_reset_string_publishes();
  lv_click_guard_set_dark_touch_source(sel_dark_source);
  g_sel_dark = true;
  ptr_tap(center(grp_button(0, 1)));
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_string_publish_count(),
                                 "a dark-wake touch selected a button");
  g_sel_dark = false;
  ptr_tap(center(grp_button(0, 1)));
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());
  sel_page_down();
  g_sel_dark = false;
}

// A tap does nothing (and the group is dimmed) until connected, the clock is synced and a publisher exists.
// BEHAVIOR: PAGE-036
static void test_a_button_tap_publishes_nothing_until_connected_synced_and_a_publisher_exists(
    void) {
  sel_fresh_link();
  set_nt4_clock_synced(false);
  sel_set_options({"A", "B", "C"});
  {
    NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase, SelectableMode::kButtonGroup);
    w.poll();
    lv_obj_t *group = lv_obj_get_child(w.object(), 1);
    TEST_ASSERT_EQUAL_UINT32(3, lv_obj_get_child_count(group));
    // Clock not synced: dimmed, ignored.
    TEST_ASSERT_TRUE(w.select_direct(1) == SelectableTapResult::kIgnored);
    lv_obj_send_event(lv_obj_get_child(group, 1), LV_EVENT_CLICKED, nullptr);
    TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());
    TEST_ASSERT_EQUAL_INT(LV_OPA_60,
                          lv_obj_get_style_text_opa(lv_obj_get_child(group, 1), LV_PART_MAIN));

    set_nt4_clock_synced(true);
    fake_nt4_set_status("Retrying");  // disconnected
    w.poll();
    TEST_ASSERT_TRUE(w.select_direct(1) == SelectableTapResult::kIgnored);
    TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());

    fake_nt4_set_status("Connected");
    w.poll();
    TEST_ASSERT_EQUAL_INT(LV_OPA_COVER,
                          lv_obj_get_style_text_opa(lv_obj_get_child(group, 1), LV_PART_MAIN));
    TEST_ASSERT_TRUE(w.select_direct(3) == SelectableTapResult::kBadIndex);  // no such button
    TEST_ASSERT_TRUE(w.select_direct(99) == SelectableTapResult::kBadIndex);
    TEST_ASSERT_TRUE(w.select_direct(1) == SelectableTapResult::kSent);
    TEST_ASSERT_EQUAL_UINT(1, fake_nt4_string_publish_count());
    TEST_ASSERT_EQUAL_STRING("B", fake_nt4_last_string_published());
    // A group never opens a picker, whatever asks.
    const uint32_t top = lv_obj_get_child_count(lv_layer_top());
    TEST_ASSERT_FALSE(w.request_open());
    TEST_ASSERT_FALSE(w.picker_open());
    TEST_ASSERT_EQUAL_UINT32(top, lv_obj_get_child_count(lv_layer_top()));
  }
  // A group built without a publisher: nothing can be sent.
  fake_nt4_set_string_publisher_pool_full(true);
  {
    NT4Selectable w(lv_screen_active(), "Auto Selectable", kAutoBase, SelectableMode::kButtonGroup);
    w.poll();
    fake_nt4_reset_string_publishes();
    TEST_ASSERT_TRUE(w.select_direct(0) == SelectableTapResult::kIgnored);
    TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());
  }
  sel_teardown_link();
}

// A selectable's own entry point is untouched by the group's: select_direct() only works in group mode.
// BEHAVIOR: PAGE-036
static void test_a_selectable_cannot_select_directly_and_a_group_cannot_open_a_picker(void) {
  sel_fresh_link();
  sel_set_options({"A", "B", "C"});
  NT4Selectable selectable(lv_screen_active(), "Auto Selectable", kAutoBase);
  selectable.poll();
  TEST_ASSERT_TRUE(selectable.select_direct(0) == SelectableTapResult::kIgnored);
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_string_publish_count());
  TEST_ASSERT_TRUE(selectable.request_open());  // the selectable still opens its picker
  selectable.close_picker();
  sel_teardown_link();
}

// A page with groups follows a display rotation through page_manager_poll(): the same widgets and buttons,
// re-flowed vertically in portrait, one row per option, and horizontally again after.
// BEHAVIOR: PAGE-034, PAGE-009
static void test_a_page_of_button_groups_re_flows_when_the_display_rotates(void) {
  grp_page_up({"Do Nothing", "Leave", "Score 2 Center", "Defense"});
  fake_nt4_set_string(kAutoValue, "Leave");
  page_manager_poll();
  run_lvgl(50);
  lv_obj_t *root = grp_root(0);
  lv_obj_t *button1 = grp_button(0, 1);
  const size_t subscriptions = fake_nt4_subscription_count();
  const unsigned live = fake_nt4_string_publisher_live_count();

  lv_area_t a0, a1;
  lv_obj_get_coords(grp_button(0, 0), &a0);
  lv_obj_get_coords(grp_button(0, 1), &a1);
  TEST_ASSERT_TRUE_MESSAGE(a1.x1 > a0.x1 && a1.y1 == a0.y1, "landscape: not left to right");

  lv_display_t *display = lv_display_get_default();
  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_90);
  page_manager_poll();
  run_lvgl(100);
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_EQUAL_PTR_MESSAGE(root, grp_root(0), "a rotation rebuilt the widget");
  TEST_ASSERT_EQUAL_PTR(button1, grp_button(0, 1));
  TEST_ASSERT_EQUAL_size_t(subscriptions, fake_nt4_subscription_count());
  TEST_ASSERT_EQUAL_UINT(live, fake_nt4_string_publisher_live_count());
  lv_obj_get_coords(grp_button(0, 0), &a0);
  lv_obj_get_coords(grp_button(0, 1), &a1);
  TEST_ASSERT_TRUE_MESSAGE(a1.y1 > a0.y1 && a1.x1 == a0.x1,
                           "portrait: not top to bottom, one per row");
  // Every button spans the group, and the rows are equal.
  lv_area_t group;
  lv_obj_get_coords(grp_group(0), &group);
  TEST_ASSERT_EQUAL_INT32(lv_area_get_width(&group), lv_obj_get_width(grp_button(0, 3)));
  TEST_ASSERT_INT32_WITHIN(1, lv_obj_get_height(grp_button(0, 0)),
                           lv_obj_get_height(grp_button(0, 3)));
  // The key sits above the buttons.
  lv_area_t key;
  lv_obj_get_coords(lv_obj_get_child(root, 0), &key);
  TEST_ASSERT_TRUE(key.y2 < a0.y1);
  // Still the selection, still tappable (a synthetic click: pointer coordinates are raw panel ones).
  TEST_ASSERT_TRUE(grp_color(grp_button(0, 1), lv_theme_canary::accent_dark()));
  fake_nt4_reset_string_publishes();
  lv_obj_send_event(grp_button(0, 3), LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_STRING("Defense", fake_nt4_last_string_published());

  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  page_manager_poll();
  run_lvgl(100);
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_EQUAL_PTR(button1, grp_button(0, 1));
  lv_obj_get_coords(grp_button(0, 0), &a0);
  lv_obj_get_coords(grp_button(0, 1), &a1);
  TEST_ASSERT_TRUE_MESSAGE(a1.x1 > a0.x1 && a1.y1 == a0.y1,
                           "back in landscape: not left to right again");
  sel_page_down();
}

// Four groups of four 31-byte options fit the LVGL pool with room to spare and return all of it.
// BEHAVIOR: PAGE-034, PERF-004
static void test_four_button_groups_of_four_long_options_fit_the_lvgl_pool_and_return_it(void) {
  page_manager_register_custom_pages(g_grp_four_page, 1);
  page_manager_register_camera_pages(nullptr, 0);
  std::vector<std::string> names;
  for (int i = 0; i < 4; ++i) {
    names.push_back("Option name that is long no. " + std::to_string(i % 10));
  }
  std::vector<const char *> items;
  for (const auto &n : names) {
    items.push_back(n.c_str());
  }
  show_disconnected();
  sel_fresh_link();
  for (int w = 0; w < 4; ++w) {
    fake_nt4_set_string_array(kFourOptions[w], items.data(), items.size());
  }
  lv_mem_monitor_t before, open;
  lv_mem_monitor(&before);
  show("Custom:FourGroups");
  page_manager_poll();
  run_lvgl(100);
  lv_mem_monitor(&open);
  const size_t used = before.free_size - open.free_size;
  std::printf(
      "[heap] page with 4 button groups of 4 options: %zu bytes of the pool (free %zu -> %zu)\n",
      used, before.free_size, open.free_size);
  assert_heap_healthy("4 button groups");
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(48 * 1024, used,
                                       "a four-group page takes too much of the pool");
  show_disconnected();
  sel_teardown_link();
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(
      256, before.free_size > after.free_size ? before.free_size - after.free_size : 0,
      "building and destroying button groups leaked pool memory");
  page_manager_register_custom_pages(nullptr, 0);
}

// --- Pre-Match -----------------------------------------------------------------

namespace {

lv_obj_t *find_label_object(lv_obj_t *obj, const char *text) {
  if (lv_obj_check_type(obj, &lv_label_class) && std::strcmp(lv_label_get_text(obj), text) == 0) {
    return obj;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    if (lv_obj_t *found = find_label_object(lv_obj_get_child(obj, static_cast<int32_t>(i)), text)) {
      return found;
    }
  }
  return nullptr;
}

void pre_match_reset() {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  auto_selectable_discovery_reset();
  fake_nt4_clear_all_strings();
  show_disconnected();
}

}  // namespace

// BEHAVIOR: PAGE-040, PAGE-041
static void test_pre_match_swaps_its_status_card_for_the_selectable_once_one_is_found(void) {
  pre_match_reset();
  const size_t idle = fake_nt4_subscription_count();

  show("Pre-Match");
  // The ControlWord and the "/Tunables/" search.
  TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());
  TEST_ASSERT_TRUE(has_label(page_container(), "None found"));
  TEST_ASSERT_TRUE(has_label(page_container(), "Code Running"));
  TEST_ASSERT_TRUE(has_label(page_container(), "DS Link"));
  TEST_ASSERT_TRUE(has_label(page_container(), "FMS Link"));
  TEST_ASSERT_TRUE(has_label(page_container(), "Alert Count"));
  const uint32_t changes = page_manager_page_change_count();

  fake_nt4_set_string("/Tunables/Auto Selectable/.type", "Selectable");
  g_tick_skew_ms += 6000;  // past the rescan interval
  page_manager_poll();     // the scan finds it
  page_manager_poll();     // ... and the page is rebuilt around it
  TEST_ASSERT_EQUAL_STRING("/Tunables/Auto Selectable", auto_selectable_base());
  TEST_ASSERT_FALSE(has_label(page_container(), "None found"));
  TEST_ASSERT_TRUE_MESSAGE(has_label(page_container(), "Auto"),
                           "the selectable's card is on the page");
  TEST_ASSERT_TRUE(has_label(page_container(), "Alert Count"));
  // The search prefix is gone and the selectable's own "<base>/" is in: still three.
  TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(changes, page_manager_page_change_count(),
                                   "rebuilding in place is not a page change");
  TEST_ASSERT_EQUAL_STRING("Pre-Match", page_manager_active_page_key());

  // Leaving gives everything back; coming back builds the selectable at once, with no search.
  show_disconnected();
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  show("Pre-Match");
  TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());
  TEST_ASSERT_FALSE(has_label(page_container(), "None found"));
  show_disconnected();
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  pre_match_reset();
}

// BEHAVIOR: PAGE-041
static void test_leaving_pre_match_before_a_selectable_is_found_releases_the_search(void) {
  pre_match_reset();
  const size_t idle = fake_nt4_subscription_count();
  for (int cycle = 0; cycle < 3; ++cycle) {
    show("Pre-Match");
    for (int i = 0; i < 10; ++i) {
      page_manager_poll();
    }
    TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());
    show("Radio");
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle + expected_topics("Radio"), fake_nt4_subscription_count(),
                                     "the search outlived the page");
  }
  show_disconnected();
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  TEST_ASSERT_NULL(auto_selectable_base());
}

// The double-tap exemption (PAGE-020): the last touch landing on the Alert Count card counts as on an
// actionable widget, so a double tap there is two taps and never opens the diagnostics page.
// BEHAVIOR: PAGE-042, PAGE-020
static void test_the_last_touch_is_on_a_long_press_owner_when_it_landed_on_the_alert_count_card(
    void) {
  pre_match_reset();
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  show("Pre-Match");
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *card = lv_obj_get_parent(find_label_object(page_container(), "Alert Count"));
  lv_area_t area;
  lv_obj_get_coords(card, &area);

  scripted_pointer();
  g_pointer_sets_point_on_release = false;  // like the real touch driver
  const auto tap_at = [](int32_t x, int32_t y) {
    g_pointer_x = x;
    g_pointer_y = y;
    g_pointer_down = true;
    run_lvgl(60);
    g_pointer_down = false;
    run_lvgl(60);
  };
  tap_at((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2);
  TEST_ASSERT_TRUE_MESSAGE(page_manager_last_touch_is_on_long_press_owner(),
                           "a tap on the Alert Count card");
  // A tap lands on the Alerts page now; come back and touch a status box instead.
  show("Pre-Match");
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *box = lv_obj_get_parent(find_label_object(page_container(), "DS Link"));
  lv_obj_get_coords(box, &area);
  tap_at((area.x1 + area.x2) / 2, (area.y1 + area.y2) / 2);
  TEST_ASSERT_FALSE_MESSAGE(page_manager_last_touch_is_on_long_press_owner(),
                            "a tap on a status box");

  g_pointer_sets_point_on_release = true;
  pre_match_reset();
}

// BEHAVIOR: PAGE-042
static void test_tapping_alert_count_opens_the_alerts_page(void) {
  pre_match_reset();
  show("Pre-Match");
  lv_obj_t *label = find_label_object(page_container(), "Alert Count");
  TEST_ASSERT_NOT_NULL(label);
  lv_obj_t *card = lv_obj_get_parent(label);
  TEST_ASSERT_TRUE(lv_obj_has_flag(card, LV_OBJ_FLAG_CLICKABLE));

  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  page_manager_poll();  // the active-page write lands as the next switch
  TEST_ASSERT_EQUAL_STRING("Alerts", page_manager_active_page_key());
  pre_match_reset();
}

// --- The writable widgets: toggle switch and number slider -------------------------------------
// Built through the real page_manager on a custom page, against the fake NT4 link (which records
// every boolean / double the code under test publishes). Synthetic LVGL events drive the exact
// sequences; the pointer-driven ones use the scripted pointer defined above.

namespace {

constexpr const char *kToggleTopic = "/Tunables/Shooter/Enabled";
constexpr const char *kSliderTopic = "/Tunables/Shooter/Rpm";

// The one widget of the page under test, and its parts.
lv_obj_t *write_card() {
  return lv_obj_get_child(page_container(), 0);
}
lv_obj_t *toggle_picture(lv_obj_t *card) {
  return lv_obj_get_child(card, 1);
}
lv_obj_t *slider_bar(lv_obj_t *card) {
  return lv_obj_get_child(card, 1);
}
lv_obj_t *slider_reading(lv_obj_t *card) {
  return lv_obj_get_child(lv_obj_get_child(card, 0), 1);
}

bool toggle_is_on(lv_obj_t *card) {
  return lv_obj_has_state(toggle_picture(card), LV_STATE_CHECKED);
}

// A drag as LVGL sends it to a slider: press, a position (the bar's own value) with VALUE_CHANGED, release.
void slider_press(lv_obj_t *bar) {
  lv_obj_send_event(bar, LV_EVENT_PRESSED, nullptr);
}
void slider_move(lv_obj_t *bar, int32_t position) {
  lv_bar_set_value(bar, position, LV_ANIM_OFF);
  lv_obj_send_event(bar, LV_EVENT_VALUE_CHANGED, nullptr);
}
void slider_release(lv_obj_t *bar) {
  lv_obj_send_event(bar, LV_EVENT_RELEASED, nullptr);
}

// Connected, clock synced, a custom page with a toggle (or a 0..100 slider in whole numbers) on screen.
lv_obj_t *write_page_up(const char *key, WidgetType type, bool synced = true) {
  static WidgetDescriptor widgets[1];
  static PageDescriptor pages[1];
  widgets[0] = {type == WidgetType::kNT4ToggleSwitch ? kToggleTopic : kSliderTopic,
                type == WidgetType::kNT4ToggleSwitch ? "Enabled" : "Rpm",
                type,
                0,
                0,
                8,
                1};
  widgets[0].min_value = 0.0;
  widgets[0].max_value = 100.0;
  widgets[0].decimals = 0;
  pages[0] = {key, 8, 4, widgets, 1};
  page_manager_register_custom_pages(pages, 1);
  page_manager_register_camera_pages(nullptr, 0);
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  fake_nt4_clear_bool();
  fake_nt4_clear_numeric_values();
  page_modal_reset();
  show(key);
  set_nt4_clock_synced(synced);
  fake_nt4_reset_bool_publishes();
  fake_nt4_reset_double_publishes();
  lv_obj_update_layout(lv_screen_active());
  return write_card();
}

void write_page_down() {
  g_pointer_sets_point_on_release = true;
  g_pointer_down = false;
  lv_click_guard_set_dark_touch_source(nullptr);
  g_sel_dark = false;
  set_nt4_clock_synced(false);
  fake_nt4_clear_bool();
  fake_nt4_clear_numeric_values();
  fake_nt4_set_status("Connected");
  page_modal_reset();
  show_disconnected();
  page_manager_register_custom_pages(nullptr, 0);
}

}  // namespace

// BEHAVIOR: PAGE-043
static void test_a_toggle_switch_is_dimmed_until_a_value_is_known(void) {
  lv_obj_t *card = write_page_up("Custom:ToggleDim", WidgetType::kNT4ToggleSwitch);
  lv_obj_t *picture = toggle_picture(card);
  TEST_ASSERT_EQUAL_INT_MESSAGE(LV_OPA_40, lv_obj_get_style_opa(picture, LV_PART_MAIN),
                                "unknown must look dimmed");
  TEST_ASSERT_FALSE(toggle_is_on(card));
  fake_nt4_set_bool(kToggleTopic, true);
  page_manager_poll();
  TEST_ASSERT_EQUAL_INT(LV_OPA_COVER, lv_obj_get_style_opa(picture, LV_PART_MAIN));
  TEST_ASSERT_TRUE(toggle_is_on(card));
  fake_nt4_set_bool(kToggleTopic, false);
  page_manager_poll();
  TEST_ASSERT_FALSE(toggle_is_on(card));
  write_page_down();
}

// BEHAVIOR: PAGE-043
static void test_a_toggle_switch_tap_writes_the_opposite_and_a_stale_cache_never_reverts_it(void) {
  lv_obj_t *card = write_page_up("Custom:ToggleTap", WidgetType::kNT4ToggleSwitch);
  fake_nt4_set_bool(kToggleTopic, false);  // the robot's value, which the server will never correct
  page_manager_poll();
  TEST_ASSERT_FALSE(toggle_is_on(card));

  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_bool_publish_count());
  TEST_ASSERT_TRUE_MESSAGE(fake_nt4_last_bool_published(), "off -> on writes true");
  TEST_ASSERT_TRUE_MESSAGE(toggle_is_on(card),
                           "the tap must show at once (the server never echoes it)");

  for (int i = 0; i < 5; ++i) {  // stale polls: the cache still holds false at the old generation
    page_manager_poll();
    fake_advance_time_ms(300);
  }
  TEST_ASSERT_TRUE_MESSAGE(toggle_is_on(card), "a stale cached value reverted the switch");

  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_bool_publish_count());
  TEST_ASSERT_FALSE(fake_nt4_last_bool_published());
  TEST_ASSERT_FALSE(toggle_is_on(card));

  // The robot changing it (a different client, or its own logic) is an ordinary update and wins.
  fake_nt4_set_bool(kToggleTopic, true);
  page_manager_poll();
  TEST_ASSERT_TRUE(toggle_is_on(card));
  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_FALSE_MESSAGE(fake_nt4_last_bool_published(),
                            "a tap writes the opposite of what the robot said");
  write_page_down();
}

// BEHAVIOR: PAGE-043
static void test_a_toggle_tap_does_nothing_until_connected_synced_and_a_publisher_exists(void) {
  lv_obj_t *card =
      write_page_up("Custom:ToggleSync", WidgetType::kNT4ToggleSwitch, /*synced=*/false);
  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_bool_publish_count(),
                                 "published with an unsynced clock");
  TEST_ASSERT_FALSE_MESSAGE(toggle_is_on(card), "an ignored tap changed the switch");

  set_nt4_clock_synced(true);
  fake_nt4_set_status("Retrying");  // synced flag stale, but the link is down
  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_bool_publish_count());
  TEST_ASSERT_FALSE(toggle_is_on(card));

  // Once both hold, the very next tap acts, and it is a "true" (the ignored ones left no echo behind).
  fake_nt4_set_status("Connected");
  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_bool_publish_count());
  TEST_ASSERT_TRUE(fake_nt4_last_bool_published());
  write_page_down();
}

// BEHAVIOR: DISP-022
static void test_a_toggle_tap_does_nothing_while_the_board_is_contact_locked(void) {
  lv_obj_t *card = write_page_up("Custom:ToggleLocked", WidgetType::kNT4ToggleSwitch);
  robot_contact::detail::g_locked = true;  // the robot is enabled
  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_bool_publish_count(), "a locked board published");
  TEST_ASSERT_FALSE_MESSAGE(toggle_is_on(card), "an ignored tap changed the switch");

  robot_contact::detail::g_locked = false;  // disabled again: the very next tap acts
  lv_obj_send_event(card, LV_EVENT_CLICKED, nullptr);
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_bool_publish_count());
  write_page_down();
}

// BEHAVIOR: PAGE-043
static void
test_a_swipe_or_a_dark_wake_touch_never_flips_a_toggle_and_a_double_tap_is_not_navigation(void) {
  lv_obj_t *card = write_page_up("Custom:ToggleTouch", WidgetType::kNT4ToggleSwitch);
  const lv_point_t c = center(card);

  ptr_drag(c.x - 100, c.y, c.x + 100, c.y);
  ptr_drag(c.x, c.y - 15, c.x, c.y + 15, 4);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_bool_publish_count(), "a swipe flipped the switch");

  lv_click_guard_set_dark_touch_source(sel_dark_source);
  g_sel_dark = true;
  ptr_tap(c);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_bool_publish_count(),
                                 "a dark-wake touch flipped the switch");
  g_sel_dark = false;

  ptr_tap(c);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, fake_nt4_bool_publish_count(), "a tap must still flip it");
  TEST_ASSERT_TRUE(fake_nt4_last_bool_published());
  // A double tap on it is two flips, never the diagnostics shortcut: the touch is on an actionable widget.
  TEST_ASSERT_TRUE(page_manager_last_touch_is_on_long_press_owner());
  write_page_down();
}

// BEHAVIOR: PAGE-044
static void test_a_number_slider_shows_the_robots_value_with_its_unit(void) {
  static WidgetDescriptor widgets[] = {
      {kSliderTopic, "Rpm", WidgetType::kNT4NumberSlider, 0, 0, 8, 1}};
  widgets[0].min_value = 0.0;
  widgets[0].max_value = 5000.0;
  widgets[0].decimals = 0;
  widgets[0].unit = " rpm";
  static const PageDescriptor custom[] = {{"Custom:SliderRead", 8, 4, widgets, 1}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  lv_display_set_rotation(lv_display_get_default(), LV_DISPLAY_ROTATION_0);
  fake_nt4_clear_numeric_values();
  show("Custom:SliderRead");
  lv_obj_t *card = write_card();
  TEST_ASSERT_EQUAL_STRING_MESSAGE("--", lv_label_get_text(slider_reading(card)),
                                   "nothing seen yet");

  fake_nt4_set_numeric_values(kSliderTopic, true, 2500.0, false, 0);
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("2500 rpm", lv_label_get_text(slider_reading(card)));
  TEST_ASSERT_EQUAL_INT32(
      500, lv_bar_get_value(slider_bar(card)));  // half way along the 0..1000 bar scale

  fake_nt4_set_numeric_values(kSliderTopic, false, 0.0, true, 5000);  // an int topic works too
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("5000 rpm", lv_label_get_text(slider_reading(card)));
  TEST_ASSERT_EQUAL_INT32(1000, lv_bar_get_value(slider_bar(card)));
  write_page_down();
}

// BEHAVIOR: PAGE-045
static void test_a_slider_drag_publishes_snapped_values_and_the_release_the_final_one(void) {
  lv_obj_t *card = write_page_up("Custom:SliderDrag", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);

  slider_press(bar);
  slider_move(bar, 333);  // 33.3 % of a 0..100 slider in whole numbers: 33
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_DOUBLE(33.0, fake_nt4_last_double_published());
  TEST_ASSERT_EQUAL_STRING(kSliderTopic, fake_nt4_last_double_published_topic());
  TEST_ASSERT_EQUAL_STRING("33", lv_label_get_text(slider_reading(card)));

  slider_move(bar,
              600);  // 20 ms later (the finger is still moving): held back, the display follows
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_STRING("60", lv_label_get_text(slider_reading(card)));

  fake_advance_time_ms(NumberSliderState::kSendIntervalMs);
  slider_move(bar, 700);  // the interval has passed: published live
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_DOUBLE(70.0, fake_nt4_last_double_published());

  slider_move(bar, 910);  // held back again...
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_double_publish_count());
  slider_release(bar);  // ...so the release sends the final value
  TEST_ASSERT_EQUAL_UINT_MESSAGE(3, fake_nt4_double_publish_count(), "the final value was lost");
  TEST_ASSERT_EQUAL_DOUBLE(91.0, fake_nt4_last_double_published());
  write_page_down();
}

// BEHAVIOR: DISP-022
static void test_a_slider_never_publishes_while_the_board_is_contact_locked(void) {
  lv_obj_t *card = write_page_up("Custom:SliderLocked", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);
  robot_contact::detail::g_locked = true;  // the robot is enabled
  slider_press(bar);
  slider_move(bar, 500);
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_double_publish_count(), "a locked board published");
  robot_contact::detail::g_locked = false;
  write_page_down();
}

// BEHAVIOR: DISP-022
static void test_a_slider_drag_stops_and_snaps_back_when_the_board_locks_mid_drag(void) {
  lv_obj_t *card = write_page_up("Custom:SliderMidLock", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);
  fake_nt4_set_numeric_values(kSliderTopic, true, 40.0, false, 0);
  page_manager_poll();
  TEST_ASSERT_EQUAL_INT32(400, lv_bar_get_value(bar));  // the robot's 40 on the 0..1000 bar

  slider_press(bar);
  slider_move(bar, 300);  // unlocked so far: the drag is live and publishes
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_DOUBLE(30.0, fake_nt4_last_double_published());

  robot_contact::detail::g_locked = true;  // the robot is enabled mid-drag
  fake_advance_time_ms(NumberSliderState::kSendIntervalMs);
  slider_move(bar, 600);
  slider_release(bar);
  robot_contact::detail::g_locked = false;  // before the asserts: never leave later tests locked

  TEST_ASSERT_EQUAL_UINT_MESSAGE(1, fake_nt4_double_publish_count(),
                                 "the drag kept publishing after the board locked");
  // The bar falls back to the last value the finger got accepted, not where the dead drag left it.
  TEST_ASSERT_EQUAL_INT32_MESSAGE(300, lv_bar_get_value(bar), "the locked move echoed");
  TEST_ASSERT_EQUAL_STRING("30", lv_label_get_text(slider_reading(card)));

  slider_press(bar);  // a fresh gesture is required, and it works again
  fake_advance_time_ms(NumberSliderState::kSendIntervalMs);
  slider_move(bar, 800);
  TEST_ASSERT_EQUAL_UINT(2, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_DOUBLE(80.0, fake_nt4_last_double_published());
  write_page_down();
}

// BEHAVIOR: PAGE-045
static void test_a_slider_dragged_with_the_pointer_publishes_its_final_value(void) {
  lv_obj_t *card = write_page_up("Custom:SliderPtr", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);
  lv_area_t a;
  lv_obj_get_coords(bar, &a);
  const int32_t y = (a.y1 + a.y2) / 2;
  const int32_t w = a.x2 - a.x1;

  ptr_press(a.x1 + w / 10, y);
  ptr_move(a.x1 + w / 2, y);
  ptr_move(a.x1 + w * 9 / 10, y);
  ptr_release();
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_TRUE_MESSAGE(fake_nt4_double_publish_count() >= 2, "a real drag published nothing");
  const double expected = number_slider::value_from_position(lv_bar_get_value(bar), 0.0, 100.0, 0);
  TEST_ASSERT_EQUAL_DOUBLE_MESSAGE(expected, fake_nt4_last_double_published(),
                                   "the last write is not where the slider ended");
  TEST_ASSERT_TRUE_MESSAGE(expected > 70.0, "the finger ended near the right end");
  write_page_down();
}

// BEHAVIOR: PAGE-045
static void test_a_press_that_does_not_move_a_slider_publishes_nothing(void) {
  lv_obj_t *card = write_page_up("Custom:SliderStill", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);
  fake_nt4_set_numeric_values(kSliderTopic, true, 40.0, false, 0);
  page_manager_poll();

  slider_press(bar);
  slider_move(bar, 400);  // right where it already is
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_STRING("40", lv_label_get_text(slider_reading(card)));
  write_page_down();
}

// BEHAVIOR: PAGE-045
static void
test_a_slider_ignores_touches_until_connected_synced_and_a_publisher_exists_and_snaps_back(void) {
  lv_obj_t *card =
      write_page_up("Custom:SliderSync", WidgetType::kNT4NumberSlider, /*synced=*/false);
  lv_obj_t *bar = slider_bar(card);
  fake_nt4_set_numeric_values(kSliderTopic, true, 20.0, false, 0);
  page_manager_poll();

  slider_press(bar);  // connected, but no clock offset yet
  slider_move(bar, 800);
  TEST_ASSERT_EQUAL_INT32_MESSAGE(200, lv_bar_get_value(bar), "an ignored drag moved the slider");
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_double_publish_count(),
                                 "published with an unsynced clock");
  TEST_ASSERT_EQUAL_STRING("20", lv_label_get_text(slider_reading(card)));

  set_nt4_clock_synced(true);
  fake_nt4_set_status("Retrying");  // synced flag stale, link down
  slider_press(bar);
  slider_move(bar, 800);
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_INT32(200, lv_bar_get_value(bar));

  fake_nt4_set_status("Connected");
  slider_press(bar);
  slider_move(bar, 800);
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_DOUBLE(80.0, fake_nt4_last_double_published());
  write_page_down();
}

// BEHAVIOR: PAGE-045
static void test_a_slider_with_no_publisher_never_writes_and_keeps_its_reading(void) {
  fake_nt4_set_double_publisher_pool_full(true);
  lv_obj_t *card = write_page_up("Custom:SliderNoPub", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);
  fake_nt4_set_numeric_values(kSliderTopic, true, 55.0, false, 0);
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("55", lv_label_get_text(slider_reading(card)));  // still a readout
  slider_press(bar);
  slider_move(bar, 900);
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT(0, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_INT32(550, lv_bar_get_value(bar));
  fake_nt4_set_double_publisher_pool_full(false);
  write_page_down();
}

// BEHAVIOR: PAGE-045
static void test_a_touch_that_only_woke_a_dark_screen_never_moves_a_slider(void) {
  lv_obj_t *card = write_page_up("Custom:SliderDark", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);
  fake_nt4_set_numeric_values(kSliderTopic, true, 30.0, false, 0);
  page_manager_poll();

  lv_click_guard_set_dark_touch_source(sel_dark_source);
  g_sel_dark = true;
  slider_press(bar);
  slider_move(bar, 900);
  TEST_ASSERT_EQUAL_INT32(300, lv_bar_get_value(bar));
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, fake_nt4_double_publish_count(),
                                 "a dark-wake touch moved the slider");

  g_sel_dark = false;  // the next touch is an ordinary one
  slider_press(bar);
  slider_move(bar, 900);
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT(1, fake_nt4_double_publish_count());
  TEST_ASSERT_EQUAL_DOUBLE(90.0, fake_nt4_last_double_published());

  // A touch that only turns out to be dark after it began (the flag lags the press) stops at once.
  slider_press(bar);
  slider_move(bar, 100);
  const unsigned before = fake_nt4_double_publish_count();
  g_sel_dark = true;
  slider_move(bar, 200);
  slider_release(bar);
  TEST_ASSERT_EQUAL_UINT(before, fake_nt4_double_publish_count());
  write_page_down();
}

// BEHAVIOR: PAGE-045
static void test_the_finger_wins_over_a_robot_value_mid_drag_and_the_drag_survives_a_stale_cache(
    void) {
  lv_obj_t *card = write_page_up("Custom:SliderRobot", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);
  fake_nt4_set_numeric_values(kSliderTopic, true, 10.0, false, 0);
  page_manager_poll();

  slider_press(bar);
  slider_move(bar, 600);
  fake_nt4_set_numeric_values(kSliderTopic, true, 15.0, false,
                              0);  // the robot says something mid-drag
  page_manager_poll();
  TEST_ASSERT_EQUAL_INT32_MESSAGE(600, lv_bar_get_value(bar), "a robot value fought the finger");
  slider_release(bar);

  for (int i = 0; i < 4; ++i) {  // the cache holds the robot's 15 at an already-seen generation
    page_manager_poll();
    fake_advance_time_ms(300);
  }
  TEST_ASSERT_EQUAL_INT32_MESSAGE(600, lv_bar_get_value(bar),
                                  "a stale cached value reverted the drag");

  fake_nt4_set_numeric_values(kSliderTopic, true, 75.0, false, 0);  // the robot's answer arrives
  page_manager_poll();
  TEST_ASSERT_EQUAL_INT32(750, lv_bar_get_value(bar));
  TEST_ASSERT_EQUAL_STRING("75", lv_label_get_text(slider_reading(card)));
  write_page_down();
}

// BEHAVIOR: PAGE-046
static void test_a_drag_on_a_slider_holds_navigation_off_while_down_and_for_the_holdoff_after(
    void) {
  lv_obj_t *card = write_page_up("Custom:SliderNav", WidgetType::kNT4NumberSlider);
  lv_obj_t *bar = slider_bar(card);
  TEST_ASSERT_FALSE(page_modal_active());

  lv_area_t a;
  lv_obj_get_coords(bar, &a);
  const int32_t y = (a.y1 + a.y2) / 2;
  ptr_press(a.x1 + 20, y);
  TEST_ASSERT_TRUE_MESSAGE(page_modal_is_open(),
                           "the finger is on the slider: navigation must be off");
  TEST_ASSERT_TRUE(page_modal_suppress_navigation(clock_ms()));
  ptr_move(a.x2 - 20, y);  // a horizontal drag the touch tracker would call a swipe
  TEST_ASSERT_TRUE(page_modal_suppress_navigation(clock_ms()));
  ptr_release();
  TEST_ASSERT_FALSE(page_modal_is_open());
  TEST_ASSERT_TRUE_MESSAGE(page_modal_suppress_navigation(clock_ms()),
                           "the swipe the tracker reports at the lift must still be ignored");

  fake_advance_time_ms(SelectableLimits::kNavigationHoldoffMs + 50);
  TEST_ASSERT_FALSE(page_modal_suppress_navigation(clock_ms()));
  TEST_ASSERT_FALSE(page_modal_active());

  // A tap anywhere else on the page is not held off.
  ptr_tap({a.x2 + 40, a.y2 + 120});
  TEST_ASSERT_FALSE(page_modal_suppress_navigation(clock_ms()));
  write_page_down();
}

// BEHAVIOR: PAGE-046
static void test_a_page_change_with_the_finger_on_a_slider_still_balances_the_navigation_gate(
    void) {
  lv_obj_t *card = write_page_up("Custom:SliderGone", WidgetType::kNT4NumberSlider);
  slider_press(slider_bar(card));
  TEST_ASSERT_TRUE(page_modal_is_open());
  show_disconnected();  // the page (and the slider under the finger) is destroyed
  TEST_ASSERT_FALSE_MESSAGE(page_modal_is_open(), "a destroyed slider left the gate open");
  TEST_ASSERT_TRUE(page_modal_suppress_navigation(clock_ms()));  // it still owes the hold-off
  fake_advance_time_ms(SelectableLimits::kNavigationHoldoffMs + 50);
  TEST_ASSERT_FALSE(page_modal_suppress_navigation(clock_ms()));
  write_page_down();
}

// BEHAVIOR: PAGE-043, PAGE-044
static void test_a_toggle_and_a_slider_take_one_subscription_and_one_publisher_each_and_return_them(
    void) {
  static WidgetDescriptor widgets[] = {
      {kToggleTopic, "Enabled", WidgetType::kNT4ToggleSwitch, 0, 0, 4, 1},
      {kSliderTopic, "Rpm", WidgetType::kNT4NumberSlider, 0, 1, 4, 1},
  };
  widgets[1].max_value = 100.0;
  static const PageDescriptor custom[] = {{"Custom:WriteBalance", 8, 4, widgets, 2}};
  page_manager_register_custom_pages(custom, 1);
  page_manager_register_camera_pages(nullptr, 0);
  show_disconnected();
  const size_t idle = fake_nt4_subscription_count();
  const unsigned live_before = fake_nt4_double_publisher_live_count();
  const unsigned starts_before = fake_nt4_double_publisher_start_count();
  const unsigned stops_before = fake_nt4_double_publisher_stop_count();

  for (int cycle = 0; cycle < 3; ++cycle) {
    show("Custom:WriteBalance");
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle + 2, fake_nt4_subscription_count(),
                                     "each takes exactly its own leaf topic");
    TEST_ASSERT_EQUAL_UINT(live_before + 1, fake_nt4_double_publisher_live_count());
    show_disconnected();
    TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, fake_nt4_subscription_count(), "a subscription leaked");
    TEST_ASSERT_EQUAL_UINT_MESSAGE(live_before, fake_nt4_double_publisher_live_count(),
                                   "a publisher leaked");
  }
  TEST_ASSERT_EQUAL_UINT(starts_before + 3, fake_nt4_double_publisher_start_count());
  TEST_ASSERT_EQUAL_UINT(stops_before + 3, fake_nt4_double_publisher_stop_count());
  page_manager_register_custom_pages(nullptr, 0);
}

// A drop switches to the "Connecting" splash whatever page was up and whatever
// /Canary/ActivePage still says (topic values survive a reconnect, so it is stale); the page
// stays that way for as long as NT4 is down (a requested page is not shown without a server);
// and the connection coming back lands on the requested page again.
// BEHAVIOR: CONN-006
static void test_a_disconnect_shows_the_connecting_page_until_the_connection_returns(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  const uint32_t before = page_manager_page_change_count();

  fake_nt4_set_status("Retrying");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING(PAGE_MANAGER_CONNECTING_PAGE_KEY, page_manager_active_page_key());
  TEST_ASSERT_EQUAL_UINT32(before + 1, page_manager_page_change_count());

  // Still down: a stale or new ActivePage request changes nothing, and nothing is rebuilt.
  fake_nt4_set_active_page("Field");
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
  }
  TEST_ASSERT_EQUAL_STRING(PAGE_MANAGER_CONNECTING_PAGE_KEY, page_manager_active_page_key());
  TEST_ASSERT_EQUAL_UINT32(before + 1, page_manager_page_change_count());

  // Back up: the page the topic names.
  fake_nt4_set_status("Connected");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_active_page_key());
  show("FMS");
}

// The System menu's Diagnostics row opens the diagnostics page locally (nothing is published to NT4)
// and leaving it goes back to the page it was opened over.
// BEHAVIOR: PAGE-017
static void test_diagnostics_opens_over_a_page_and_leaving_it_returns_there(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");

  const uint32_t before = page_manager_page_change_count();
  page_manager_show_diagnostics();
  TEST_ASSERT_EQUAL_STRING("diagnostics", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_UINT32(before + 1, page_manager_page_change_count());

  page_manager_leave_diagnostics();
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());

  // Each visit returns to the page it left.
  show("System");
  page_manager_show_diagnostics();
  page_manager_leave_diagnostics();
  TEST_ASSERT_EQUAL_STRING("System", page_manager_active_page_key());

  // Leaving when diagnostics is not on screen does nothing.
  const uint32_t unchanged = page_manager_page_change_count();
  page_manager_leave_diagnostics();
  TEST_ASSERT_EQUAL_STRING("System", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_UINT32(unchanged, page_manager_page_change_count());
  show("FMS");
}

// Diagnostics stays up through the NT4 connection changing, and through the robot's page requests;
// leaving it then goes where the connection state says.
// BEHAVIOR: CONN-007
static void test_diagnostics_stays_through_a_connection_change_and_leaving_follows_the_state(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);

  // Opened on the splash with no server: it stays, however long, and leaving returns to the splash.
  show_disconnected();
  page_manager_show_diagnostics();
  TEST_ASSERT_EQUAL_STRING("diagnostics", page_manager_active_page_key());
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
  }
  TEST_ASSERT_EQUAL_STRING("diagnostics", page_manager_active_page_key());
  page_manager_leave_diagnostics();
  TEST_ASSERT_EQUAL_STRING("Connecting", page_manager_active_page_key());

  // Opened on the splash, then the connection comes up and the robot names a page: the page does not
  // move until it is left, and leaving goes to the page the robot asked for.
  page_manager_show_diagnostics();
  const uint32_t before = page_manager_page_change_count();
  fake_nt4_set_active_page("Field");
  fake_nt4_set_status("Connected");
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
  }
  TEST_ASSERT_EQUAL_STRING("diagnostics", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_UINT32(before, page_manager_page_change_count());
  page_manager_leave_diagnostics();
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_active_page_key());

  // Opened while connected, then the robot changes its request and then the connection drops: still
  // there; leaving with no server goes to the splash.
  show("FMS");
  page_manager_show_diagnostics();
  fake_nt4_set_active_page("System");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("diagnostics", page_manager_active_page_key());
  fake_nt4_set_status("Idle");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("diagnostics", page_manager_active_page_key());
  page_manager_leave_diagnostics();
  TEST_ASSERT_EQUAL_STRING("Connecting", page_manager_active_page_key());
  show("FMS");
}

// Leaving diagnostics with a server but no remembered page and no robot request lands on the default
// page; a page a robot request or a swipe puts on screen is never "held".
// BEHAVIOR: CONN-007
static void test_leaving_diagnostics_falls_back_and_only_the_menus_diagnostics_is_held(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);

  // Diagnostics named by the robot (not opened from the menu) is an ordinary page: the next request
  // replaces it, as it replaces any page.
  show("diagnostics");
  fake_nt4_set_active_page("FMS");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());

  // An unknown page key is refused and changes nothing.
  TEST_ASSERT_FALSE(page_manager_show_page("NoSuchPage"));
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  TEST_ASSERT_TRUE(page_manager_show_page("FMS"));
  show("FMS");
}

// Leaving diagnostics returns to the page it was opened over even when the robot asked for another
// page while it was open (the preferred candidate is not lost), and that request, already seen,
// does not pull the page away on the next poll; only a later request does.
// BEHAVIOR: CONN-007
static void test_a_request_made_while_diagnostics_was_open_does_not_override_the_return(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  page_manager_show_diagnostics();
  fake_nt4_set_active_page("Field");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("diagnostics", page_manager_active_page_key());
  page_manager_leave_diagnostics();
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
  }
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());

  // A page set change while it was open is not a reason to act on that old request either.
  page_manager_show_diagnostics();
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_leave_diagnostics();
  for (int i = 0; i < 5; ++i) {
    page_manager_poll();
  }
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());

  show("Field");  // a later request still moves the page
  show("FMS");
}

// A swipe whose publish fails leaves no request outstanding: the next swipe steps from the page on
// screen, and no slide is recorded for a page change that is not coming.
// BEHAVIOR: PAGE-008
static void test_a_failed_swipe_request_is_not_the_navigation_position(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  run_lvgl(kDurationMs + 100);
  swipe_navigation_take_slide();  // spend any hint

  fake_nt4_set_active_page_send_fails(1);
  page_manager_request_page("Field", page_transition::Direction::kLeft);
  fake_nt4_set_active_page_send_fails(0);
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_navigation_key());
  TEST_ASSERT_EQUAL_INT(static_cast<int>(page_transition::Direction::kNone),
                        static_cast<int>(swipe_navigation_take_slide()));
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());

  // The same swipe, sent, is the position.
  page_manager_request_page("Field", page_transition::Direction::kLeft);
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_navigation_key());
  show("FMS");
}

// show_page() says whether the page is really on screen: a known page whose activation the
// manager refuses (a grid bigger than its limit) returns false and leaves the page on screen
// unchanged, and the manager is not wedged -- the next good page still shows.
static void test_show_page_returns_false_for_a_page_whose_activation_is_rejected(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);

  // One row past PAGE_MANAGER_MAX_GRID_ROWS: find_page() finds it, activate() refuses it.
  static WidgetDescriptor over_max_widgets[] = {
      {"/BadGrid/Bool", "Bool", WidgetType::kNT4BooleanBox, 0, 0, 1, 1},
  };
  static WidgetDescriptor good_widgets[] = {
      {"/GoodGrid/Bool", "Bool", WidgetType::kNT4BooleanBox, 0, 0, 1, 1},
  };
  static const PageDescriptor pages[] = {
      {"over_max", 1, PAGE_MANAGER_MAX_GRID_ROWS + 1, over_max_widgets, 1},
      {"good_grid", 1, 1, good_widgets, 1},
  };
  page_manager_register_custom_pages(pages, 2);

  show("FMS");
  TEST_ASSERT_FALSE(page_manager_show_page("over_max"));
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  TEST_ASSERT_TRUE(page_manager_show_page("good_grid"));
  TEST_ASSERT_EQUAL_STRING("good_grid", page_manager_active_page_key());

  page_manager_register_custom_pages(nullptr, 0);
  show("FMS");
}

// A refused show must not pin the page that is up: only a page really on screen is held, so the
// robot's next request still moves the page.
// BEHAVIOR: CONN-007
static void test_a_refused_held_page_holds_nothing(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");

  TEST_ASSERT_FALSE(page_manager_show_held_page("NoSuchPage"));
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  fake_nt4_set_active_page("Field");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_active_page_key());

  // A page that is shown and held does pin the page against the same request.
  TEST_ASSERT_TRUE(page_manager_show_held_page("FMS"));
  fake_nt4_set_active_page("System");
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());
  TEST_ASSERT_TRUE(page_manager_show_page("Field"));  // any page change releases it
  show("Field");
}

// The navigation key is the page a swipe has requested before the poll lands it (or when it cannot
// be resolved yet), else the page on screen, so the gesture router keeps no copy of its own.
// BEHAVIOR: PAGE-008
static void test_the_navigation_key_follows_a_request_then_the_page_on_screen(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_navigation_key());

  page_manager_request_page("Field", page_transition::Direction::kNone);
  TEST_ASSERT_EQUAL_STRING("FMS", page_manager_active_page_key());  // the poll has not run
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_navigation_key());
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_navigation_key());

  // A request that names no page yet stays the navigation key while the page on screen stays put...
  page_manager_request_page("late_page", page_transition::Direction::kNone);
  page_manager_poll();
  TEST_ASSERT_EQUAL_STRING("Field", page_manager_active_page_key());
  TEST_ASSERT_EQUAL_STRING("late_page", page_manager_navigation_key());

  // ...until some other page change (here a disconnect) makes the page on screen the position again.
  show_disconnected();
  TEST_ASSERT_EQUAL_STRING("Connecting", page_manager_navigation_key());

  // A page the robot (not a swipe) put on screen counts as shown in its Swipe tier once the position
  // is asked: a later vertical step into that tier resumes it, not the tier's first page.
  static WidgetDescriptor widgets[] = {
      {"/Nav/Bool", "Bool", WidgetType::kNT4BooleanBox, 0, 0, 1, 1},
  };
  static const PageDescriptor custom[] = {{"nav_first", 1, 1, widgets, 1},
                                          {"nav_second", 1, 1, widgets, 1}};
  page_manager_register_custom_pages(custom, 2);
  show("nav_second");
  (void)page_manager_navigation_key();
  show("FMS");
  TEST_ASSERT_EQUAL_STRING("nav_second",
                           swipe_tiers_step_vertical(page_manager_navigation_key(), 1));
  page_manager_register_custom_pages(nullptr, 0);
  show("FMS");
}

// The splash costs no NT4 subscription slot and releases its LVGL objects: switching it in and out
// over and over leaves the pool where it was.
// BEHAVIOR: CONN-001
static void test_the_connecting_page_takes_no_subscription_and_leaks_nothing(void) {
  page_manager_register_custom_pages(nullptr, 0);
  page_manager_register_camera_pages(nullptr, 0);
  show("FMS");
  show_disconnected();
  const size_t idle = fake_nt4_subscription_count();
  lv_mem_monitor_t before;
  lv_mem_monitor(&before);
  for (int i = 0; i < 20; ++i) {
    show("FMS");
    show_disconnected();
    TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  }
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(
      before.free_size, after.free_size,
      "switching the connecting page in and out changed the LVGL pool's free bytes");
  show("FMS");
}

#if defined(CANARY_TEST_COMPACT_PROFILE)
// Everything after this test types or taps at the shipped panel's coordinates; the compact run
// ends with it.
static bool g_compact_run_over = false;
#undef RUN_TEST
#define RUN_TEST(fn)                                                                          \
  do {                                                                                        \
    if (!g_compact_run_over) {                                                                \
      UnityDefaultTestRun(fn, #fn, __LINE__);                                                 \
      g_compact_run_over =                                                                    \
          std::strcmp(#fn,                                                                    \
                      "test_the_field_page_keeps_the_map_fixed_on_the_panel_and_unscaled_in_" \
                      "every_rotation") == 0;                                                 \
    }                                                                                         \
  } while (0)
#endif

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_every_built_in_page_activates_within_lvgl_memory_budget);
  RUN_TEST(test_max_widget_count_page_activates_within_lvgl_memory_budget);
  RUN_TEST(test_discovered_camera_page_activates_within_lvgl_memory_budget);
  RUN_TEST(test_vanished_camera_page_falls_back_to_next_camera);
  RUN_TEST(test_vanished_camera_page_does_not_disturb_other_pages);
  RUN_TEST(test_a_page_rebuilt_in_place_by_its_owner_keeps_its_own_layout);
  RUN_TEST(test_a_vanished_camera_comes_down_when_the_next_one_takes_its_entry);
  RUN_TEST(test_active_page_changes_are_acted_on_without_rereading_an_unchanged_value);
  RUN_TEST(test_every_page_takes_and_returns_exactly_its_subscriptions);
  RUN_TEST(test_a_disconnect_shows_the_connecting_page_until_the_connection_returns);
  RUN_TEST(test_diagnostics_opens_over_a_page_and_leaving_it_returns_there);
  RUN_TEST(test_diagnostics_stays_through_a_connection_change_and_leaving_follows_the_state);
  RUN_TEST(test_leaving_diagnostics_falls_back_and_only_the_menus_diagnostics_is_held);
  RUN_TEST(test_a_request_made_while_diagnostics_was_open_does_not_override_the_return);
  RUN_TEST(test_a_failed_swipe_request_is_not_the_navigation_position);
  RUN_TEST(test_show_page_returns_false_for_a_page_whose_activation_is_rejected);
  RUN_TEST(test_a_refused_held_page_holds_nothing);
  RUN_TEST(test_the_navigation_key_follows_a_request_then_the_page_on_screen);
  RUN_TEST(test_the_connecting_page_takes_no_subscription_and_leaks_nothing);
  RUN_TEST(test_rejected_widget_subscription_is_never_released);
  RUN_TEST(test_unresolved_request_switches_as_soon_as_page_is_registered);
  RUN_TEST(test_ctre_swerve_restacks_when_the_display_rotates);
  RUN_TEST(test_firmware_requested_page_switches_on_the_next_poll);
  RUN_TEST(test_page_indicator_reports_the_page_and_its_position);
  RUN_TEST(test_page_indicator_expires_and_disconnect_clears_it);
  RUN_TEST(test_page_indicator_shows_tier_bars_once_another_tier_exists);
  RUN_TEST(test_page_indicator_stays_off_camera_pages);
  RUN_TEST(test_calibration_page_is_reachable_by_name_without_an_indicator);
  RUN_TEST(test_page_changes_are_counted_so_they_can_wake_the_screen);
  RUN_TEST(test_only_a_camera_view_keeps_the_display_awake);
  RUN_TEST(test_page_content_is_nudged_along_the_orbit_on_schedule);
  RUN_TEST(test_a_new_page_starts_at_the_current_shift_not_at_rest);
  RUN_TEST(test_no_page_comes_closer_to_the_bezel_than_its_calibrated_clearance);
  RUN_TEST(test_radio_and_system_cards_tile_the_content_area_in_both_orientations);
  RUN_TEST(test_radio_and_system_values_are_right_aligned_and_ordinary_ones_are_not_truncated);
  RUN_TEST(test_the_worst_case_fault_list_fits_its_card_in_both_orientations);
  RUN_TEST(test_every_system_value_is_shown_in_full_in_both_orientations);
  RUN_TEST(test_the_diagnostics_page_shows_its_longest_values_in_full_in_both_orientations);
  RUN_TEST(test_swiping_never_drags_any_page_at_any_shift_position);
  RUN_TEST(test_a_left_swipe_slides_the_new_page_in_from_the_right);
  RUN_TEST(test_a_right_swipe_slides_the_new_page_in_from_the_left);
  RUN_TEST(test_left_and_right_swipes_are_mirror_images_on_the_real_page_manager);
  RUN_TEST(test_vertical_swipes_slide_in_from_below_and_above);
  RUN_TEST(test_a_page_change_that_is_not_a_swipe_is_instant);
  RUN_TEST(test_a_swipe_hint_is_spent_by_the_page_change_it_caused);
  RUN_TEST(test_a_stale_swipe_hint_is_ignored);
  RUN_TEST(test_a_camera_page_does_not_animate);
  RUN_TEST(test_the_field_page_slides_in_like_every_other_page);
  RUN_TEST(test_only_a_page_drawn_outside_lvgl_cannot_slide);
  RUN_TEST(test_swiping_again_mid_slide_restarts_cleanly_and_leaves_nothing_running);
  RUN_TEST(test_every_built_in_page_comes_to_rest_after_a_swipe_in_every_direction);
  RUN_TEST(test_the_field_map_is_drawn_at_its_native_size_so_nothing_is_scaled);
  RUN_TEST(test_the_field_map_asset_fits_inside_the_page_and_keeps_its_aspect);
  RUN_TEST(test_the_field_page_keeps_the_map_fixed_on_the_panel_and_unscaled_in_every_rotation);
  RUN_TEST(test_a_command_button_acts_on_the_first_tap_at_once);
  RUN_TEST(test_a_command_button_shows_pressed_while_the_command_runs_and_cancels_on_tap);
  RUN_TEST(test_a_command_that_ends_at_once_keeps_the_pressed_color_for_the_hold);
  RUN_TEST(test_a_tap_before_the_clock_is_synced_or_while_disconnected_does_nothing);
  RUN_TEST(test_the_last_touch_is_on_a_long_press_owner_only_when_it_landed_on_a_command_button);
  RUN_TEST(test_a_camera_page_rotates_and_swipes_like_any_other_page);
  RUN_TEST(test_a_selectable_takes_one_prefix_subscription_and_one_publisher_and_returns_them);
  RUN_TEST(test_a_selectable_never_releases_a_subscription_it_was_refused);
  RUN_TEST(test_the_factory_names_what_each_widget_kind_reads);
  RUN_TEST(
      test_the_page_takes_and_returns_the_subscriptions_of_a_field_a_swerve_and_a_command_button);
  RUN_TEST(test_a_refused_field_subscription_is_traced_and_never_released);
  RUN_TEST(test_a_selectable_whose_base_path_is_too_long_takes_nothing);
  RUN_TEST(test_selectables_on_a_page_are_balanced_by_the_page_manager);
  RUN_TEST(test_the_card_shows_the_robots_options_value_and_default);
  RUN_TEST(test_a_row_tap_publishes_the_exact_string_and_waits_for_the_robot);
  RUN_TEST(test_row_taps_are_ignored_during_the_settle_guard_and_while_flashing);
  RUN_TEST(test_the_picker_closes_by_itself_after_30_seconds_without_touch);
  RUN_TEST(test_the_picker_closes_when_the_robot_disconnects_or_the_options_empty);
  RUN_TEST(test_options_changing_while_the_picker_is_open_are_followed);
  RUN_TEST(test_taps_do_nothing_until_connected_synced_and_a_publisher_exists);
  RUN_TEST(test_a_selectable_without_a_publisher_keeps_its_card_but_never_opens);
  RUN_TEST(test_a_full_list_of_16_options_works);
  RUN_TEST(test_destroying_a_selectable_with_its_picker_open_is_clean);
  RUN_TEST(test_clicking_the_card_opens_the_picker_through_the_view);
  RUN_TEST(test_the_last_touch_is_on_a_long_press_owner_when_it_landed_on_a_selectable_card);
  RUN_TEST(test_a_real_tap_opens_the_picker_and_a_row_tap_publishes_the_exact_string);
  RUN_TEST(test_a_drag_in_the_open_picker_scrolls_and_never_selects);
  RUN_TEST(test_the_close_button_closes_without_changing_anything);
  RUN_TEST(test_the_picker_closes_after_30_seconds_without_touch_and_a_touch_restarts_the_timer);
  RUN_TEST(test_a_disconnect_or_a_page_change_with_the_picker_open_leaves_nothing_behind);
  RUN_TEST(test_navigation_is_suppressed_while_the_picker_is_open_and_for_450_ms_after);
  RUN_TEST(test_a_page_change_that_destroys_the_picker_still_owes_the_navigation_holdoff);
  RUN_TEST(
      test_a_double_tap_on_a_selectable_card_opens_the_picker_and_the_second_tap_selects_nothing);
  RUN_TEST(test_a_swipe_that_starts_on_a_selectable_card_never_opens_the_picker);
  RUN_TEST(test_a_swipe_that_starts_on_a_command_button_does_not_run_the_command);
  RUN_TEST(test_a_touch_that_only_woke_a_dark_screen_does_not_open_the_picker_or_run_a_command);
  RUN_TEST(test_an_options_change_while_the_picker_is_open_rebuilds_its_rows);
  RUN_TEST(test_a_display_rotation_with_the_picker_open_relays_it_out_in_place);
  RUN_TEST(test_two_selectables_of_sixteen_options_with_the_picker_open_fit_the_lvgl_pool);
  RUN_TEST(
      test_four_selectables_on_one_page_each_get_a_slot_decode_their_options_and_release_everything);
  RUN_TEST(
      test_a_fourth_selectable_over_the_subscription_budget_shows_dashes_and_releases_nothing_it_never_held);
  RUN_TEST(test_four_selectables_of_sixteen_options_with_a_picker_open_fit_the_lvgl_pool);
  RUN_TEST(test_the_picker_overlay_is_not_part_of_the_page_container_and_gets_no_burn_in_shift);
  RUN_TEST(test_a_button_group_takes_one_prefix_subscription_and_one_publisher_and_returns_them);
  RUN_TEST(test_a_button_group_never_releases_a_subscription_it_was_refused);
  RUN_TEST(test_button_groups_on_a_page_are_balanced_by_the_page_manager);
  RUN_TEST(
      test_four_button_groups_and_a_group_selectable_mix_each_get_a_slot_and_release_everything);
  RUN_TEST(test_the_group_shows_the_robots_options_value_and_default_as_buttons);
  RUN_TEST(test_more_than_four_options_show_too_many_options_and_nothing_is_tappable);
  RUN_TEST(test_a_tap_on_a_button_publishes_the_exact_string_and_waits_for_the_robot);
  RUN_TEST(test_a_tap_on_the_already_selected_button_publishes_it_again_and_stays_confirmed);
  RUN_TEST(test_the_tapped_button_flashes_for_120_ms_and_then_shows_its_state);
  RUN_TEST(test_a_double_tap_on_a_button_group_is_two_selections_and_not_a_navigation);
  RUN_TEST(test_a_swipe_that_starts_on_a_group_button_never_selects_it);
  RUN_TEST(test_a_touch_that_only_woke_a_dark_screen_does_not_select_a_group_button);
  RUN_TEST(test_a_button_tap_publishes_nothing_until_connected_synced_and_a_publisher_exists);
  RUN_TEST(test_a_selectable_cannot_select_directly_and_a_group_cannot_open_a_picker);
  RUN_TEST(test_a_page_of_button_groups_re_flows_when_the_display_rotates);
  RUN_TEST(test_four_button_groups_of_four_long_options_fit_the_lvgl_pool_and_return_it);
  RUN_TEST(test_a_diagnostics_shaped_page_at_the_row_maximum_builds_repeatedly_without_leaking);
  RUN_TEST(test_pre_match_swaps_its_status_card_for_the_selectable_once_one_is_found);
  RUN_TEST(test_leaving_pre_match_before_a_selectable_is_found_releases_the_search);
  RUN_TEST(test_tapping_alert_count_opens_the_alerts_page);
  RUN_TEST(test_the_last_touch_is_on_a_long_press_owner_when_it_landed_on_the_alert_count_card);
  RUN_TEST(test_a_toggle_switch_is_dimmed_until_a_value_is_known);
  RUN_TEST(test_a_toggle_switch_tap_writes_the_opposite_and_a_stale_cache_never_reverts_it);
  RUN_TEST(test_a_toggle_tap_does_nothing_until_connected_synced_and_a_publisher_exists);
  RUN_TEST(test_a_toggle_tap_does_nothing_while_the_board_is_contact_locked);
  RUN_TEST(
      test_a_swipe_or_a_dark_wake_touch_never_flips_a_toggle_and_a_double_tap_is_not_navigation);
  RUN_TEST(test_a_number_slider_shows_the_robots_value_with_its_unit);
  RUN_TEST(test_a_slider_drag_publishes_snapped_values_and_the_release_the_final_one);
  RUN_TEST(test_a_slider_never_publishes_while_the_board_is_contact_locked);
  RUN_TEST(test_a_slider_drag_stops_and_snaps_back_when_the_board_locks_mid_drag);
  RUN_TEST(test_a_slider_dragged_with_the_pointer_publishes_its_final_value);
  RUN_TEST(test_a_press_that_does_not_move_a_slider_publishes_nothing);
  RUN_TEST(
      test_a_slider_ignores_touches_until_connected_synced_and_a_publisher_exists_and_snaps_back);
  RUN_TEST(test_a_slider_with_no_publisher_never_writes_and_keeps_its_reading);
  RUN_TEST(test_a_touch_that_only_woke_a_dark_screen_never_moves_a_slider);
  RUN_TEST(test_the_finger_wins_over_a_robot_value_mid_drag_and_the_drag_survives_a_stale_cache);
  RUN_TEST(test_a_drag_on_a_slider_holds_navigation_off_while_down_and_for_the_holdoff_after);
  RUN_TEST(test_a_page_change_with_the_finger_on_a_slider_still_balances_the_navigation_gate);
  RUN_TEST(test_a_toggle_and_a_slider_take_one_subscription_and_one_publisher_each_and_return_them);
  return UNITY_END();
}
