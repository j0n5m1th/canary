// BEHAVIOR: FIELD-001 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

// LVField against a REAL LVGL display:
// a pose update must redraw only the robot's old and new footprints, not the
// whole field image, and the result must still be pixel-identical to a full
// redraw of the same pose -- anything the partial redraw missed (a sliver of
// the old outline left behind) shows up as a mismatch.
//
// The flush callback copies every flushed area into a persistent screen
// image, so after a partial redraw it holds exactly what a real panel would
// show. "Flushed pixels" (what gets pushed to the panel) is the cost being
// reduced.

#include "widgets/lv_field.h"
#include "widgets/lv_field_format.h"
#include "img/field26_img.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kWidth = 456;
constexpr int32_t kHeight = 280;
constexpr uint32_t kScreenPixels = static_cast<uint32_t>(kWidth) * kHeight;

std::vector<uint16_t> g_draw_buf;
std::vector<uint16_t> g_screen;  // what the "panel" currently shows
lv_display_t *g_display = nullptr;
uint32_t g_flushed_pixels = 0;

void flush_cb(lv_display_t *display, const lv_area_t *area, uint8_t *px_map) {
  const int32_t w = lv_area_get_width(area);
  const uint32_t stride =
      lv_draw_buf_width_to_stride(static_cast<uint32_t>(w), LV_COLOR_FORMAT_RGB565);
  for (int32_t y = area->y1; y <= area->y2; ++y) {
    const uint8_t *src = px_map + static_cast<size_t>(y - area->y1) * stride;
    std::memcpy(&g_screen[static_cast<size_t>(y) * kWidth + area->x1], src,
                static_cast<size_t>(w) * sizeof(uint16_t));
  }
  g_flushed_pixels += static_cast<uint32_t>(w * lv_area_get_height(area));
  lv_display_flush_ready(display);
}

uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}

// Renders whatever is pending; returns how many pixels were pushed.
uint32_t render() {
  g_flushed_pixels = 0;
  g_tick_ms += 100;
  lv_refr_now(g_display);
  return g_flushed_pixels;
}

// The screen as a from-scratch full redraw would show it right now.
std::vector<uint16_t> full_redraw() {
  lv_obj_invalidate(lv_screen_active());
  render();
  return g_screen;
}

// The partial redraw already on screen must match a full redraw exactly.
void assert_matches_full_redraw(const char *what) {
  const std::vector<uint16_t> partial = g_screen;
  const std::vector<uint16_t> full = full_redraw();
  size_t mismatches = 0;
  int32_t x1 = kWidth, y1 = kHeight, x2 = -1, y2 = -1;
  for (size_t i = 0; i < partial.size(); ++i) {
    if (partial[i] != full[i]) {
      ++mismatches;
      const int32_t x = static_cast<int32_t>(i % kWidth), y = static_cast<int32_t>(i / kWidth);
      x1 = x < x1 ? x : x1;
      y1 = y < y1 ? y : y1;
      x2 = x > x2 ? x : x2;
      y2 = y > y2 ? y : y2;
    }
  }
  if (mismatches)
    printf("  %s: %zu mismatched px in (%d,%d)-(%d,%d)\n", what, mismatches, x1, y1, x2, y2);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, mismatches, what);
}

// A full-page field, as page_manager.cpp builds it.
//
// with_image = false hides the background field image for the pixel-exact
// comparisons. LVGL's scaled-image rendering is not clip-invariant:
// redrawing any sub-area of the stretched image, with no pose change at all,
// differs from a full redraw in a few percent of its pixels, mostly by one
// RGB565 LSB along sharp edges in the field art. That's resampling noise
// (it doesn't accumulate, and the board's own chunked partial rendering
// already produces it), but it would drown out what these tests look for:
// leftover robot pixels. Against a plain background, any mismatch is one.
LVField *make_field(bool with_image = false) {
  auto *field = new LVField(lv_screen_active());
  lv_obj_set_size(field->object(), LV_PCT(100), LV_PCT(100));
  if (!with_image) {
    lv_obj_add_flag(lv_obj_get_child(field->object(), 0), LV_OBJ_FLAG_HIDDEN);
  }
  return field;
}

}  // namespace

void setUp(void) {
  lv_obj_clean(lv_screen_active());
  render();
}

void tearDown(void) {}

static void test_pose_change_flushes_only_the_robot(void) {
  LVField *field = make_field(/*with_image=*/true);
  field->set_pose(5.5, 2.4, 0.6);
  render();

  field->set_pose(5.7, 2.5, 0.7);
  const uint32_t flushed = render();
  // The robot box is ~30 px across here; old + new footprints are a few
  // thousand pixels at most, versus the whole 127,680-pixel screen before.
  TEST_ASSERT_TRUE_MESSAGE(flushed > 0, "pose change never reached the screen");
  TEST_ASSERT_TRUE_MESSAGE(flushed < kScreenPixels / 20,
                           "pose change flushed far more than the robot");
  delete field;
}

static void test_strip_rendering_matches_full_buffer_render(void) {
  LVField *field = make_field();
  field->set_pose(5.5, 2.4, 0.6);
  render();
  const std::vector<uint16_t> full_buffer_screen = g_screen;

  constexpr uint32_t strip_rows = 16;
  const uint32_t strip_buffer_bytes = static_cast<uint32_t>(kWidth) * strip_rows * sizeof(uint16_t);
  lv_display_set_buffers(g_display, g_draw_buf.data(), nullptr, strip_buffer_bytes,
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_obj_invalidate(lv_screen_active());
  render();
  TEST_ASSERT_EQUAL_MEMORY_MESSAGE(full_buffer_screen.data(), g_screen.data(),
                                   g_screen.size() * sizeof(uint16_t),
                                   "strip-clipped drawing changed field pixels");

  lv_display_set_buffers(g_display, g_draw_buf.data(), nullptr,
                         static_cast<uint32_t>(g_draw_buf.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  delete field;
}

static void test_moves_and_rotations_leave_no_trail(void) {
  LVField *field = make_field();
  field->set_pose(5.5, 2.4, 0.6);
  render();

  struct Pose {
    double x, y, rot;
  };
  const Pose poses[] = {
      {5.52, 2.41, 0.61},  // tiny nudge (sub-pixel-ish)
      {5.52, 2.41, 1.35},  // pure rotation, box grows/shrinks
      {12.0, 6.5, -2.0},   // jump across the field: old and new far apart
      {0.2, 0.2, 3.1},     // into the corner, partly over the image margin
      {16.3, 7.9, 0.0},    // opposite corner
      {8.27, 4.1, 0.785},  // center, 45 degrees (widest box)
  };
  for (const Pose &pose : poses) {
    field->set_pose(pose.x, pose.y, pose.rot);
    TEST_ASSERT_TRUE(render() < kScreenPixels / 10);
    assert_matches_full_redraw("partial redraw left stale pixels");
  }
  delete field;
}

// Two updates before one render (NT4Field only redraws every 33 ms, but
// set_pose() itself carries no such promise).
static void test_two_updates_before_one_render(void) {
  LVField *field = make_field();
  field->set_pose(5.5, 2.4, 0.6);
  render();
  field->set_pose(9.0, 3.0, 1.0);
  field->set_pose(3.0, 6.0, -1.0);
  render();
  assert_matches_full_redraw("the robot painted before both updates was not erased");
  delete field;
}

// The first pose can arrive before the grid has laid the widget out (no
// box to compute): the robot is then first painted somewhere set_pose()
// never saw, and the next move still has to erase it.
static void test_pose_set_before_layout_is_still_erased(void) {
  LVField *field = make_field();
  field->set_pose(5.5, 2.4, 0.6);  // no render yet: image_ is still 0x0
  render();
  field->set_pose(10.0, 5.0, 2.0);
  TEST_ASSERT_TRUE(render() < kScreenPixels / 10);
  assert_matches_full_redraw("robot first drawn after layout was not erased");
  delete field;
}

static void test_non_finite_pose_falls_back_to_full_redraw(void) {
  LVField *field = make_field();
  field->set_pose(5.5, 2.4, 0.6);
  render();
  field->set_pose(NAN, 2.4, 0.6);
  render();
  assert_matches_full_redraw("NaN pose");
  field->set_pose(6.0, 3.0, 0.0);
  render();
  assert_matches_full_redraw("recovering from a NaN pose");
  delete field;
}

static void test_alliance_color_only_redraws_when_changed(void) {
  LVField *field = make_field(/*with_image=*/true);
  field->set_pose(5.5, 2.4, 0.6);
  field->set_alliance_red(false);
  render();

  // NT4Field calls this on every redraw, changed or not.
  field->set_alliance_red(false);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(0, render(), "unchanged alliance color caused a redraw");

  field->set_alliance_red(true);
  const uint32_t flushed = render();
  TEST_ASSERT_TRUE(flushed > 0);
  TEST_ASSERT_TRUE(flushed < kScreenPixels / 20);
  delete field;
}

static void test_alliance_color_change_leaves_no_old_color(void) {
  LVField *field = make_field();
  field->set_pose(5.5, 2.4, 0.6);
  field->set_alliance_red(false);
  render();
  field->set_alliance_red(true);
  render();
  assert_matches_full_redraw("alliance color change");
  delete field;
}

// ---- the map turned ----------------------------------------------------------------
// The widget draws the map turned (field26_image_cw / _acw / _half) and turns the robot
// with it. Normally the turn comes from the display's rotation; the tests choose it with
// apply_map_turn() so every turn can be shown on this landscape display (a quarter-turn
// map just sits in a narrow box on it).

namespace {

using lv_field::MapTurn;

const MapTurn kAllTurns[] = {MapTurn::kNone, MapTurn::kClockwise, MapTurn::kHalfTurn,
                             MapTurn::kCounterclockwise};

const lv_image_dsc_t *image_for_turn(MapTurn turn) {
  switch (turn) {
    case MapTurn::kClockwise:
      return &field26_image_cw;
    case MapTurn::kHalfTurn:
      return &field26_image_half;
    case MapTurn::kCounterclockwise:
      return &field26_image_acw;
    case MapTurn::kNone:
      break;
  }
  return &field26_image;
}

// A field shaped for the turn (a narrow box for a quarter-turn, the whole page otherwise).
LVField *make_turned_field(MapTurn turn, bool with_image) {
  LVField *field = make_field(with_image);
  if (lv_field::map_turn_is_sideways(turn)) {
    lv_obj_set_size(field->object(), 130, 260);
  }
  lv_obj_update_layout(lv_screen_active());
  field->apply_map_turn(turn);
  lv_obj_update_layout(lv_screen_active());
  return field;
}

lv_area_t image_area_of(LVField *field) {
  lv_area_t area;
  lv_obj_get_coords(lv_obj_get_child(field->object(), 0), &area);
  return area;
}

// Where the robot should be centered for a pose, per the pure placement.
lv_field::PixelOffset expected_center(LVField *field, MapTurn turn, double x_m, double y_m) {
  const lv_area_t area = image_area_of(field);
  const double unturned_height =
      lv_field::map_turn_is_sideways(turn) ? lv_area_get_width(&area) : lv_area_get_height(&area);
  const double scale = unturned_height / FIELD26_IMAGE_HEIGHT_PX;
  return lv_field::field_point_to_px_turned(turn, area.x1, area.y1, lv_area_get_width(&area),
                                            lv_area_get_height(&area), FIELD26_MARGIN_PX * scale,
                                            FIELD26_PIXELS_PER_METER * scale, x_m, y_m);
}

// How many drawn pixels lie in a strip 3 px wide running from `from` to `to` px away from
// (cx, cy) along the unit step (ux, uy).
int drawn_in_strip(const uint16_t backdrop, int32_t cx, int32_t cy, int ux, int uy, int from,
                   int to) {
  int count = 0;
  for (int d = from; d <= to; ++d) {
    for (int w = -1; w <= 1; ++w) {
      const int32_t x = cx + ux * d - uy * w;
      const int32_t y = cy + uy * d + ux * w;
      if (x >= 0 && y >= 0 && x < kWidth && y < kHeight &&
          g_screen[static_cast<size_t>(y) * kWidth + x] != backdrop) {
        ++count;
      }
    }
  }
  return count;
}

}  // namespace

// BEHAVIOR: PAGE-019
static void test_each_turn_draws_its_own_pre_turned_image(void) {
  for (MapTurn turn : kAllTurns) {
    LVField *field = make_turned_field(turn, /*with_image=*/true);
    lv_obj_t *image = lv_obj_get_child(field->object(), 0);
    char message[100];
    std::snprintf(message, sizeof(message), "turn %d", static_cast<int>(turn));
    TEST_ASSERT_TRUE_MESSAGE(lv_image_get_src(image) == image_for_turn(turn), message);
    // It keeps its own aspect and fits its box.
    const lv_image_dsc_t *want = image_for_turn(turn);
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_width(image) <= lv_obj_get_width(field->object()), message);
    TEST_ASSERT_TRUE_MESSAGE(lv_obj_get_height(image) <= lv_obj_get_height(field->object()),
                             message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(want->header.w > want->header.h,
                                  lv_obj_get_width(image) > lv_obj_get_height(image), message);
    delete field;
  }
}

// BEHAVIOR: PAGE-019
static void test_the_robot_is_drawn_where_each_turned_map_puts_it(void) {
  for (MapTurn turn : kAllTurns) {
    LVField *field = make_turned_field(turn, /*with_image=*/false);
    render();
    const uint16_t backdrop = g_screen[0];
    // A pose far from the middle in both axes, so a transposed or mirrored placement misses.
    const double x_m = 13.0;
    const double y_m = 2.0;
    field->set_pose(x_m, y_m, 0.0);
    render();

    int32_t x1 = kWidth, y1 = kHeight, x2 = -1, y2 = -1;
    for (int32_t y = 0; y < kHeight; ++y) {
      for (int32_t x = 0; x < kWidth; ++x) {
        if (g_screen[static_cast<size_t>(y) * kWidth + x] != backdrop) {
          x1 = x < x1 ? x : x1;
          y1 = y < y1 ? y : y1;
          x2 = x > x2 ? x : x2;
          y2 = y > y2 ? y : y2;
        }
      }
    }
    TEST_ASSERT_TRUE_MESSAGE(x2 >= 0, "nothing was drawn");
    const lv_field::PixelOffset expected = expected_center(field, turn, x_m, y_m);
    char message[160];
    std::snprintf(message, sizeof(message),
                  "turn %d: robot drawn at (%d..%d, %d..%d), expected center (%.1f, %.1f)",
                  static_cast<int>(turn), static_cast<int>(x1), static_cast<int>(x2),
                  static_cast<int>(y1), static_cast<int>(y2), static_cast<double>(expected.dx),
                  static_cast<double>(expected.dy));
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(2.5f, expected.dx, (x1 + x2) / 2.0f, message);
    TEST_ASSERT_FLOAT_WITHIN_MESSAGE(2.5f, expected.dy, (y1 + y2) / 2.0f, message);
    delete field;
  }
}

// BEHAVIOR: PAGE-019
static void test_the_forward_arrow_points_the_way_the_turned_map_runs(void) {
  // Rotation 0 faces +X: right, down, left or up the screen for the four turns. (The robot's
  // square looks the same turned or not, so only the arrow can tell.)
  const struct {
    MapTurn turn;
    int dx, dy;  // unit step of the arrow on screen
  } cases[] = {{MapTurn::kNone, 1, 0},
               {MapTurn::kClockwise, 0, 1},
               {MapTurn::kHalfTurn, -1, 0},
               {MapTurn::kCounterclockwise, 0, -1}};
  for (const auto &c : cases) {
    LVField *field = make_turned_field(c.turn, /*with_image=*/false);
    render();
    const uint16_t backdrop = g_screen[0];
    const double x_m = 8.27;
    const double y_m = 4.0;
    field->set_pose(x_m, y_m, 0.0);
    render();

    const lv_field::PixelOffset center = expected_center(field, c.turn, x_m, y_m);
    const lv_area_t area = image_area_of(field);
    const double unturned_height = lv_field::map_turn_is_sideways(c.turn)
                                       ? lv_area_get_width(&area)
                                       : lv_area_get_height(&area);
    const double ppm = FIELD26_PIXELS_PER_METER * unturned_height / FIELD26_IMAGE_HEIGHT_PX;
    const int half = static_cast<int>(std::lround(0.45 * ppm));  // half the robot's side, in px
    const int from = static_cast<int>(std::lround(half * 0.3));
    const int to = static_cast<int>(std::lround(half * 0.7));  // short of the square's own outline
    const int32_t cx = static_cast<int32_t>(std::lround(center.dx));
    const int32_t cy = static_cast<int32_t>(std::lround(center.dy));

    char message[100];
    std::snprintf(message, sizeof(message), "turn %d", static_cast<int>(c.turn));
    // The arrow is ahead of the center, along the map's +X...
    TEST_ASSERT_TRUE_MESSAGE(drawn_in_strip(backdrop, cx, cy, c.dx, c.dy, from, to) > 0, message);
    // ...and nothing behind it or a quarter-turn to either side, inside the square.
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drawn_in_strip(backdrop, cx, cy, -c.dx, -c.dy, from, to),
                                  message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drawn_in_strip(backdrop, cx, cy, -c.dy, c.dx, from, to),
                                  message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, drawn_in_strip(backdrop, cx, cy, c.dy, -c.dx, from, to),
                                  message);
    delete field;
  }
}

// BEHAVIOR: PAGE-019
static void test_moves_and_rotations_leave_no_trail_on_any_turned_map(void) {
  for (MapTurn turn : kAllTurns) {
    LVField *field = make_turned_field(turn, /*with_image=*/false);
    field->set_pose(5.5, 2.4, 0.6);
    render();
    struct Pose {
      double x, y, rot;
    };
    const Pose poses[] = {{5.52, 2.41, 1.35},
                          {12.0, 6.5, -2.0},
                          {0.2, 0.2, 3.1},
                          {16.3, 7.9, 0.0},
                          {8.27, 4.1, 0.785}};
    for (const Pose &pose : poses) {
      field->set_pose(pose.x, pose.y, pose.rot);
      TEST_ASSERT_TRUE(render() < kScreenPixels / 10);
      assert_matches_full_redraw("partial redraw left stale pixels on a turned map");
    }
    delete field;
  }
}

// BEHAVIOR: PAGE-019
static void test_a_display_rotation_re_picks_the_turn_even_when_nothing_is_resized(void) {
  // Landscape to upside-down landscape changes no size, so nothing but refresh_orientation()
  // can tell the widget. (This display is natively landscape: rotation 0 shows the map as is.)
  LVField *field = make_field(/*with_image=*/true);
  lv_obj_t *image = lv_obj_get_child(field->object(), 0);
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_TRUE(lv_image_get_src(image) == &field26_image);

  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_180);
  lv_obj_update_layout(lv_screen_active());
  field->refresh_orientation();
  TEST_ASSERT_TRUE_MESSAGE(lv_image_get_src(image) == &field26_image_half,
                           "the map did not turn when the display flipped");
  // Still landscape-shaped, and no size change was needed to get here.
  TEST_ASSERT_TRUE(lv_obj_get_width(image) > lv_obj_get_height(image));
  TEST_ASSERT_EQUAL_INT(456, lv_obj_get_width(lv_screen_active()));

  lv_display_set_rotation(g_display, LV_DISPLAY_ROTATION_0);
  lv_obj_update_layout(lv_screen_active());
  field->refresh_orientation();
  TEST_ASSERT_TRUE(lv_image_get_src(image) == &field26_image);
  delete field;
}

// A size that never settles: resizing the image makes the page lay out (as a layout that
// depended on the image would), the layout gives the field a different size each time, and its
// size-changed event arrives from inside update_image_size(): a nested request for another pass.
static lv_obj_t *g_osc_root = nullptr;
static bool g_osc_busy = false;
static int g_osc_layouts = 0;
static int g_osc_requests = 0;
static void osc_image_style_cb(lv_event_t *) {
  if (g_osc_busy || g_osc_layouts >= 200)
    return;  // 200: a missing cap fails the test, not hangs it
  g_osc_busy = true;
  ++g_osc_layouts;
  lv_obj_set_size(lv_obj_get_child(g_osc_root, 0), 20 + (g_osc_layouts % 2),
                  20);  // knocked off its fit again
  lv_obj_set_width(g_osc_root, 150 + (g_osc_layouts % 2) * 50);
  lv_obj_update_layout(lv_screen_active());
  g_osc_busy = false;
}
static void osc_root_size_cb(lv_event_t *) {
  ++g_osc_requests;
}

// BEHAVIOR: FIELD-002
static void test_a_size_that_never_settles_stops_re_fitting(void) {
  LVField *field = make_field(/*with_image=*/true);
  lv_obj_update_layout(lv_screen_active());
  lv_obj_t *image = lv_obj_get_child(field->object(), 0);
  g_osc_root = field->object();
  g_osc_layouts = 0;
  g_osc_requests = 0;
  lv_obj_set_size(image, 20, 20);  // off its fit, so the first pass resizes it
  lv_obj_add_event_cb(image, osc_image_style_cb, LV_EVENT_STYLE_CHANGED, nullptr);
  lv_obj_add_event_cb(g_osc_root, osc_root_size_cb, LV_EVENT_SIZE_CHANGED, nullptr);
  lv_obj_set_width(g_osc_root, 300);
  lv_obj_send_event(g_osc_root, LV_EVENT_SIZE_CHANGED, nullptr);  // must return, not loop
  g_osc_root = nullptr;
  TEST_ASSERT_TRUE_MESSAGE(g_osc_requests >= 3, "the re-fit never repeated, so nothing was tested");
  TEST_ASSERT_TRUE_MESSAGE(g_osc_layouts <= 12, "re-fit passes are not capped");
  delete field;
}

// BEHAVIOR: FIELD-002
static void test_a_normal_resize_still_settles_on_the_fitted_size(void) {
  LVField *field = make_field(/*with_image=*/true);
  lv_obj_t *image = lv_obj_get_child(field->object(), 0);
  lv_obj_update_layout(lv_screen_active());
  lv_obj_set_size(field->object(), 300, 280);
  lv_obj_update_layout(lv_screen_active());
  TEST_ASSERT_TRUE(lv_obj_get_width(image) <= 300);
  TEST_ASSERT_TRUE(lv_obj_get_width(image) > 250);
  delete field;
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(kWidth, kHeight);
  // PARTIAL with a full-screen buffer: each invalidated area is rendered
  // and flushed on its own, like the real board (FULL mode would redraw
  // everything every time, hiding exactly what's being tested).
  g_draw_buf.assign(kScreenPixels, 0);
  g_screen.assign(kScreenPixels, 0);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_display, g_draw_buf.data(), nullptr,
                         static_cast<uint32_t>(g_draw_buf.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(g_display, flush_cb);

  UNITY_BEGIN();
  RUN_TEST(test_pose_change_flushes_only_the_robot);
  RUN_TEST(test_strip_rendering_matches_full_buffer_render);
  RUN_TEST(test_moves_and_rotations_leave_no_trail);
  RUN_TEST(test_two_updates_before_one_render);
  RUN_TEST(test_pose_set_before_layout_is_still_erased);
  RUN_TEST(test_non_finite_pose_falls_back_to_full_redraw);
  RUN_TEST(test_alliance_color_only_redraws_when_changed);
  RUN_TEST(test_alliance_color_change_leaves_no_old_color);
  RUN_TEST(test_each_turn_draws_its_own_pre_turned_image);
  RUN_TEST(test_the_robot_is_drawn_where_each_turned_map_puts_it);
  RUN_TEST(test_the_forward_arrow_points_the_way_the_turned_map_runs);
  RUN_TEST(test_moves_and_rotations_leave_no_trail_on_any_turned_map);
  RUN_TEST(test_a_display_rotation_re_picks_the_turn_even_when_nothing_is_resized);
  RUN_TEST(test_a_size_that_never_settles_stops_re_fitting);
  RUN_TEST(test_a_normal_resize_still_settles_on_the_fitted_size);
  return UNITY_END();
}
