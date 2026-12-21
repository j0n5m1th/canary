// LVHoldRing (the ring that fills under a finger resting toward a long press) against a REAL LVGL
// display: where it sits (centered on the finger, kept inside the screen edge), that it fills from
// empty to full, that it never takes a touch, and that it gives everything back when deleted.
//
// BEHAVIOR: TOUCH-004 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "widgets/lv_hold_ring.h"

#include <cstdint>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

namespace {

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;
uint32_t tick_cb() {
  return 0;
}
void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

}  // namespace

static void test_the_ring_is_centered_on_the_finger_when_there_is_room(void) {
  const LVHoldRingPlace place = lv_hold_ring_place(200, 140, 456, 280);
  TEST_ASSERT_EQUAL_INT(200 - LVHoldRing::kSizePx / 2, place.x);
  TEST_ASSERT_EQUAL_INT(140 - LVHoldRing::kSizePx / 2, place.y);
}

static void test_the_ring_is_kept_inside_the_screen_at_every_edge(void) {
  const int32_t m = LVHoldRing::kEdgeMarginPx;
  const int32_t s = LVHoldRing::kSizePx;
  LVHoldRingPlace p = lv_hold_ring_place(0, 0, 456, 280);
  TEST_ASSERT_EQUAL_INT(m, p.x);
  TEST_ASSERT_EQUAL_INT(m, p.y);
  p = lv_hold_ring_place(455, 279, 456, 280);
  TEST_ASSERT_EQUAL_INT(456 - s - m, p.x);
  TEST_ASSERT_EQUAL_INT(280 - s - m, p.y);
  p = lv_hold_ring_place(5, 270, 280, 456);  // portrait, near the left edge
  TEST_ASSERT_EQUAL_INT(m, p.x);
  TEST_ASSERT_EQUAL_INT(270 - s / 2, p.y);
}

static void test_the_ring_fills_from_empty_to_full_and_clamps(void) {
  LVHoldRing *ring = new LVHoldRing(228, 140);
  TEST_ASSERT_NOT_NULL(ring->object());
  TEST_ASSERT_EQUAL_UINT32(0, ring->percent());
  TEST_ASSERT_EQUAL_INT(0, lv_arc_get_value(ring->object()));
  ring->set_percent(50);
  TEST_ASSERT_EQUAL_INT(50, lv_arc_get_value(ring->object()));
  ring->set_percent(100);
  TEST_ASSERT_EQUAL_INT(100, lv_arc_get_value(ring->object()));
  ring->set_percent(4000);  // never past full
  TEST_ASSERT_EQUAL_UINT32(100, ring->percent());
  TEST_ASSERT_EQUAL_INT(100, lv_arc_get_value(ring->object()));
  delete ring;
}

static void test_the_ring_never_takes_a_touch_and_has_its_size(void) {
  LVHoldRing *ring = new LVHoldRing(228, 140);
  TEST_ASSERT_FALSE_MESSAGE(lv_obj_has_flag(ring->object(), LV_OBJ_FLAG_CLICKABLE),
                            "the finger under the ring must reach the page");
  lv_area_t area;
  lv_obj_update_layout(ring->object());  // the top layer is not part of the screen's layout pass
  lv_obj_get_coords(ring->object(), &area);
  TEST_ASSERT_EQUAL_INT(LVHoldRing::kSizePx, area.x2 - area.x1 + 1);
  TEST_ASSERT_EQUAL_INT(LVHoldRing::kSizePx, area.y2 - area.y1 + 1);
  delete ring;
}

static void test_the_ring_gives_back_everything_it_took(void) {
  lv_mem_monitor_t before;
  lv_mem_monitor(&before);
  for (int i = 0; i < 20; ++i) {
    LVHoldRing *ring = new LVHoldRing(100 + i, 100);
    ring->set_percent(static_cast<uint32_t>(i * 5));
    delete ring;
  }
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_EQUAL_size_t(before.free_size, after.free_size);
  TEST_ASSERT_EQUAL_UINT32(0, lv_obj_get_child_count(lv_layer_top()));
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(456, 280);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  g_framebuffer.assign(static_cast<size_t>(456) * 280, 0);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(g_display, flush_cb);

  UNITY_BEGIN();
  RUN_TEST(test_the_ring_is_centered_on_the_finger_when_there_is_room);
  RUN_TEST(test_the_ring_is_kept_inside_the_screen_at_every_edge);
  RUN_TEST(test_the_ring_fills_from_empty_to_full_and_clamps);
  RUN_TEST(test_the_ring_never_takes_a_touch_and_has_its_size);
  RUN_TEST(test_the_ring_gives_back_everything_it_took);
  return UNITY_END();
}
