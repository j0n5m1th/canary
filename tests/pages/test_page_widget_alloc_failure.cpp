// A widget whose allocation fails must be left out, not crash the page: the page manager links the
// REAL page_manager.cpp and every widget class against a real LVGL context, and a replacement
// global operator new makes the Nth allocation made during one page activation fail the way the
// firmware's does (the Pico SDK's operator new is a bare malloc, so it returns null).

#include <cstdio>
#include <cstdlib>
#include <new>

#include "lvgl.h"

#include "board/board_info.h"
#include "diagnostics/diagnostics.h"
#include "nt4/networktables_ws.h"
#include "pages/page_manager.h"
#include "pages/page_registry.h"
#include "widgets/lv_pool_allocated.h"
#include "widgets/nothrow_new.h"
#include "wpilib/control_word.h"

#include "fake_networktables_ws.h"

extern "C" {
#include "unity.h"
}

namespace {

// 0 = off. Otherwise the allocation that brings it to zero fails.
int g_fail_countdown = 0;
bool g_fail_hit = false;

bool injected_failure() {
  if (g_fail_countdown > 0 && --g_fail_countdown == 0) {
    g_fail_hit = true;
    return true;
  }
  return false;
}

}  // namespace

// Test-only allocator seam. The plain form returns null on an injected failure, as the firmware's
// does (it never throws). A null return from a replaced operator new is non-conforming: an optimizing compiler
// may drop the null check after a plain `new` (GCC would need -fcheck-new). That is safe here because the host
// tests are built unoptimized (Debug presets) and the code under test reaches the allocator through the checked
// helpers; if these tests are ever built with optimization, give the callers `new (std::nothrow)` or add
// -fcheck-new.
#if defined(__clang__)
// Clang's UBSan flags a null return from operator new (declared non-null); this seam returns null on purpose.
__attribute__((no_sanitize("returns-nonnull-attribute")))
#endif
void *operator new(std::size_t size) {
  if (injected_failure()) {
    return nullptr;
  }
  void *memory = std::malloc(size);
  if (memory == nullptr) {
    std::abort();
  }
  return memory;
}

void operator delete(void *memory) noexcept {
  std::free(memory);
}

void operator delete(void *memory, std::size_t) noexcept {
  std::free(memory);
}

namespace {

constexpr int32_t kScreenWidth = canary_board_info().default_width;
constexpr int32_t kScreenHeight = canary_board_info().default_height;

uint16_t g_framebuffer[kScreenWidth * kScreenHeight];

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

size_t pool_used() {
  lv_mem_monitor_t monitor;
  lv_mem_monitor(&monitor);
  return monitor.total_size - monitor.free_size;
}

// The page's container is the screen's last child; its children are the widget roots.
uint32_t built_widget_objects() {
  lv_obj_t *screen = lv_screen_active();
  lv_obj_t *container = lv_obj_get_child(screen, -1);
  return container != nullptr ? lv_obj_get_child_count(container) : 0;
}

void show_connecting() {
  fake_nt4_set_status("Idle");
  page_manager_poll();
}

}  // namespace

void setUp() {}
void tearDown() {}

// Every kind the page manager builds with a plain `new`, in the middle slot of a three-widget page.
// A kind that is nothing but the first allocation of its create function is the only one a test
// can reach through operator new; the pool-allocated kinds are covered below.
static const WidgetDescriptor kBefore = {"/T/Before", "Before", WidgetType::kNT4BooleanBox, 0, 0,
                                         1,           1};
static const WidgetDescriptor kAfter = {"/T/After", "After", WidgetType::kNT4BooleanBox, 2, 0,
                                        1,          1};

static WidgetDescriptor with_provider(WidgetType type) {
  WidgetDescriptor wd = {"/T/Mid", "Mid", type, 1, 0, 1, 1, diagnostics_provide_usb_ip};
  wd.control_word_field = control_word_is_enabled;
  return wd;
}

// BEHAVIOR: PAGE-001
static void test_a_widget_that_fails_to_allocate_is_left_out_and_the_page_still_works(void) {
  const WidgetType kinds[] = {
      WidgetType::kNT4BooleanBox,
      WidgetType::kLocalKeyValue,
      WidgetType::kNT4Pose2d,
      WidgetType::kNT4ChassisVelocities,
      WidgetType::kNT4SwerveChassis,
      WidgetType::kNT4DoubleKeyValue,
      WidgetType::kNT4ControlWordBoolBox,
      WidgetType::kNT4NumericKeyValue,
      WidgetType::kNT4StringKeyValue,
      WidgetType::kNT4VoltageView,
      WidgetType::kNT4BandwidthView,
      WidgetType::kNT4NumberBar,
      WidgetType::kNT4RadialGauge,
      WidgetType::kNT4MatchTime,
      WidgetType::kNT4ColorView,
      WidgetType::kNT4Field,
      WidgetType::kNT4CommandButton,
      WidgetType::kNT4ToggleSwitch,
      WidgetType::kNT4NumberSlider,
      WidgetType::kAlertsList,
      WidgetType::kSafeAreaCalibration,
      WidgetType::kCameraStream,
      WidgetType::kLocalCanStatus,
      WidgetType::kLocalChannelStatus,
      WidgetType::kAlertCount,
  };

  lv_init();
  lv_display_t *display = lv_display_create(kScreenWidth, kScreenHeight);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer, nullptr, sizeof(g_framebuffer),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  fake_nt4_set_status("Idle");
  page_manager_init(lv_screen_active(), kBuiltinPages, kBuiltinPageCount);

  for (WidgetType kind : kinds) {
    static WidgetDescriptor widgets[3];
    static PageDescriptor page;
    widgets[0] = kBefore;
    widgets[1] = with_provider(kind);
    widgets[2] = kAfter;
    page = {"test_alloc_failure", 3, 1, widgets, 3};
    page_manager_register_custom_pages(&page, 1);

    // The same round trip three times: LVGL's pool settles over the first two (caches, free-list
    // order), after which a visit must end where the last one did, so nothing leaks per visit.
    size_t pool_after_settling = 0;
    for (int round = 0; round < 3; ++round) {
      fake_nt4_set_status("Connected");
      fake_nt4_set_active_page("test_alloc_failure");

      // The second allocation of the activation is the middle widget's.
      g_fail_hit = false;
      g_fail_countdown = 2;
      page_manager_poll();
      g_fail_countdown = 0;

      TEST_ASSERT_TRUE_MESSAGE(g_fail_hit, "the injected failure was never reached");
      TEST_ASSERT_EQUAL_STRING("test_alloc_failure", page_manager_active_page_key());
      TEST_ASSERT_EQUAL_UINT32_MESSAGE(
          2, built_widget_objects(), "the first and last widget stand, the failed one is left out");

      // The widgets that exist still poll, and leaving the page frees exactly what exists.
      page_manager_poll();
      page_manager_poll();
      show_connecting();
      TEST_ASSERT_EQUAL_STRING(PAGE_MANAGER_CONNECTING_PAGE_KEY, page_manager_active_page_key());
      TEST_ASSERT_EQUAL_UINT32(1, lv_obj_get_child_count(lv_screen_active()));
      if (round < 2) {
        pool_after_settling = pool_used();
      } else {
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(static_cast<uint32_t>(pool_after_settling),
                                         static_cast<uint32_t>(pool_used()),
                                         "a page visit with a failed widget leaked pool memory");
      }
    }
    page_manager_register_custom_pages(nullptr, 0);
  }
}

// The pool-allocated kinds hand back null from their kNoThrow operator new instead of halting in
// LV_ASSERT_MALLOC, which is what lets the page manager skip them.
// BEHAVIOR: PAGE-001
static void test_the_pool_allocator_returns_null_when_the_pool_is_full(void) {
  struct Probe : LVPoolAllocated {
    char bytes[64];
  };
  void *held[2048];
  size_t count = 0;
  for (; count < sizeof(held) / sizeof(held[0]); ++count) {
    held[count] = lv_malloc(32);
    if (held[count] == nullptr) {
      break;
    }
  }
  Probe *probe = new (kNoThrow) Probe;
  const bool refused = probe == nullptr;
  delete probe;
  while (count > 0) {
    lv_free(held[--count]);
  }
  TEST_ASSERT_TRUE_MESSAGE(refused, "a full pool must give a null, not a block");
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_widget_that_fails_to_allocate_is_left_out_and_the_page_still_works);
  RUN_TEST(test_the_pool_allocator_returns_null_when_the_pool_is_full);
  return UNITY_END();
}
