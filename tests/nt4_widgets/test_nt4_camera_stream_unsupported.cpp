// A board whose BoardInfo says supports_blit == false (the compact profile) gets a camera widget
// that says so and does nothing else: no frame buffers, no stream opened, a clean teardown.
//
// BEHAVIOR: CAM-DISP-010

#include <cstring>

#include "board/board_info.h"
#include "fake_camera_stream.h"
#include "lvgl.h"
#include "nt4_widgets/nt4_camera_stream.h"
#include "pico/time.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kWidth = canary_board_info().default_width;
constexpr int32_t kHeight = canary_board_info().default_height;
uint16_t g_framebuffer[kWidth * kHeight];

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

size_t pool_free() {
  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  return mon.free_size;
}

const char *caption(NT4CameraStream &stream) {
  return lv_label_get_text(lv_obj_get_child(stream.object(), 0));
}

// The sentence is wider than a 320 px page, so it wraps to more lines instead of being cut
// with dots (LVGL's dots mode rewrites the label text, so the whole sentence reads back).
void assert_says_not_supported(NT4CameraStream &stream) {
  TEST_ASSERT_EQUAL_STRING("Camera view not supported on this display", caption(stream));
}

}  // namespace

void setUp(void) {
  fake_camera_stream_reset();
}
void tearDown(void) {}

static void test_the_profile_has_no_blit(void) {
  TEST_ASSERT_FALSE(canary_board_info().supports_blit);
}

static void test_the_widget_says_the_view_is_not_supported_and_takes_no_buffers(void) {
  const size_t before = pool_free();
  {
    NT4CameraStream stream(lv_screen_active(), "Cam", "");
    assert_says_not_supported(stream);
    TEST_ASSERT_GREATER_OR_EQUAL_size_t_MESSAGE(before - 8 * 1024, pool_free(),
                                                "the widget allocated frame buffers");

    lv_obj_set_size(stream.object(), kWidth, kHeight);
    lv_obj_update_layout(stream.object());
    lv_obj_t *label = lv_obj_get_child(stream.object(), 0);
    TEST_ASSERT_GREATER_THAN_INT_MESSAGE(lv_font_get_line_height(&lv_font_montserrat_24),
                                         lv_obj_get_height(label), "the caption is a single line");
    TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(kHeight, lv_obj_get_height(label),
                                          "the caption overflows");
    for (int i = 0; i < 5; ++i) {
      fake_advance_time_ms(1200);
      stream.poll();
    }
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_camera_stream_open_count(), "a stream was opened");
    assert_says_not_supported(stream);
  }
  TEST_ASSERT_GREATER_OR_EQUAL_size_t_MESSAGE(before - 256, pool_free(), "teardown leaked");
}

int main(void) {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return 0; });
  lv_display_t *display = lv_display_create(kWidth, kHeight);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer, nullptr, sizeof(g_framebuffer),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  // One widget first, so the theme's lazily built styles are not counted as a leak.
  {
    NT4CameraStream warm_up(lv_screen_active(), "Cam", "");
  }

  UNITY_BEGIN();
  RUN_TEST(test_the_profile_has_no_blit);
  RUN_TEST(test_the_widget_says_the_view_is_not_supported_and_takes_no_buffers);
  return UNITY_END();
}
