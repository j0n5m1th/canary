#pragma once

// Pure, hardware-free resampling for the camera picture: the decoder hands core1 blocks of
// the frame downscaled by 1/1, 1/2 or 1/4 (camera_layout::Fit::shift); this maps each block
// to its place in the drawn picture (camera_layout::Fit::out_w x out_h, a further downscale
// by at most 2x in the common case) and shrinks its pixels there. Host-tested
// (tests/camera/test_camera_layout.cpp); used by camera_stream.cpp's draw_block() on core1.
//
// Nearest-neighbor, because it runs per pixel on every frame (~100k pixels, ~20 fps) on the
// block-callback path and its cost is a load and a store per output pixel with no
// multiplies. The picture is somewhat coarser than a filtered resample would be; at a ratio
// of 0.95 (the common 320x240 -> 304x228 case) that is one source column or row dropped in
// every twenty.
//
// Blocks must tile the picture with no gap or overlap, and the panel needs every window's
// origin and size even. Both follow from one rule: every block edge, in decoded pixels, maps
// through the same boundary function edge() (rounded down to even), so two neighboring
// blocks share the edge they meet at, and the last edge is exactly out_w / out_h.

#include <cstdint>

#include "camera/camera_layout.h"

#if defined(__GNUC__)
#define CAMERA_SCALE_INLINE inline __attribute__((always_inline))
#else
#define CAMERA_SCALE_INLINE inline
#endif

namespace camera_scale {

// Where decoded coordinate `i` (0..src) lands in a picture `dst` wide: floor(i * dst / src),
// rounded down to even. edge(0) = 0 and edge(src) = dst, both even.
CAMERA_SCALE_INLINE int32_t edge(int32_t i, int32_t src, int32_t dst) {
  return (int32_t)(((uint32_t)i * (uint32_t)dst / (uint32_t)src) & ~1u);
}

// A decoded block, and where it lands in the drawn picture.
struct BlockMap {
  int32_t src_w;  // the block's own size in decoded pixels (clipped to the picture)
  int32_t src_h;
  int32_t x;  // its place in the drawn picture, relative to the picture's top-left; even
  int32_t y;
  int32_t w;  // its size there, even, <= src_w x src_h
  int32_t h;
};

// Maps the decoded block at (bx, by) of size bw x bh (as JPEGDEC reports it: the true size
// at the right/bottom edge, MCU-sized elsewhere, so always even apart from the clip below).
// False when it contributes no pixel: it is outside the picture, or the ratio is so small
// that the block rounds away (a block of 2 pixels at 0.3). Skipping it leaves no gap, as its
// neighbors' shared edges already meet.
CAMERA_SCALE_INLINE bool map_block(const camera_layout::Fit &fit, int32_t bx, int32_t by,
                                   int32_t bw, int32_t bh, BlockMap *out) {
  const int32_t x1 = bx + bw < fit.src_w ? bx + bw : fit.src_w;
  const int32_t y1 = by + bh < fit.src_h ? by + bh : fit.src_h;
  if (bx < 0 || by < 0 || x1 <= bx || y1 <= by) {
    return false;
  }
  out->src_w = x1 - bx;
  out->src_h = y1 - by;
  out->x = edge(bx, fit.src_w, fit.out_w);
  out->y = edge(by, fit.src_h, fit.out_h);
  out->w = edge(x1, fit.src_w, fit.out_w) - out->x;
  out->h = edge(y1, fit.src_h, fit.out_h) - out->y;
  // With even block edges and a ratio <= 1 the mapped size never exceeds the source's; the
  // in-place resample below relies on it, so refuse the impossible rather than corrupt.
  return out->w > 0 && out->h > 0 && out->w <= out->src_w && out->h <= out->src_h;
}

// Shrinks the src_w x src_h pixels at `src` (row pitch src_pitch) to w x h pixels at `dst`
// (row pitch dst_pitch), each output pixel the source pixel at the middle of its cell.
// `dst` may BE `src` with dst_pitch <= src_pitch: output pixel (r, c) is written at
// r*dst_pitch + c, which is never past where it is read from (row >= r, column >= c, and the
// reads move forward strictly), so no pixel is overwritten before it is read. That lets core1
// shrink the decoder's own block buffer in place and blit it, with no scratch RAM.
// Requires 0 < w <= src_w and 0 < h <= src_h (map_block() guarantees it).
CAMERA_SCALE_INLINE void resample(uint16_t *dst, int32_t dst_pitch, int32_t w, int32_t h,
                                  const uint16_t *src, int32_t src_pitch, int32_t src_w,
                                  int32_t src_h) {
  const uint32_t x_step = ((uint32_t)src_w << 16) / (uint32_t)w;
  const uint32_t y_step = ((uint32_t)src_h << 16) / (uint32_t)h;
  uint32_t y_acc = y_step >> 1;
  for (int32_t r = 0; r < h; ++r) {
    const uint16_t *row = src + (size_t)(y_acc >> 16) * (size_t)src_pitch;
    y_acc += y_step;
    uint16_t *out = dst + (size_t)r * (size_t)dst_pitch;
    uint32_t x_acc = x_step >> 1;
    for (int32_t c = 0; c < w; ++c) {
      out[c] = row[x_acc >> 16];
      x_acc += x_step;
    }
  }
}

// The source column / row (within a block of src_w / src_h) that output column / row `i` of
// a w / h wide block takes, as resample() computes it. For tests and callers that want the
// mapping without the pixels.
CAMERA_SCALE_INLINE int32_t source_index(int32_t i, int32_t n, int32_t src_n) {
  const uint32_t step = ((uint32_t)src_n << 16) / (uint32_t)n;
  return (int32_t)(((step >> 1) + (uint32_t)i * step) >> 16);
}

}  // namespace camera_scale
