// Correctness tests for camera/camera_layout.h: where the camera picture goes on the page and
// how a frame sits in it, in every way the board can be held. Header-only logic, checked
// against a real LVGL display (natively portrait, like the AMOLED panel) put through all
// four rotations, with LVGL's own transform -- lv_display_rotate_area()/lv_draw_sw_rotate(),
// the pair canary_board_blit() uses -- taking the picture to the panel.
//
// It also covers the picture's size (CAM-DISP-014): the frame is scaled to fit the page (the
// limiting axis is exactly the page's), never enlarged, and camera_scale.h's blockwise
// resample tiles the drawn picture with no gap or overlap.
//
// BEHAVIOR: CAM-DISP-013, CAM-DISP-014
// (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "board/board_info.h"
#include "camera/camera_layout.h"
#include "camera/camera_scale.h"
#include "lvgl.h"

extern "C" {
#include "unity.h"
}

using camera_layout::Fit;
using camera_layout::Rect;

void setUp() {}
void tearDown() {}

namespace {

// The panel is turned a quarter here (native size); the page's grid sits inside a 10 px inset
// (kPageBezelClearancePx 8 + the pixel shift's 2) and the camera widget keeps a
// 38 px caption (NT4CameraStream::kCaptionHeight).
constexpr int kPanelW = canary_board_info().native_width;
constexpr int kPanelH = canary_board_info().native_height;
constexpr int kInset = 10;
constexpr int kCaption = 38;

// The hand-worked camera sizes in test_the_picture_fills_the_pages_limiting_axis_in_both_holds
// are for this panel.
bool is_the_shipped_panel() {
  return kPanelW == 280 && kPanelH == 456;
}

struct Hold {
  const char *name;
  lv_display_rotation_t rotation;
};

// The AMOLED driver maps its four holds the same way (to_lv_rotation(): Portrait 0,
// Landscape 90, PortraitFlipped 180, LandscapeFlipped 270).
const Hold kHolds[] = {{"rotation 0 (portrait)", LV_DISPLAY_ROTATION_0},
                       {"rotation 90 (landscape)", LV_DISPLAY_ROTATION_90},
                       {"rotation 180 (portrait flipped)", LV_DISPLAY_ROTATION_180},
                       {"rotation 270 (landscape flipped)", LV_DISPLAY_ROTATION_270}};

// The camera widget's box for a display of this (logical) size: the whole page inside the inset.
Rect widget_box(lv_display_t *display) {
  return {kInset, kInset, lv_display_get_horizontal_resolution(display) - 1 - kInset,
          lv_display_get_vertical_resolution(display) - 1 - kInset};
}

}  // namespace

static void test_the_video_area_sits_below_the_caption_and_is_even(void) {
  Rect video;
  TEST_ASSERT_TRUE(camera_layout::video_area({10, 10, 445, 269}, kCaption, &video));
  TEST_ASSERT_EQUAL_INT(10, video.x1);
  TEST_ASSERT_EQUAL_INT(48, video.y1);
  TEST_ASSERT_EQUAL_INT(0, video.x1 & 1);
  TEST_ASSERT_EQUAL_INT(0, video.y1 & 1);
  TEST_ASSERT_EQUAL_INT(0, camera_layout::width_of(video) & 1);
  TEST_ASSERT_EQUAL_INT(0, camera_layout::height_of(video) & 1);
  // An odd origin and an odd size are both rounded inward, never outward.
  TEST_ASSERT_TRUE(camera_layout::video_area({11, 11, 100, 200}, 0, &video));
  TEST_ASSERT_EQUAL_INT(12, video.x1);
  TEST_ASSERT_EQUAL_INT(12, video.y1);
  TEST_ASSERT_TRUE(video.x2 <= 100 && video.y2 <= 200);
  TEST_ASSERT_EQUAL_INT(0, camera_layout::width_of(video) & 1);
  TEST_ASSERT_EQUAL_INT(0, camera_layout::height_of(video) & 1);
  // A page not laid out yet (or too small to draw in) gives nothing.
  TEST_ASSERT_FALSE(camera_layout::video_area({0, 0, 0, 0}, kCaption, &video));
  TEST_ASSERT_FALSE(camera_layout::video_area({0, 0, 400, kCaption + 10}, kCaption, &video));
}

static void test_a_frame_is_fitted_inside_the_page_centered_and_undistorted(void) {
  // The frame sizes the camera servers send (and odd ones), into the page in every hold.
  const int frames[][2] = {{640, 480}, {320, 240}, {160, 120},   {1280, 720}, {640, 400},
                           {640, 360}, {321, 241}, {1920, 1080}, {96, 64}};
  lv_display_t *display = lv_display_create(kPanelW, kPanelH);
  for (const Hold &hold : kHolds) {
    lv_display_set_rotation(display, hold.rotation);
    Rect video;
    TEST_ASSERT_TRUE(camera_layout::video_area(widget_box(display), kCaption, &video));
    const int32_t video_w = camera_layout::width_of(video);
    const int32_t video_h = camera_layout::height_of(video);
    for (const auto &frame : frames) {
      const int width = frame[0];
      const int height = frame[1];
      const Fit fit = camera_layout::fit(width, height, video);
      char message[200];
      std::snprintf(message, sizeof(message),
                    "%s, %dx%d frame -> %dx%d at (%d, %d), decoded 1/%d (%dx%d)", hold.name, width,
                    height, static_cast<int>(fit.out_w), static_cast<int>(fit.out_h),
                    static_cast<int>(fit.x), static_cast<int>(fit.y), 1 << fit.shift,
                    static_cast<int>(fit.src_w), static_cast<int>(fit.src_h));
      // Even size and origin, as the panel needs; inside the video area; never bigger than decoded.
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, fit.x & 1, message);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, fit.y & 1, message);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, fit.out_w & 1, message);
      TEST_ASSERT_EQUAL_INT_MESSAGE(0, fit.out_h & 1, message);
      TEST_ASSERT_TRUE_MESSAGE(fit.x >= video.x1 && fit.x + fit.out_w - 1 <= video.x2, message);
      TEST_ASSERT_TRUE_MESSAGE(fit.y >= video.y1 && fit.y + fit.out_h - 1 <= video.y2, message);
      TEST_ASSERT_TRUE_MESSAGE(fit.out_w <= fit.src_w && fit.out_h <= fit.src_h, message);
      TEST_ASSERT_EQUAL_INT_MESSAGE((width >> fit.shift) & ~1, fit.src_w, message);
      TEST_ASSERT_EQUAL_INT_MESSAGE((height >> fit.shift) & ~1, fit.src_h, message);
      // Never enlarged: at most the frame's own (even) size.
      TEST_ASSERT_TRUE_MESSAGE(fit.out_w <= (width & ~1) && fit.out_h <= (height & ~1), message);
      // Aspect kept to the even rounding (a pixel or two on the short side).
      TEST_ASSERT_TRUE_MESSAGE(
          std::abs(fit.out_w * height - fit.out_h * width) <= 2 * std::max(width, height), message);
      // The biggest that fits: the limiting axis is exactly the page's, unless the frame is native
      // size (it fits whole).
      const bool native = fit.out_w == (width & ~1) && fit.out_h == (height & ~1);
      if (!native) {
        TEST_ASSERT_TRUE_MESSAGE(fit.out_w == video_w || fit.out_h == video_h, message);
      }
      // Centered, to within the even rounding.
      const int32_t left = fit.x - video.x1;
      const int32_t right = video.x2 - (fit.x + fit.out_w - 1);
      const int32_t top = fit.y - video.y1;
      const int32_t bottom = video.y2 - (fit.y + fit.out_h - 1);
      TEST_ASSERT_INT_WITHIN_MESSAGE(2, left, right, message);
      TEST_ASSERT_INT_WITHIN_MESSAGE(2, top, bottom, message);
      // The decoder does as much of the downscale as it can without going under the target: the
      // next step would be too small, so what is left for the resampler is under 2x.
      if (fit.shift < camera_layout::kMaxScaleShift) {
        TEST_ASSERT_TRUE_MESSAGE(
            (width >> (fit.shift + 1)) < fit.out_w || (height >> (fit.shift + 1)) < fit.out_h,
            message);
        TEST_ASSERT_TRUE_MESSAGE(fit.out_w * 2 > fit.src_w - 4 || fit.out_h * 2 > fit.src_h - 4,
                                 message);
      }
    }
  }
  lv_display_delete(display);
}

static void test_the_picture_fills_the_pages_limiting_axis_in_both_holds(void) {
  // The video area is 260 x 398 in portrait and 436 x 222 in landscape on the shipped panel (the
  // caption and the inset take the same from both). The user's requirement: in portrait the
  // picture is as wide as the area; in landscape it is as tall as the area.
  const int portrait_w = kPanelW - 2 * kInset;
  const int portrait_h = kPanelH - 2 * kInset - kCaption;
  const int landscape_w = kPanelH - 2 * kInset;
  const int landscape_h = kPanelW - 2 * kInset - kCaption;
  lv_display_t *display = lv_display_create(kPanelW, kPanelH);
  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_0);
  Rect portrait;
  TEST_ASSERT_TRUE(camera_layout::video_area(widget_box(display), kCaption, &portrait));
  TEST_ASSERT_EQUAL_INT(portrait_w, camera_layout::width_of(portrait));
  TEST_ASSERT_EQUAL_INT(portrait_h, camera_layout::height_of(portrait));

  lv_display_set_rotation(display, LV_DISPLAY_ROTATION_90);
  Rect landscape;
  TEST_ASSERT_TRUE(camera_layout::video_area(widget_box(display), kCaption, &landscape));
  TEST_ASSERT_EQUAL_INT(landscape_w, camera_layout::width_of(landscape));
  TEST_ASSERT_EQUAL_INT(landscape_h, camera_layout::height_of(landscape));
  lv_display_delete(display);

  // The camera sizes below are worked out by hand for the shipped panel's areas.
  if (!is_the_shipped_panel()) {
    return;
  }

  // The real Systemcore camera, 320x240. A power-of-two fit would drop it to 160x120 in both
  // holds (240 > 222 and 320 > 260).
  Fit fit = camera_layout::fit(320, 240, landscape);
  TEST_ASSERT_EQUAL_INT(222, fit.out_h);
  TEST_ASSERT_EQUAL_INT(296, fit.out_w);
  TEST_ASSERT_EQUAL_INT(0, fit.shift);  // decoded whole: 320x240 >= 296x222
  fit = camera_layout::fit(320, 240, portrait);
  TEST_ASSERT_EQUAL_INT(260, fit.out_w);
  TEST_ASSERT_EQUAL_INT(194, fit.out_h);  // 195 exactly; the panel's even rule rounds it down
  TEST_ASSERT_EQUAL_INT(0, fit.shift);
  TEST_ASSERT_EQUAL_INT((portrait.y1 + (398 - 194) / 2) & ~1, fit.y);  // 147, rounded to even

  // 640x480: decoded at 1/2 (320x240) in both, scaled the rest of the way block by block.
  fit = camera_layout::fit(640, 480, landscape);
  TEST_ASSERT_EQUAL_INT(222, fit.out_h);
  TEST_ASSERT_EQUAL_INT(296, fit.out_w);
  TEST_ASSERT_EQUAL_INT(1, fit.shift);
  fit = camera_layout::fit(640, 480, portrait);
  TEST_ASSERT_EQUAL_INT(260, fit.out_w);
  TEST_ASSERT_EQUAL_INT(194, fit.out_h);
  TEST_ASSERT_EQUAL_INT(1, fit.shift);

  // 640x360 (16:9): 394 x 222 landscape; 260 x 146 portrait.
  fit = camera_layout::fit(640, 360, landscape);
  TEST_ASSERT_EQUAL_INT(222, fit.out_h);
  TEST_ASSERT_EQUAL_INT(394, fit.out_w);
  TEST_ASSERT_EQUAL_INT(0, fit.shift);  // 1/2 would be 320 wide: under 394, an enlargement
  fit = camera_layout::fit(640, 360, portrait);
  TEST_ASSERT_EQUAL_INT(260, fit.out_w);
  TEST_ASSERT_EQUAL_INT(146, fit.out_h);
  TEST_ASSERT_EQUAL_INT(1, fit.shift);

  // The 160x120 camera stays at its own size, centered, in both pages: no enlarging.
  fit = camera_layout::fit(160, 120, landscape);
  TEST_ASSERT_EQUAL_INT(160, fit.out_w);
  TEST_ASSERT_EQUAL_INT(120, fit.out_h);
  TEST_ASSERT_EQUAL_INT(0, fit.shift);
  TEST_ASSERT_EQUAL_INT(landscape.x1 + (436 - 160) / 2, fit.x);
  fit = camera_layout::fit(160, 120, portrait);
  TEST_ASSERT_EQUAL_INT(160, fit.out_w);
  TEST_ASSERT_EQUAL_INT(120, fit.out_h);
  // A frame that exactly fills the page is not rescaled at all.
  fit = camera_layout::fit(436, 222, landscape);
  TEST_ASSERT_EQUAL_INT(436, fit.out_w);
  TEST_ASSERT_EQUAL_INT(222, fit.out_h);
  TEST_ASSERT_EQUAL_INT(0, fit.shift);
}

static void test_a_frame_far_bigger_than_the_page_is_still_fitted_not_cropped(void) {
  const Rect dest = {10, 42, 109, 141};  // 100 x 100
  const Fit fit = camera_layout::fit(1280, 960, dest);
  TEST_ASSERT_EQUAL_INT(camera_layout::kMaxScaleShift, fit.shift);  // 320 x 240 decoded
  TEST_ASSERT_EQUAL_INT(100, fit.out_w);
  TEST_ASSERT_EQUAL_INT(74, fit.out_h);  // 75 rounded down to even
  TEST_ASSERT_TRUE(fit.out_w < fit.src_w && fit.out_h < fit.src_h);
  TEST_ASSERT_EQUAL_INT(10, fit.x);
  TEST_ASSERT_EQUAL_INT(54, fit.y);  // 42 + (100 - 74) / 2 = 55, rounded to even
}

// What JPEGDEC hands the block callback for a frame decoded at 1/(1 << shift): a row of MCUs
// at a time, as many MCUs wide as fit 2048 pixels (jpeg.inl, DecodeJPEG()), the right-most
// block's MCU padding marked 0xFFFF, the true width and height trimmed at the picture's edge.
struct Mcu {
  const char *name;
  int w;
  int h;
};
const Mcu kMcus[] = {{"4:2:0", 16, 16}, {"4:2:2", 16, 8}, {"4:4:4", 8, 8}, {"4:4:0", 8, 16}};

enum class Plane { kColumn, kRow };  // each decoded pixel holds its own column, or its own row

struct Assembled {
  std::vector<int32_t> value;  // the column / row stored at each drawn pixel, -1 if never written
  std::vector<int> writes;
  int blocks = 0;
  int skipped = 0;
};

// Decodes a (width x height) frame into blocks (as camera_jpeg would), maps and resamples each
// into the drawn picture (fit.out_w x fit.out_h) the way draw_block() does, counting writes per
// pixel. `in_place` shrinks the decoder's own buffer, as core1 does; otherwise a separate one.
Assembled assemble(int width, int height, const Mcu &mcu, const Fit &fit, Plane plane,
                   bool in_place) {
  Assembled out;
  out.value.assign(static_cast<size_t>(fit.out_w * fit.out_h), -1);
  out.writes.assign(out.value.size(), 0);
  const int adjust = (1 << fit.shift) - 1;
  const int cur_w = (width + adjust) >> fit.shift;  // JPEGDEC's iCurW / iCurH
  const int cur_h = (height + adjust) >> fit.shift;
  const int mcu_w = mcu.w >> fit.shift;
  const int mcu_h = mcu.h >> fit.shift;
  const int mcus_per_row = (width + mcu.w - 1) / mcu.w;
  const int mcus_per_block = std::min(2048 / (mcu_w * mcu_h), mcus_per_row);
  for (int row = 0; row * mcu_h < cur_h; ++row) {
    for (int first = 0; first < mcus_per_row; first += mcus_per_block) {
      const int pitch = std::min(mcus_per_block, mcus_per_row - first) * mcu_w;
      const int x = first * mcu_w;
      const int y = row * mcu_h;
      const int used_w = std::min(pitch, cur_w - x);
      const int used_h = std::min(mcu_h, cur_h - y);
      TEST_ASSERT_TRUE(static_cast<size_t>(pitch * mcu_h) <= 2048);
      std::vector<uint16_t> pixels(static_cast<size_t>(pitch * mcu_h), 0xFFFF);
      for (int r = 0; r < used_h; ++r) {
        for (int c = 0; c < used_w; ++c) {
          pixels[static_cast<size_t>(r * pitch + c)] =
              static_cast<uint16_t>(plane == Plane::kColumn ? x + c : y + r);
        }
      }
      camera_scale::BlockMap map;
      if (!camera_scale::map_block(fit, x, y, used_w, used_h, &map)) {
        ++out.skipped;
        continue;
      }
      ++out.blocks;
      std::vector<uint16_t> separate(static_cast<size_t>(map.w * map.h));
      const uint16_t *drawn;
      int drawn_pitch;
      if (map.w == map.src_w && map.h == map.src_h) {
        drawn = pixels.data();
        drawn_pitch = pitch;
      } else if (in_place) {
        camera_scale::resample(pixels.data(), map.w, map.w, map.h, pixels.data(), pitch, map.src_w,
                               map.src_h);
        drawn = pixels.data();
        drawn_pitch = map.w;
      } else {
        camera_scale::resample(separate.data(), map.w, map.w, map.h, pixels.data(), pitch,
                               map.src_w, map.src_h);
        drawn = separate.data();
        drawn_pitch = map.w;
      }
      TEST_ASSERT_TRUE(map.x >= 0 && map.y >= 0 && map.x + map.w <= fit.out_w &&
                       map.y + map.h <= fit.out_h);
      TEST_ASSERT_EQUAL_INT(0, map.x & 1);
      TEST_ASSERT_EQUAL_INT(0, map.y & 1);
      TEST_ASSERT_EQUAL_INT(0, map.w & 1);
      TEST_ASSERT_EQUAL_INT(0, map.h & 1);
      TEST_ASSERT_TRUE(static_cast<size_t>(map.w * map.h) <= 2048);
      for (int r = 0; r < map.h; ++r) {
        for (int c = 0; c < map.w; ++c) {
          const size_t at = static_cast<size_t>((map.y + r) * fit.out_w + map.x + c);
          out.value[at] = drawn[r * drawn_pitch + c];
          ++out.writes[at];
        }
      }
    }
  }
  return out;
}

static void test_blocks_resampled_to_the_picture_tile_it_with_no_gap_or_overlap(void) {
  const int frames[][2] = {{640, 480}, {320, 240}, {160, 120},  {1280, 720},
                           {640, 360}, {321, 241}, {1280, 960}, {96, 64}};
  // The pages the camera sees on the AMOLED (landscape and portrait), and a few awkward ones.
  const Rect pages[] = {
      {10, 42, 445, 269}, {10, 42, 269, 445}, {0, 0, 99, 99}, {0, 0, 63, 301}, {2, 2, 33, 33}};
  int total_blocks = 0;
  for (const Rect &page : pages) {
    for (const auto &frame : frames) {
      const Fit fit = camera_layout::fit(frame[0], frame[1], page);
      for (const Mcu &mcu : kMcus) {
        char message[200];
        std::snprintf(message, sizeof(message), "%dx%d frame, %s, in %dx%d -> %dx%d decoded 1/%d",
                      frame[0], frame[1], mcu.name, static_cast<int>(camera_layout::width_of(page)),
                      static_cast<int>(camera_layout::height_of(page)), static_cast<int>(fit.out_w),
                      static_cast<int>(fit.out_h), 1 << fit.shift);
        const Assembled columns = assemble(frame[0], frame[1], mcu, fit, Plane::kColumn, true);
        const Assembled rows = assemble(frame[0], frame[1], mcu, fit, Plane::kRow, true);
        total_blocks += columns.blocks;
        // Every drawn pixel written exactly once: no gap, no overlap.
        for (size_t i = 0; i < columns.writes.size(); ++i) {
          TEST_ASSERT_EQUAL_INT_MESSAGE(1, columns.writes[i], message);
          TEST_ASSERT_EQUAL_INT_MESSAGE(1, rows.writes[i], message);
        }
        // Each drawn pixel is a source pixel near where it belongs: the whole-frame nearest pixel,
        // to within the blocks' even-rounded edges (at most 2 drawn pixels' worth of source) --
        // and never padding (0xFFFF) or outside the decoded picture.
        const int tolerance_x = (2 * fit.src_w + fit.out_w - 1) / fit.out_w + 1;
        const int tolerance_y = (2 * fit.src_h + fit.out_h - 1) / fit.out_h + 1;
        for (int dy = 0; dy < fit.out_h; ++dy) {
          int32_t previous = -1;
          for (int dx = 0; dx < fit.out_w; ++dx) {
            const size_t at = static_cast<size_t>(dy * fit.out_w + dx);
            const int32_t sx = columns.value[at];
            const int32_t sy = rows.value[at];
            TEST_ASSERT_TRUE_MESSAGE(sx >= 0 && sx < fit.src_w && sy >= 0 && sy < fit.src_h,
                                     message);
            const int32_t ideal_x =
                (int32_t)((2 * (int64_t)dx + 1) * fit.src_w / (2 * (int64_t)fit.out_w));
            const int32_t ideal_y =
                (int32_t)((2 * (int64_t)dy + 1) * fit.src_h / (2 * (int64_t)fit.out_h));
            TEST_ASSERT_INT_WITHIN_MESSAGE(tolerance_x, ideal_x, sx, message);
            TEST_ASSERT_INT_WITHIN_MESSAGE(tolerance_y, ideal_y, sy, message);
            // Left to right never goes backwards (a picture, not a shuffle).
            TEST_ASSERT_TRUE_MESSAGE(sx >= previous, message);
            previous = sx;
          }
        }
        // Shrinking the decoder's own buffer in place gives exactly what a separate buffer does.
        const Assembled separate = assemble(frame[0], frame[1], mcu, fit, Plane::kColumn, false);
        TEST_ASSERT_TRUE_MESSAGE(separate.value == columns.value, message);
      }
    }
  }
  TEST_ASSERT_TRUE(total_blocks > 100);
}

static void test_a_block_that_rounds_to_nothing_is_skipped_and_leaves_no_gap(void) {
  // 4:4:4 at 1/4 is 2 x 2 pixel MCUs; at a ratio of 1/3 a 2-pixel block maps to 0 or 2 pixels.
  const Rect page = {0, 0, 105, 79};  // 106 x 80
  const Fit fit = camera_layout::fit(1280, 960, page);
  TEST_ASSERT_EQUAL_INT(2, fit.shift);
  const Mcu tiny = {"4:4:4", 8, 8};
  const Assembled result = assemble(1280, 960, tiny, fit, Plane::kColumn, true);
  TEST_ASSERT_TRUE(result.blocks > 0);
  for (int count : result.writes) {
    TEST_ASSERT_EQUAL_INT(1, count);
  }
  // Direct: a block outside the picture is refused, whatever the side.
  camera_scale::BlockMap map;
  TEST_ASSERT_FALSE(camera_scale::map_block(fit, fit.src_w, 0, 8, 8, &map));
  TEST_ASSERT_FALSE(camera_scale::map_block(fit, 0, fit.src_h + 4, 8, 8, &map));
  TEST_ASSERT_FALSE(camera_scale::map_block(fit, -2, 0, 8, 8, &map));
  // A 2 x 2 block at a ratio of 1/3 either rounds away or maps to 2 x 2, never anything odd.
  int refused = 0;
  for (int x = 0; x + 2 <= fit.src_w; x += 2) {
    if (camera_scale::map_block(fit, x, 0, 2, 2, &map)) {
      TEST_ASSERT_EQUAL_INT(2, map.w);
    } else {
      ++refused;
    }
  }
  TEST_ASSERT_TRUE(refused > 0);
}

static void test_the_resampler_takes_the_middle_pixel_of_each_cell(void) {
  // 8 -> 6 columns, 4 -> 2 rows from a pitch-10 source, into a pitch-7 destination.
  uint16_t source[4 * 10];
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 10; ++c)
      source[r * 10 + c] = static_cast<uint16_t>(r * 100 + c);
  }
  uint16_t out[2 * 7] = {};
  camera_scale::resample(out, 7, 6, 2, source, 10, 8, 4);
  for (int r = 0; r < 2; ++r) {
    for (int c = 0; c < 6; ++c) {
      const int sr = camera_scale::source_index(r, 2, 4);
      const int sc = camera_scale::source_index(c, 6, 8);
      TEST_ASSERT_EQUAL_INT(sr * 100 + sc, out[r * 7 + c]);
    }
    TEST_ASSERT_EQUAL_INT(0, out[r * 7 + 6]);  // the pitch's padding is untouched
  }
  TEST_ASSERT_EQUAL_INT(1, camera_scale::source_index(0, 2, 4));  // the row at the middle of cell 0
  TEST_ASSERT_EQUAL_INT(3, camera_scale::source_index(1, 2, 4));
  // 1:1 is the identity.
  for (int i = 0; i < 8; ++i)
    TEST_ASSERT_EQUAL_INT(i, camera_scale::source_index(i, 8, 8));
}

// canary_board_blit() sends a logical block to the panel with lv_display_rotate_area() and
// lv_draw_sw_rotate() (a plain copy in the panel's native hold). Run the same calls on the
// picture's top strip in each hold and compare every panel pixel with what LVGL's own
// physical-to-logical transform says belongs there.
static void test_the_picture_lands_upright_and_in_place_on_the_panel_in_every_hold(void) {
  lv_display_t *display = lv_display_create(kPanelW, kPanelH);
  for (const Hold &hold : kHolds) {
    lv_display_set_rotation(display, hold.rotation);
    Rect video;
    TEST_ASSERT_TRUE(camera_layout::video_area(widget_box(display), kCaption, &video));
    const Fit fit = camera_layout::fit(640, 480, video);

    // The picture's top-left strip, as the decoder hands it to the blitter: a unique value per
    // pixel, so any misplaced or mis-oriented pixel is caught.
    const int32_t block_w = fit.out_w;
    const int32_t block_h = 16;
    std::vector<uint16_t> source(static_cast<size_t>(block_w * block_h));
    for (int32_t i = 0; i < block_w * block_h; ++i) {
      source[static_cast<size_t>(i)] = static_cast<uint16_t>(i + 1);
    }
    const lv_area_t logical = {fit.x, fit.y, fit.x + block_w - 1, fit.y + block_h - 1};

    // What canary_board_blit() does.
    lv_area_t physical = logical;
    lv_display_rotate_area(display, &physical);
    std::vector<uint16_t> panel_block(static_cast<size_t>(block_w * block_h));
    if (hold.rotation != LV_DISPLAY_ROTATION_0) {
      lv_draw_sw_rotate(source.data(), panel_block.data(), block_w, block_h, block_w * 2,
                        lv_area_get_width(&physical) * 2, hold.rotation, LV_COLOR_FORMAT_RGB565);
    } else {
      panel_block = source;
    }

    char message[160];
    std::snprintf(message, sizeof(message), "%s", hold.name);
    // On the panel, and aligned the way the panel's windows must be.
    TEST_ASSERT_TRUE_MESSAGE(
        physical.x1 >= 0 && physical.y1 >= 0 && physical.x2 < kPanelW && physical.y2 < kPanelH,
        message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, physical.x1 & 1, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, physical.y1 & 1, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, lv_area_get_width(&physical) & 1, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, lv_area_get_height(&physical) & 1, message);
    TEST_ASSERT_EQUAL_INT_MESSAGE(
        block_w * block_h, lv_area_get_width(&physical) * lv_area_get_height(&physical), message);

    // Every panel pixel of the window holds the picture pixel LVGL says is logically there: the
    // same mapping an LVGL flush gets, so the picture is turned exactly as the page around it is.
    const int32_t physical_w = lv_area_get_width(&physical);
    for (int32_t py = physical.y1; py <= physical.y2; ++py) {
      for (int32_t px = physical.x1; px <= physical.x2; ++px) {
        lv_point_t point = {px, py};
        lv_display_rotate_point(display, &point);  // physical -> logical
        const int32_t sx = point.x - logical.x1;
        const int32_t sy = point.y - logical.y1;
        TEST_ASSERT_TRUE_MESSAGE(sx >= 0 && sx < block_w && sy >= 0 && sy < block_h, message);
        const uint16_t expected = source[static_cast<size_t>(sy * block_w + sx)];
        const uint16_t got =
            panel_block[static_cast<size_t>((py - physical.y1) * physical_w + (px - physical.x1))];
        if (expected != got) {
          char detail[200];
          std::snprintf(detail, sizeof(detail), "%s: panel (%d, %d) holds %u, expected %u",
                        hold.name, static_cast<int>(px), static_cast<int>(py),
                        static_cast<unsigned>(got), static_cast<unsigned>(expected));
          TEST_FAIL_MESSAGE(detail);
        }
      }
    }
  }
  lv_display_delete(display);
}

static void test_the_video_area_never_reaches_into_the_bezel_margin_in_any_hold(void) {
  // The video area's footprint on the panel is inside the page's own (the whole panel less the
  // inset) in every hold.
  lv_display_t *display = lv_display_create(kPanelW, kPanelH);
  for (const Hold &hold : kHolds) {
    lv_display_set_rotation(display, hold.rotation);
    Rect video;
    TEST_ASSERT_TRUE(camera_layout::video_area(widget_box(display), kCaption, &video));
    lv_area_t physical = {video.x1, video.y1, video.x2, video.y2};
    lv_display_rotate_area(display, &physical);
    char message[100];
    std::snprintf(message, sizeof(message), "%s: video area on the panel (%d,%d)-(%d,%d)",
                  hold.name, static_cast<int>(physical.x1), static_cast<int>(physical.y1),
                  static_cast<int>(physical.x2), static_cast<int>(physical.y2));
    TEST_ASSERT_TRUE_MESSAGE(physical.x1 >= kInset && physical.y1 >= kInset, message);
    TEST_ASSERT_TRUE_MESSAGE(
        physical.x2 <= kPanelW - 1 - kInset && physical.y2 <= kPanelH - 1 - kInset, message);
  }
  lv_display_delete(display);
}

int main(void) {
  lv_init();
  UNITY_BEGIN();
  RUN_TEST(test_the_video_area_sits_below_the_caption_and_is_even);
  RUN_TEST(test_a_frame_is_fitted_inside_the_page_centered_and_undistorted);
  RUN_TEST(test_the_picture_fills_the_pages_limiting_axis_in_both_holds);
  RUN_TEST(test_a_frame_far_bigger_than_the_page_is_still_fitted_not_cropped);
  RUN_TEST(test_blocks_resampled_to_the_picture_tile_it_with_no_gap_or_overlap);
  RUN_TEST(test_a_block_that_rounds_to_nothing_is_skipped_and_leaves_no_gap);
  RUN_TEST(test_the_resampler_takes_the_middle_pixel_of_each_cell);
  RUN_TEST(test_the_picture_lands_upright_and_in_place_on_the_panel_in_every_hold);
  RUN_TEST(test_the_video_area_never_reaches_into_the_bezel_margin_in_any_hold);
  return UNITY_END();
}
