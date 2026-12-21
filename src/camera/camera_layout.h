#pragma once

// Pure, hardware-free geometry for the camera picture: where on the page the video
// goes and how the decoder's frame sits inside it. No LVGL, lwIP or Pico dependency, so
// it is host-tested (tests/camera/test_camera_layout.cpp) and shared by
// nt4_widgets/nt4_camera_stream.cpp (the area) and camera_stream.cpp (the fit, on core1).
//
// Every coordinate here is in the DISPLAY'S LOGICAL frame -- the one LVGL lays the page
// out in and the one canary_board_blit() takes. The board rotates a blit into the
// panel exactly as it rotates an LVGL flush (lv_display_rotate_area() +
// lv_draw_sw_rotate()), so the picture stays upright for the user in all four holds, and
// in a portrait hold the (landscape-shaped) frame is simply fitted into the narrower page:
// scaled to fit inside it (aspect kept, never enlarged), centered, the rest of the page left
// to the page's black backdrop. The scale is arbitrary, not a power of two: the decoder
// downscales by 1/1, 1/2 or 1/4 (the smallest step that is still at least as big as the
// target, `Fit::shift`), and camera_scale.h shrinks the remaining (0.5, 1] with a nearest-
// neighbor resample per decoded block. A power-of-two-only fit would drop a 320x240
// frame to 160x120 whenever the page was a few pixels short of 240.

#include <cstdint>

namespace camera_layout {

// Decode-time downscaling stops at 1/4: at 1/8 JPEGDEC's blocks can be one pixel wide,
// and the panel needs even-aligned windows.
constexpr int kMaxScaleShift = 2;

// The smallest page that is worth drawing a picture in.
constexpr int32_t kMinVideoPx = 16;

struct Rect {
  int32_t x1;
  int32_t y1;
  int32_t x2;  // inclusive, like lv_area_t
  int32_t y2;
};

constexpr int32_t width_of(const Rect &r) {
  return r.x2 - r.x1 + 1;
}
constexpr int32_t height_of(const Rect &r) {
  return r.y2 - r.y1 + 1;
}

// The area of the page the video may use: `content` (the camera widget's box) below its
// `caption_height` caption, shrunk to the even-aligned origin and size the panel's windows
// need. False when nothing usable is left (the page is not laid out yet).
inline bool video_area(Rect content, int32_t caption_height, Rect *out) {
  content.y1 += caption_height;
  content.x1 = (content.x1 + 1) & ~1;
  content.y1 = (content.y1 + 1) & ~1;
  if (((content.x2 - content.x1 + 1) & 1) != 0)
    --content.x2;
  if (((content.y2 - content.y1 + 1) & 1) != 0)
    --content.y2;
  if (width_of(content) < kMinVideoPx || height_of(content) < kMinVideoPx) {
    return false;
  }
  *out = content;
  return true;
}

struct Fit {
  int shift;      // decode-time downscale: 0..kMaxScaleShift, a frame is 1/(1<<shift)
  int32_t src_w;  // the decoded picture's size, even: (width >> shift) & ~1
  int32_t src_h;
  int32_t out_w;  // the drawn picture's size, even, <= src_w x src_h (a downscale or 1:1)
  int32_t out_h;
  int32_t x;  // its top-left, even, centered in dest
  int32_t y;
};

// The largest picture that fits `dest` ("contain"): the frame scaled by one factor on both
// axes (aspect kept to the even rounding), never above 1:1, centered. The axis that limits
// it is exactly the page's size: a 320x240 frame is 436x228 landscape -> 304x228 (height =
// the page's height) and 260x404 portrait -> 260x194 (width = the page's width; 195 rounds
// down to the even size the panel needs). A frame smaller than the page stays at its own
// size. The decoder then runs at the smallest downscale that is still >= that size, so the
// rest is a downscale by (0.5, 1] (camera_scale.h) -- or, beyond 1/4, by less than that.
inline Fit fit(int width, int height, const Rect &dest) {
  const int32_t dest_w = width_of(dest);
  const int32_t dest_h = height_of(dest);
  int32_t out_w;
  int32_t out_h;
  if (width <= dest_w && height <= dest_h) {
    out_w = width;
    out_h = height;
  } else if (dest_w * height <= dest_h * width) {
    out_w = dest_w;  // width-limited
    out_h = height * dest_w / width;
  } else {
    out_h = dest_h;  // height-limited
    out_w = width * dest_h / height;
  }
  out_w &= ~1;
  out_h &= ~1;
  if (out_w < 2)
    out_w = 2;
  if (out_h < 2)
    out_h = 2;
  int shift = 0;
  while (shift < kMaxScaleShift && (width >> (shift + 1)) >= out_w &&
         (height >> (shift + 1)) >= out_h) {
    ++shift;
  }
  Fit result;
  result.shift = shift;
  result.src_w = (width >> shift) & ~1;
  result.src_h = (height >> shift) & ~1;
  // A tiny or odd frame can round below the minimum size; never draw more than was decoded.
  result.out_w = out_w < result.src_w ? out_w : result.src_w;
  result.out_h = out_h < result.src_h ? out_h : result.src_h;
  result.x = (dest.x1 + (dest_w > result.out_w ? (dest_w - result.out_w) / 2 : 0)) & ~1;
  result.y = (dest.y1 + (dest_h > result.out_h ? (dest_h - result.out_h) / 2 : 0)) & ~1;
  return result;
}

}  // namespace camera_layout
