// JPEG decode through src/camera/camera_jpeg.c (the real JPEGDEC, built for
// the host). The scaled modes are the point: the camera page decodes big
// frames at 1/2 or 1/4, and those are the modes a decoder is most likely
// to get wrong (TJpgDec produces garbage in them). So every scale is
// checked for exact block tiling and for correct colors, in both
// subsamplings a camera sends.
//
// BEHAVIOR: CAM-DISP-001 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include <stdlib.h>
#include <string.h>

#include "camera/camera_jpeg.h"
#include "flat_jpeg.h"
#include "red_blue_jpegs.h"
#include "unity.h"

// The decoder's working memory is the caller's, as the camera page gives it from LVGL's pool.
static void *s_workspace;

void setUp(void) {
  s_workspace = malloc(camera_jpeg_workspace_size());
  TEST_ASSERT_NOT_NULL(s_workspace);
  TEST_ASSERT_TRUE(camera_jpeg_set_workspace(s_workspace, camera_jpeg_workspace_size()));
}

void tearDown(void) {
  camera_jpeg_set_workspace(NULL, 0);
  free(s_workspace);
  s_workspace = NULL;
}

#define SRC_W 64
#define SRC_H 32

typedef struct {
  int scale_shift;            // what the scale callback answers
  int covered[SRC_H][SRC_W];  // how many blocks wrote each output pixel
  uint16_t pixels[SRC_H][SRC_W];
  int blocks;
  int stop_after;           // abort once this many blocks were seen (0 = never)
  camera_jpeg_info_t seen;  // what the scale callback was shown
} capture_t;

static int pick_scale(const camera_jpeg_info_t *info, void *user) {
  capture_t *c = (capture_t *)user;
  c->seen = *info;
  return c->scale_shift;
}

static bool capture_block(const camera_jpeg_block_t *block, void *user) {
  capture_t *c = (capture_t *)user;
  ++c->blocks;
  TEST_ASSERT_TRUE(block->width <= block->pitch);
  for (int r = 0; r < block->height; ++r) {
    for (int col = 0; col < block->width; ++col) {
      const int x = block->x + col;
      const int y = block->y + r;
      if (x < SRC_W && y < SRC_H) {
        ++c->covered[y][x];
        c->pixels[y][x] = block->pixels[r * block->pitch + col];
      }
    }
  }
  return c->stop_after == 0 || c->blocks < c->stop_after;
}

static capture_t *decode(const uint8_t *data, size_t size, int scale_shift, bool *ok,
                         camera_jpeg_info_t *info) {
  capture_t *c = (capture_t *)calloc(1, sizeof(capture_t));
  c->scale_shift = scale_shift;
  *ok = camera_jpeg_decode(data, size, pick_scale, capture_block, c, info);
  return c;
}

// RGB565 channels scaled back to 0..255.
static void unpack(uint16_t px, int *r, int *g, int *b) {
  *r = ((px >> 11) & 31) * 255 / 31;
  *g = ((px >> 5) & 63) * 255 / 63;
  *b = (px & 31) * 255 / 31;
}

static void check_scale(const uint8_t *data, size_t size, int shift, int subsample) {
  bool ok = false;
  camera_jpeg_info_t info;
  capture_t *c = decode(data, size, shift, &ok, &info);
  const int w = SRC_W >> shift;
  const int h = SRC_H >> shift;
  TEST_ASSERT_TRUE(ok);
  TEST_ASSERT_EQUAL_INT(SRC_W, c->seen.width);
  TEST_ASSERT_EQUAL_INT(SRC_H, c->seen.height);
  TEST_ASSERT_EQUAL_INT(subsample, info.subsample);
  TEST_ASSERT_EQUAL_INT(w, info.out_width);
  TEST_ASSERT_EQUAL_INT(h, info.out_height);
  // Every output pixel written exactly once, nothing outside the output.
  for (int y = 0; y < SRC_H; ++y) {
    for (int x = 0; x < SRC_W; ++x) {
      TEST_ASSERT_EQUAL_INT_MESSAGE((x < w && y < h) ? 1 : 0, c->covered[y][x], "block tiling");
    }
  }
  // Colors: sample away from the red/blue edge (chroma bleeds a few pixels
  // across it at 4:2:x, as it does in any decoder).
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      if (abs(x - w / 2) < 3) {
        continue;
      }
      int r, g, b;
      unpack(c->pixels[y][x], &r, &g, &b);
      if (x < w / 2) {
        TEST_ASSERT_TRUE_MESSAGE(r > 220 && g < 40 && b < 40, "left half should be red");
      } else {
        TEST_ASSERT_TRUE_MESSAGE(b > 220 && r < 40 && g < 40, "right half should be blue");
      }
    }
  }
  free(c);
}

static void test_420_every_scale(void) {
  for (int shift = 0; shift <= 2; ++shift) {
    check_scale(kRedBlue420, sizeof(kRedBlue420), shift, 0x22);
  }
}

static void test_422_every_scale(void) {
  for (int shift = 0; shift <= 2; ++shift) {
    check_scale(kRedBlue422, sizeof(kRedBlue422), shift, 0x21);
  }
}

static void test_scale_callback_can_skip_a_frame(void) {
  bool ok = true;
  camera_jpeg_info_t info;
  capture_t *c = decode(kRedBlue420, sizeof(kRedBlue420), -1, &ok, &info);
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_EQUAL_INT(0, c->blocks);
  TEST_ASSERT_EQUAL_INT(SRC_W, info.width);  // the header was still parsed
  free(c);
}

static void test_block_callback_can_abort(void) {
  capture_t *c = (capture_t *)calloc(1, sizeof(capture_t));
  c->stop_after = 1;
  const bool ok =
      camera_jpeg_decode(kRedBlue420, sizeof(kRedBlue420), pick_scale, capture_block, c, NULL);
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_EQUAL_INT(1, c->blocks);
  free(c);
}

static void test_not_a_jpeg_is_rejected(void) {
  static const uint8_t kGarbage[64] = {0x12, 0x34, 0x56};
  bool ok = true;
  camera_jpeg_info_t info;
  capture_t *c = decode(kGarbage, sizeof(kGarbage), 0, &ok, &info);
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_EQUAL_INT(0, c->blocks);
  free(c);
}

// A frame cut short (a dropped tail) must not crash or read past the
// buffer; whatever it returns, it returns.
static void test_truncated_frame_is_survivable(void) {
  for (size_t len = 2; len < sizeof(kRedBlue420); len += 7) {
    uint8_t *copy = (uint8_t *)malloc(len);
    memcpy(copy, kRedBlue420, len);
    bool ok;
    camera_jpeg_info_t info;
    free(decode(copy, len, 1, &ok, &info));
    free(copy);
  }
}

// Minimal header-only JPEG with the given SOF marker byte, then SOS.
static size_t craft(uint8_t *out, uint8_t sof) {
  size_t n = 0;
  out[n++] = 0xFF;
  out[n++] = 0xD8;
  const uint8_t sof_seg[] = {0xFF, sof, 0x00, 0x0B, 8, 0x00, 0x10, 0x00, 0x10, 1, 1, 0x11, 0};
  memcpy(out + n, sof_seg, sizeof(sof_seg));
  n += sizeof(sof_seg);
  const uint8_t sos[] = {0xFF, 0xDA, 0x00, 0x08, 1, 1, 0x00, 0, 63, 0, 0x12, 0x34};
  memcpy(out + n, sos, sizeof(sos));
  n += sizeof(sos);
  return n;
}

static void test_non_baseline_frames_are_rejected(void) {
  uint8_t buf[64];
  static const uint8_t kSofs[] = {0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7,
                                  0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF};
  for (size_t i = 0; i < sizeof(kSofs); i++) {
    size_t n = craft(buf, kSofs[i]);
    TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, n));
    bool ok = true;
    camera_jpeg_info_t info;
    capture_t *c = decode(buf, n, 0, &ok, &info);
    TEST_ASSERT_FALSE(ok);
    TEST_ASSERT_EQUAL_INT(0, c->blocks);
    free(c);
  }
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, craft(buf, 0xC0)));
}

static void test_prevalidate_is_bounds_safe(void) {
  uint8_t buf[64];
  size_t n = craft(buf, 0xC0);
  for (size_t len = 0; len < n - 3; len++) {               // last 3 bytes are scan data
    TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, len));  // cut inside the headers
  }
  buf[4] = 0xFF;
  buf[5] = 0xFF;  // absurd segment length
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, n));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(NULL, 0));
}

// Keeps fakes/fake_camera_stream.cpp's stand-in size (what the page budget tests charge) honest.
static void test_the_workspace_is_no_bigger_than_the_figure_the_page_tests_charge(void) {
  TEST_ASSERT_LESS_OR_EQUAL_size_t(18 * 1024, camera_jpeg_workspace_size());
}

static void test_decode_without_a_workspace_fails_cleanly(void) {
  camera_jpeg_set_workspace(NULL, 0);
  bool ok = true;
  camera_jpeg_info_t info;
  memset(&info, 0x5A, sizeof(info));
  capture_t *c = decode(kRedBlue420, sizeof(kRedBlue420), 0, &ok, &info);
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, c->blocks, "a block was drawn with no workspace");
  free(c);
}

static void test_a_too_small_or_misaligned_workspace_is_refused(void) {
  const size_t size = camera_jpeg_workspace_size();
  TEST_ASSERT_FALSE(camera_jpeg_set_workspace(s_workspace, size - 1));
  TEST_ASSERT_FALSE(camera_jpeg_set_workspace((char *)s_workspace + 1, size));
  bool ok = true;
  capture_t *c = decode(kRedBlue420, sizeof(kRedBlue420), 0, &ok, NULL);
  TEST_ASSERT_FALSE_MESSAGE(ok, "a refused workspace was used anyway");
  free(c);
  TEST_ASSERT_TRUE(camera_jpeg_set_workspace(s_workspace, size));
  c = decode(kRedBlue420, sizeof(kRedBlue420), 0, &ok, NULL);
  TEST_ASSERT_TRUE(ok);
  free(c);
}

static void test_baseline_fixtures_pass_prevalidation(void) {
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(kRedBlue420, sizeof(kRedBlue420)));
}

// SOF0 with a chosen component count and declared segment length; the
// component bytes are always written for `nf` (capped) components.
static size_t craft_sof0(uint8_t *out, uint8_t nf, uint16_t seg_len, uint16_t h, uint16_t w) {
  size_t n = 0;
  out[n++] = 0xFF;
  out[n++] = 0xD8;
  out[n++] = 0xFF;
  out[n++] = 0xC0;
  out[n++] = (uint8_t)(seg_len >> 8);
  out[n++] = (uint8_t)seg_len;
  out[n++] = 8;
  out[n++] = (uint8_t)(h >> 8);
  out[n++] = (uint8_t)h;
  out[n++] = (uint8_t)(w >> 8);
  out[n++] = (uint8_t)w;
  out[n++] = nf;
  for (unsigned i = 0; i < (nf > 40 ? 40u : nf); i++) {
    out[n++] = (uint8_t)(i + 1);
    out[n++] = 0x11;
    out[n++] = 0;
  }
  static const uint8_t sos1[] = {0xFF, 0xDA, 0x00, 0x08, 1, 1, 0x00, 0, 63, 0, 0x12, 0x34};
  static const uint8_t sos3[] = {0xFF, 0xDA, 0x00, 0x0C, 3,  1, 0x00, 2,
                                 0x00, 3,    0x00, 0,    63, 0, 0x12, 0x34};
  if (nf == 3) {
    memcpy(out + n, sos3, sizeof(sos3));
    n += sizeof(sos3);
  } else {
    memcpy(out + n, sos1, sizeof(sos1));
    n += sizeof(sos1);
  }
  return n;
}

static void test_sof_component_count_is_validated(void) {
  uint8_t buf[256];
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 1, 11, 16, 16)));
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 16, 16)));
  static const uint8_t kBad[] = {0, 2, 4, 255};
  for (size_t i = 0; i < sizeof(kBad); i++) {
    // Length consistent with the count, and length lying that it is fine.
    size_t n = craft_sof0(buf, kBad[i], (uint16_t)(8 + 3 * kBad[i]), 16, 16);
    TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, n));
    n = craft_sof0(buf, kBad[i], 17, 16, 16);
    TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, n));
    bool ok = true;
    camera_jpeg_info_t info;
    capture_t *c = decode(buf, n, 0, &ok, &info);
    TEST_ASSERT_FALSE(ok);
    free(c);
  }
  // Inconsistent length for a valid count.
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 11, 16, 16)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 1, 17, 16, 16)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 7, 16, 16)));
  // Zero dimensions.
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 0, 16)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 16, 0)));
}

// SOI, one crafted segment (marker + declared length + `body_len` bytes of
// `body`, which may be shorter than the length claims), baseline SOF0 with 3
// components, a 3-component SOS with `sos_ns`/`sos_len`, then scan bytes.
static size_t craft_segment(uint8_t *out, uint8_t marker, uint16_t seg_len, const uint8_t *body,
                            size_t body_len, uint8_t sos_ns, uint16_t sos_len) {
  size_t n = 0;
  out[n++] = 0xFF;
  out[n++] = 0xD8;
  out[n++] = 0xFF;
  out[n++] = marker;
  out[n++] = (uint8_t)(seg_len >> 8);
  out[n++] = (uint8_t)seg_len;
  if (body_len > 0) {
    memcpy(out + n, body, body_len);
    n += body_len;
  }
  static const uint8_t sof[] = {0xFF, 0xC0, 0, 17, 8,    0, 16, 0,    16, 3,
                                1,    0x22, 0, 2,  0x11, 1, 3,  0x11, 1};
  memcpy(out + n, sof, sizeof(sof));
  n += sizeof(sof);
  out[n++] = 0xFF;
  out[n++] = 0xDA;
  out[n++] = (uint8_t)(sos_len >> 8);
  out[n++] = (uint8_t)sos_len;
  out[n++] = sos_ns;
  static const uint8_t comps[] = {1, 0x00, 2, 0x11, 3, 0x11, 0, 63, 0, 0x12, 0x34};
  memcpy(out + n, comps, sizeof(comps));
  n += sizeof(comps);
  return n;
}

static void test_table_segment_lengths_are_validated(void) {
  uint8_t buf[1400], body[1100];
  memset(body, 1, sizeof(body));
  // A valid DQT (one 8-bit table, then one 16-bit table) and DHT pass.
  body[0] = 0x00;
  body[65] = 0x13;
  TEST_ASSERT_TRUE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 2 + 65 + 129, body, 65 + 129, 3, 12)));
  memset(body, 0, 17);
  body[0] = 0x10;
  body[1] = 2;
  body[2] = 1;  // AC table 0, 3 codes
  TEST_ASSERT_TRUE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 2 + 17 + 3, body, 20, 3, 12)));
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDD, 4, body, 2, 3, 12)));
  // DQT: length 4 (the usLen wrap case), not a multiple, 16-bit cut short,
  // Tq > 3, bad precision, body shorter than declared.
  memset(body, 1, sizeof(body));
  body[0] = 0x00;
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 4, body, 2, 3, 12)));
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 2 + 65 + 3, body, 68, 3, 12)));
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 2 + 65, body, 65, 3, 12)));
  body[0] = 0x10;
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 2 + 65, body, 65, 3, 12)));
  body[0] = 0x04;
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 2 + 65, body, 65, 3, 12)));
  body[0] = 0x20;
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 2 + 65, body, 65, 3, 12)));
  body[0] = 0x00;
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 1, body, 0, 3, 12)));
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDB, 0xFFFF, body, 65, 3, 12)));
  // DHT: ids > 7 / not Tc 0-1 Th 0-3, counts exceeding the length, no codes,
  // too many codes, a trailing partial table, length below one table.
  memset(body, 0, sizeof(body));
  body[1] = 3;
  static const uint8_t kBadIds[] = {0x04, 0x08, 0x14, 0x20, 0x40, 0x80, 0xFF};
  for (size_t i = 0; i < sizeof(kBadIds); i++) {
    body[0] = kBadIds[i];
    TEST_ASSERT_FALSE(
        camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 2 + 17 + 3, body, 20, 3, 12)));
  }
  body[0] = 0x00;
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 2 + 17 + 2, body, 19, 3, 12)));
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 2 + 17 + 4, body, 21, 3, 12)));
  body[1] = 0;
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 2 + 17, body, 17, 3, 12)));
  memset(body + 1, 255, 16);
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 2 + 17 + 255, body, 272, 3, 12)));
  body[1] = 3;
  memset(body + 2, 0, 15);
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 2 + 17 + 3 + 5, body, 25, 3, 12)));
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 2 + 10, body, 10, 3, 12)));
  TEST_ASSERT_FALSE(
      camera_jpeg_prevalidate(buf, craft_segment(buf, 0xC4, 1100, body, 1098, 3, 12)));
  // DRI: only length 4.
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDD, 3, body, 1, 3, 12)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xDD, 6, body, 4, 3, 12)));
  // SOS: Ns must match the frame's component count and the length.
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xFE, 2, body, 0, 1, 12)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xFE, 2, body, 0, 3, 10)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xFE, 2, body, 0, 3, 14)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xFE, 2, body, 0, 255, 12)));
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xFE, 2, body, 0, 3, 12)));
  // Truncated mid-table: every prefix of a DQT image is rejected.
  memset(body, 1, 65);
  body[0] = 0;
  size_t n = craft_segment(buf, 0xDB, 2 + 65, body, 65, 3, 12);
  for (size_t len = 0; len < n - 5; len++) {
    TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, len));
  }
  // EXIF APP1 (JPEGDEC indexes by its TIFF offsets) is refused; other APPn pass.
  memcpy(body, "Exif\0\0MM", 8);
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xE1, 2 + 8, body, 8, 3, 12)));
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, craft_segment(buf, 0xE0, 2 + 8, body, 8, 3, 12)));
}

// Untrusted dimensions: a huge frame over a tiny payload would keep the decoder
// looping, so absurd sizes and implausibly small payloads are rejected, while the
// largest supported frame and a real flat-color frame still pass.
static void test_dimensions_and_payload_size_are_bounded(void) {
  uint8_t buf[8192];
  memset(buf, 0, sizeof(buf));
  size_t n = craft_sof0(buf, 3, 17, 65535, 65535);
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, n));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 65535, 16)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 16, 65535)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 1921, 16)));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 16, 1921)));
  // Within the cap but far too little data: 1920x1080 needs 32400 blocks = 4050 bytes.
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 1080, 1920)));
  // Largest accepted size, once the payload is long enough for its block count.
  n = craft_sof0(buf, 3, 17, 1080, 1920);
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, n + 4100));
  TEST_ASSERT_FALSE(camera_jpeg_prevalidate(buf, n + 3900));
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(buf, craft_sof0(buf, 3, 17, 800, 1280) + 2000));
  // A real flat-color 640x480 frame passes and decodes.
  TEST_ASSERT_TRUE(camera_jpeg_prevalidate(kFlat640x480, sizeof(kFlat640x480)));
  bool ok = false;
  camera_jpeg_info_t info;
  capture_t *c = decode(kFlat640x480, sizeof(kFlat640x480), 2, &ok, &info);
  TEST_ASSERT_TRUE(ok);
  free(c);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_420_every_scale);
  RUN_TEST(test_422_every_scale);
  RUN_TEST(test_scale_callback_can_skip_a_frame);
  RUN_TEST(test_block_callback_can_abort);
  RUN_TEST(test_not_a_jpeg_is_rejected);
  RUN_TEST(test_truncated_frame_is_survivable);
  RUN_TEST(test_non_baseline_frames_are_rejected);
  RUN_TEST(test_prevalidate_is_bounds_safe);
  RUN_TEST(test_the_workspace_is_no_bigger_than_the_figure_the_page_tests_charge);
  RUN_TEST(test_decode_without_a_workspace_fails_cleanly);
  RUN_TEST(test_a_too_small_or_misaligned_workspace_is_refused);
  RUN_TEST(test_baseline_fixtures_pass_prevalidation);
  RUN_TEST(test_sof_component_count_is_validated);
  RUN_TEST(test_table_segment_lengths_are_validated);
  RUN_TEST(test_dimensions_and_payload_size_are_bounded);
  return UNITY_END();
}
