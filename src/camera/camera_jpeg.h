#pragma once

// Baseline-JPEG decode for the camera stream, wrapping bitbank2's JPEGDEC
// (fetched by CMakeLists.txt, Apache-2.0). A thin C interface so nothing
// else has to include JPEGDEC's own header, which drags in Arduino.h unless
// a host-OS macro is defined first.
//
// Not reentrant: the decoder state (~17.5 KB) is one caller-supplied workspace, used by
// whichever core calls this -- core1 in the firmware. With none set, decoding fails.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One decoded block of native-endian RGB565 pixels, handed to the caller
// as the decoder produces it (up to 2048 pixels: one or more MCU rows'
// worth of MCUs). Row r of the block starts at pixels + r * pitch; only the
// first `width` columns are image content (the rest is MCU padding at the
// right edge). `pixels` is the decoder's own block buffer: the callback may
// modify it (the camera shrinks it in place before blitting), because the
// decoder refills it for the next block without reading it again.
typedef struct {
  int x;
  int y;
  int width;
  int height;
  int pitch;
  uint16_t *pixels;
} camera_jpeg_block_t;

// Return false to abort the decode.
typedef bool (*camera_jpeg_block_fn)(const camera_jpeg_block_t *block, void *user);

typedef struct {
  int width;  // source image size
  int height;
  int out_width;  // after scaling
  int out_height;
  int subsample;  // JPEGDEC's ucSubSample (0x22 = 4:2:0, 0x21 = 4:2:2, 0x11 = 4:4:4, 0 = gray)
} camera_jpeg_info_t;

// Picks the decode-time downscale (0..3 = 1/1..1/8) once the header is
// parsed; `info`'s out_width/out_height aren't filled in yet. Return -1 to
// skip the frame.
typedef int (*camera_jpeg_scale_fn)(const camera_jpeg_info_t *info, void *user);

// Bounds-safe scan of the JPEG's marker segments, run by camera_jpeg_decode()
// before the decoder sees the bytes. False unless the header is well formed
// and the frame is baseline (SOF0); progressive/extended/lossless are refused.
bool camera_jpeg_prevalidate(const uint8_t *data, size_t size);

// The decoder's working memory, which the caller owns (the camera page takes it from LVGL's pool
// while it is up). camera_jpeg_workspace_size() bytes; false and no workspace if `mem` is null,
// too small or misaligned. Pass null to clear. Never while a decode may be running.
size_t camera_jpeg_workspace_size(void);
bool camera_jpeg_set_workspace(void *mem, size_t size);

// Decodes `data` (a complete JPEG), parsing its header once: `scale`
// chooses the downscale from it, then `block` receives the pixels. Returns
// false on a parse/decode error, a skipped frame, no workspace, or if `block` aborted.
// `info` (optional) is filled in once the header is parsed, even on a later
// decode error.
bool camera_jpeg_decode(const uint8_t *data, size_t size, camera_jpeg_scale_fn scale,
                        camera_jpeg_block_fn block, void *user, camera_jpeg_info_t *info);

#ifdef __cplusplus
}
#endif
