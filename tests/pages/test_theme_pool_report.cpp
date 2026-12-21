// Pool memory measurement baseline for phase A refactor: reports LVGL pool usage
// for every built-in page to establish baseline before centralizing theme styles.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

#include "lvgl.h"

#include "board/board_info.h"
#include "camera/camera_layout.h"
#include "diagnostics/diagnostics.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_subscriptions.h"
#include "pages/page_manager.h"
#include "nt4_widgets/nt4_selectable.h"
#include "widgets/page_modal.h"
#include "widgets/lv_click_guard.h"
#include "widgets/selectable_state.h"
#include "pages/page_presentation.h"
#include "img/field26_img.h"
#include "pages/page_registry.h"
#include "pages/page_transition.h"
#include "drivers/common/display_pixel_shift.h"
#include "nt4/nt4_clock_sync.h"
#include "pico/time.h"
#include "widgets/command_button_state.h"
#include "widgets/lv_page_indicator_format.h"
#include "widgets/lv_theme_canary.h"
#include "widgets/lv_button_group.h"

#include "fake_networktables_ws.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kScreenWidth = canary_board_info().default_width;
constexpr int32_t kScreenHeight = canary_board_info().default_height;

std::vector<uint16_t> g_framebuffer;

void flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *pixel_data) {
  (void)area;
  (void)pixel_data;
  lv_display_flush_ready(display);
}

uint32_t g_tick_skew_ms = 0;

uint32_t tick_cb() {
  using namespace std::chrono;
  static const auto start = std::chrono::steady_clock::now();
  return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                   std::chrono::steady_clock::now() - start)
                                   .count()) +
         g_tick_skew_ms;
}

}  // namespace

void setUp() {}
void tearDown() {}

// Report pool memory usage for every built-in page and a custom page with
// each widget type. ALWAYS passes; output is used to establish a baseline
// for the refactor.
static void test_theme_pool_report_all_pages(void) {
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

  fake_nt4_set_status("Idle");
  page_manager_init(screen, kBuiltinPages, kBuiltinPageCount);

  // Report diagnostics (boot state)
  {
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    size_t used = mon.total_size - mon.free_size;
    std::printf("POOL diagnostics used=%zu max_used=%u\n", used, mon.used_pct);
  }

  // Cycle through every built-in page
  fake_nt4_set_status("Connected");
  for (size_t i = 0; i < kBuiltinPageCount; ++i) {
    const PageDescriptor &page = kBuiltinPages[i];
    if (std::strcmp(page.key, "diagnostics") == 0) {
      continue;  // already reported
    }
    fake_nt4_set_active_page(page.key);
    page_manager_poll();

    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    size_t used = mon.total_size - mon.free_size;
    std::printf("POOL %s used=%zu max_used=%u\n", page.key, used, mon.used_pct);
  }

  // Return to diagnostics
  fake_nt4_set_status("Idle");
  page_manager_poll();

  // Cleanup
  lv_display_delete(display);
  TEST_ASSERT_TRUE(true);  // always pass
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_theme_pool_report_all_pages);
  const int result = UNITY_END();
  return result;
}
