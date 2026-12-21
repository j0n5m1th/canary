// What the pinned JPEGDEC refuses by itself, with camera_jpeg_prevalidate() out of the way.
//
// camera_jpeg_decode() screens every frame before JPEGDEC sees it, so the decoder's own bounds
// checks are a second line. These cases feed JPEGDEC directly (its own copy of jpeg.inl, compiled
// into this test) and fail if cmake/pins.cmake goes back to a source without the check. The
// frame-header case is from the upstream commit "Added check for invalid number of color
// components": the pre-fix parser copied Nf entries into JPCI[4] unchecked.

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// Same configuration as camera_jpeg.c, so the same scalar code is what runs.
#define __LINUX__ 1
#define ALLOWS_UNALIGNED
#define NO_SIMD
#include "JPEGDEC.h"
// JPEGDEC's header turns HAS_NEON on for any AArch64 host even with NO_SIMD, while its decoder source then
// skips the NEON intrinsics header, so an AArch64 host build (a Linux ARM64 CI runner) fails to compile.
// Keep the scalar code on every host.
#undef HAS_NEON
#include "jpeg.inl"
#include "unity.h"

static JPEGIMAGE *s_image;

void setUp(void) {
  s_image = (JPEGIMAGE *)malloc(sizeof(JPEGIMAGE));
  TEST_ASSERT_NOT_NULL(s_image);
}

void tearDown(void) {
  free(s_image);
  s_image = NULL;
}

static int draw_nothing(JPEGDRAW *draw) {
  (void)draw;
  return 1;
}

// SOI, then one SOF0 declaring `nf` components (all written out, `nf` of them), then padding so
// the parser has bytes to run into if it does not stop at the header.
static size_t craft_sof0(uint8_t *out, uint8_t nf) {
  size_t n = 0;
  const unsigned len = 8u + 3u * nf;
  out[n++] = 0xFF;
  out[n++] = 0xD8;
  out[n++] = 0xFF;
  out[n++] = 0xC0;
  out[n++] = (uint8_t)(len >> 8);
  out[n++] = (uint8_t)len;
  out[n++] = 8;  // precision
  out[n++] = 0;  // height 16
  out[n++] = 16;
  out[n++] = 0;  // width 16
  out[n++] = 16;
  out[n++] = nf;
  for (unsigned i = 0; i < nf; i++) {
    out[n++] = (uint8_t)(i + 1);  // component id
    out[n++] = 0x11;              // sampling
    out[n++] = 0;                 // quantization table
  }
  memset(out + n, 0, 300);  // JPEGDEC refuses a file under 256 bytes outright
  return n + 300;
}

static void test_a_frame_header_with_too_many_or_no_components_is_refused(void) {
  static const uint8_t kBad[] = {0, 5, 9, 200, 255};
  for (size_t i = 0; i < sizeof(kBad); i++) {
    // craft_sof0() writes the 12-byte header, 3 bytes for each of up to 255 components, and 300 bytes of
    // padding.
    uint8_t frame[12 + 3 * 255 + 300];
    const size_t size = craft_sof0(frame, kBad[i]);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, JPEG_openRAM(s_image, frame, (int)size, draw_nothing),
                                  "frame header opened");
    TEST_ASSERT_EQUAL_INT_MESSAGE(JPEG_DECODE_ERROR, JPEG_getLastError(s_image), "wrong error");
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_frame_header_with_too_many_or_no_components_is_refused);
  return UNITY_END();
}
