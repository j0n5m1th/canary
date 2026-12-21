#include "camera/camera_jpeg.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// GCC and Clang have the __atomic_* builtins and predefine their memory-order
// constants; MSVC (the host tests' other compiler) has neither. The host tests
// are single-threaded, so plain accesses through the volatile pointer are
// enough; the constants are GCC's values. The firmware is GCC-built and never
// takes this path.
#ifndef __ATOMIC_ACQUIRE
#define __ATOMIC_RELAXED 0
#define __ATOMIC_ACQUIRE 2
#define __ATOMIC_RELEASE 3
#define __ATOMIC_ACQ_REL 4
#define __ATOMIC_SEQ_CST 5
#define __atomic_store_n(ptr, val, order) (*(ptr) = (val))
#define __atomic_load_n(ptr, order) (*(ptr))
#endif

// JPEGDEC is written for Arduino; __LINUX__ selects its plain-libc include
// path and compiles in its C API (JPEG_openRAM() and friends). Nothing else
// in it is Linux-specific that this file uses.
#define __LINUX__ 1
// Cortex-M33 handles unaligned 32-bit loads from SRAM; JPEGDEC only turns
// its unaligned fast paths on for the CPUs it recognizes by name.
#define ALLOWS_UNALIGNED
// No SIMD paths: JPEGDEC has none for the Cortex-M33 anyway, and this keeps a
// host build (tests/camera/test_camera_jpeg.c) on the same scalar code the
// board runs rather than its x86 SSE path.
#define NO_SIMD
#include "JPEGDEC.h"
// JPEGDEC's header turns HAS_NEON on for any AArch64 host even with NO_SIMD, while its decoder source then
// skips the NEON intrinsics header, so an AArch64 host build (a Linux ARM64 CI runner) fails to compile.
// Keep the scalar code on every host.
#undef HAS_NEON

// The per-pixel hot path runs from SRAM, not flash: from flash it thrashed
// the 16 KB XIP cache (misses went from ~15k/s to ~700k/s during a decode,
// slowing core0 down too). These redeclarations, before the definitions in
// jpeg.inl, give each one a .time_critical section, which the SDK's linker
// script places in RAM. The whole decoder is ~44 KB; these are the ~26 KB of
// it that run for every frame of the color formats a camera sends (4:2:0 and
// 4:2:2): the per-MCU decode and color conversion, and the header parser,
// which rebuilds the Huffman tables for each frame. 4:4:4 and the
// dithered/grayscale outputs stay in flash.
// (A no-op off-target, so this file also builds on a host.)
#if defined(__arm__) && defined(__GNUC__)
#define CAMERA_JPEG_RAM(name) __attribute__((section(".time_critical.jpeg." #name)))
#else
#define CAMERA_JPEG_RAM(name)
#endif
static int DecodeJPEG(JPEGIMAGE *pImage) CAMERA_JPEG_RAM(DecodeJPEG);
static void JPEGGetMoreData(JPEGIMAGE *pPage) CAMERA_JPEG_RAM(JPEGGetMoreData);
static int JPEGDecodeMCU(JPEGIMAGE *pJPEG, int iMCU, int *iDCPredictor)
    CAMERA_JPEG_RAM(JPEGDecodeMCU);
static void JPEGIDCT(JPEGIMAGE *pJPEG, int iMCUOffset, int iQuantTable) CAMERA_JPEG_RAM(JPEGIDCT);
static void JPEGPixelLE(uint16_t *pDest, int iY, int iCb, int iCr) CAMERA_JPEG_RAM(JPEGPixelLE);
static void JPEGPixel2LE(uint16_t *pDest, int iY1, int iY2, int iCb, int iCr)
    CAMERA_JPEG_RAM(JPEGPixel2LE);
static void JPEGPutMCU22(JPEGIMAGE *pJPEG, int x, int iPitch) CAMERA_JPEG_RAM(JPEGPutMCU22);
static void JPEGPutMCU21(JPEGIMAGE *pJPEG, int x, int iPitch) CAMERA_JPEG_RAM(JPEGPutMCU21);
static int JPEGParseInfo(JPEGIMAGE *pPage, int bExtractThumb) CAMERA_JPEG_RAM(JPEGParseInfo);

// jpeg.inl's alignment fixups cast buffer pointers through (int)(int64_t),
// which GCC warns about on this 32-bit target (-Wpointer-to-int-cast). The
// truncation is harmless here -- the buffers live in the low 4 GiB of the
// RP2350's map -- and the file is fetched third-party code (JPEGDEC), so
// silence the warning around the include instead of editing the vendor copy. The same goes for
// the project's -Wall -Wextra, which this vendor code does not pass (unused helpers, shifts).
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpointer-to-int-cast"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wshift-negative-value"
#endif
#include "jpeg.inl"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// Core1 only reads this. Core0 writes it only while the stream is closed: set by
// camera_stream_reserve(), cleared by camera_stream_release() when it found core1 idle (the slot
// lock orders both).
static JPEGIMAGE *volatile s_workspace;

typedef struct {
  char pad;
  JPEGIMAGE image;
} WorkspaceAlign;

size_t camera_jpeg_workspace_size(void) {
  return sizeof(JPEGIMAGE);
}

bool camera_jpeg_set_workspace(void *mem, size_t size) {
  const bool usable = mem != NULL && size >= sizeof(JPEGIMAGE) &&
                      (uintptr_t)mem % offsetof(WorkspaceAlign, image) == 0;
  __atomic_store_n(&s_workspace, usable ? (JPEGIMAGE *)mem : NULL, __ATOMIC_RELEASE);
  return usable;
}

// Pre-validation of untrusted bytes before JPEGDEC sees them (the pass later
// hardening checks extend). Walks the marker segments up to the first SOS and
// accepts only a baseline frame (SOF0). JPEGDEC also parses progressive
// (SOF2) and its progressive MCU decoder indexes a 64-entry coefficient block
// by a bitstream-controlled scan end (up to 255): an out-of-bounds write.
// Every SOF other than SOF0 (C1-C3, C5-C7, C9-CB, CD-CF) is rejected. Every
// read is bounds-checked against `size`; any malformed segment rejects.
// JPEGDEC trusts the segment lengths of the tables it parses (its DQT loop
// wraps a uint16 and runs off the buffer, its DHT loop ignores bad table ids
// and does `1 << id`, its SOS table selectors index arrays), and it parses
// each header inside a 2 KB window, so DQT/DHT/SOS must be exactly consistent
// and short. An EXIF APP1 makes it index its buffer by an attacker-chosen
// TIFF offset, and a camera's MJPEG has none, so that is rejected too.
//
// Frame dimensions are untrusted too: JPEGDEC's MCU loop only stops on a Huffman
// error, and past the end of the data the bit reader keeps consuming whatever
// follows the payload, so a 65535x65535 header over a tiny payload could keep
// core1 busy for ~67M MCUs. Cap each side at CAMERA_JPEG_MAX_DIMENSION (the
// largest camera the Camera page is meant for is a 1280x800 OV9281; 1920 leaves
// headroom) and require at least one bit of payload per 8x8 luma block: every
// block costs a DC code plus an end-of-block code (>= 2 bits), so a real frame,
// even a flat color one, is far above this bound.
#define CAMERA_JPEG_MAX_DIMENSION 1920u

bool camera_jpeg_prevalidate(const uint8_t *data, size_t size) {
  if (data == NULL || size < 4 || data[0] != 0xFF || data[1] != 0xD8) {
    return false;
  }
  size_t pos = 2;
  bool saw_sof0 = false;
  unsigned nf = 0;
  uint8_t ids[3];
  while (pos + 2 <= size) {
    if (data[pos] != 0xFF) {
      return false;  // not at a marker
    }
    const uint8_t marker = data[pos + 1];
    if (marker == 0xFF) {
      pos++;  // fill byte
      continue;
    }
    pos += 2;
    if (marker == 0x00 || marker == 0x01 || marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7)) {
      continue;  // stuffing / standalone markers carry no length
    }
    if (marker == 0xD9) {
      return false;  // EOI before any scan
    }
    if (marker >= 0xC1 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) {
      return false;  // extended, progressive, lossless, arithmetic, hierarchical
    }
    if (pos + 2 > size) {
      return false;
    }
    const size_t length = ((size_t)data[pos] << 8) | data[pos + 1];
    if (length < 2 || length > size - pos) {
      return false;
    }
    const uint8_t *seg = data + pos + 2;  // segment payload
    const uint8_t *p = seg;
    const uint8_t *const end = data + pos + length;
    if (marker == 0xE1 && length >= 8 && memcmp(seg, "Exif", 4) == 0) {
      return false;
    }
    if ((marker == 0xDB || marker == 0xC4 || marker == 0xDA) && length > 1000) {
      return false;
    }
    if (marker == 0xDB) {
      // Tables of 1 + 64 (8-bit) or 1 + 128 (16-bit) bytes, Tq 0-3, exactly.
      while (p < end) {
        const unsigned pq = *p >> 4;
        if (pq > 1 || (*p & 15) > 3 || (size_t)(end - p) < 1 + 64u * (pq + 1)) {
          return false;
        }
        p += 1 + 64u * (pq + 1);
      }
    } else if (marker == 0xC4) {
      // Tables of 17 + sum(16 counts) bytes: Tc 0/1, Th 0-3, 1-256 codes, exactly.
      while (p < end) {
        unsigned total = 0;
        if ((*p & 0xEC) != 0 || end - p < 17) {
          return false;
        }
        for (int i = 1; i <= 16; i++) {
          total += p[i];
        }
        if (total == 0 || total > 256 || (size_t)(end - p) < 17 + total) {
          return false;
        }
        p += 17 + total;
      }
    } else if (marker == 0xDD) {
      if (length != 4) {
        return false;
      }
    } else if (marker == 0xC0) {
      // Frame header: length(2) precision(1) height(2) width(2) Nf(1), then
      // 3 bytes per component. JPEGDEC copies Nf entries into JPCI[4] without
      // a bound, so Nf must be 1 or 3 and the segment must match it exactly.
      if (length < 8) {
        return false;
      }
      const uint8_t *sof = seg;
      nf = sof[5];
      if (sof[0] != 8 || (nf != 1 && nf != 3) || length != 8 + 3 * nf) {
        return false;
      }
      const unsigned frame_h = ((unsigned)sof[1] << 8) | sof[2];
      const unsigned frame_w = ((unsigned)sof[3] << 8) | sof[4];
      if (frame_h == 0 || frame_w == 0 || frame_h > CAMERA_JPEG_MAX_DIMENSION ||
          frame_w > CAMERA_JPEG_MAX_DIMENSION) {
        return false;  // zero or absurd height or width
      }
      if ((uint64_t)size * 8 < (uint64_t)((frame_w + 7) / 8) * ((frame_h + 7) / 8)) {
        return false;  // too little data for that many blocks
      }
      for (unsigned i = 0; i < nf; i++) {
        ids[i] = sof[6 + 3 * i];
      }
      saw_sof0 = true;
    } else if (marker == 0xDA) {
      // Ns, then (component id, Td/Ta) per component, then Ss, Se, Ah/Al.
      if (!saw_sof0 || length != 6 + 2 * nf || seg[0] != nf) {
        return false;
      }
      for (unsigned i = 0; i < nf; i++) {
        const uint8_t sel = seg[2 + 2 * i];
        if (ids[i] != seg[1 + 2 * i] || (sel & 0xCC) != 0) {
          return false;  // components in SOF order, table selectors 0-3
        }
      }
      return true;  // entropy-coded data follows; no more headers to walk
    }
    pos += length;
  }
  return false;
}

typedef struct {
  camera_jpeg_block_fn fn;
  void *user;
  bool aborted;
} DrawContext;

static int draw_trampoline(JPEGDRAW *draw) CAMERA_JPEG_RAM(draw);
static int draw_trampoline(JPEGDRAW *draw) {
  DrawContext *context = (DrawContext *)draw->pUser;
  camera_jpeg_block_t block;
  block.x = draw->x;
  block.y = draw->y;
  block.width = draw->iWidthUsed > 0 ? draw->iWidthUsed : draw->iWidth;
  block.height = draw->iHeight;
  block.pitch = draw->iWidth;
  block.pixels = draw->pPixels;
  if (!context->fn(&block, context->user)) {
    context->aborted = true;  // JPEGDEC stops, but still reports success
    return 0;
  }
  return 1;
}

static void fill_info(const JPEGIMAGE *image, camera_jpeg_info_t *info, int scale_shift) {
  info->width = image->iWidth;
  info->height = image->iHeight;
  info->out_width = image->iWidth >> scale_shift;
  info->out_height = image->iHeight >> scale_shift;
  info->subsample = image->ucSubSample;
}

bool camera_jpeg_decode(const uint8_t *data, size_t size, camera_jpeg_scale_fn scale,
                        camera_jpeg_block_fn block, void *user, camera_jpeg_info_t *info) {
  static const int kScaleOptions[4] = {0, JPEG_SCALE_HALF, JPEG_SCALE_QUARTER, JPEG_SCALE_EIGHTH};
  JPEGIMAGE *const image = __atomic_load_n(&s_workspace, __ATOMIC_ACQUIRE);
  if (image == NULL || !camera_jpeg_prevalidate(data, size)) {
    return false;
  }
  if (!JPEG_openRAM(image, (uint8_t *)data, (int)size, draw_trampoline)) {
    return false;
  }
  camera_jpeg_info_t parsed;
  fill_info(image, &parsed, 0);
  const int scale_shift = scale(&parsed, user);
  fill_info(image, &parsed, scale_shift < 0 ? 0 : scale_shift);
  if (info != NULL) {
    *info = parsed;
  }
  if (scale_shift < 0 || scale_shift > 3) {
    JPEG_close(image);
    return false;
  }
  DrawContext context = {block, user, false};
  image->pUser = &context;
  JPEG_setPixelType(image, RGB565_LITTLE_ENDIAN);
  const int ok = JPEG_decode(image, 0, 0, kScaleOptions[scale_shift]);
  JPEG_close(image);
  return ok != 0 && !context.aborted;
}
