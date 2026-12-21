// MJPEG stream parsing (src/camera/mjpeg_stream.h): HTTP headers, then
// frames found by their SOI/EOI markers, fed in every chunk size so a
// marker split across two TCP segments is covered.
//
// BEHAVIOR: CAM-DISP-001 (see docs/internals/behavior.md; audited by
// scripts/check-behavior-links.py)

#include <stdio.h>
#include <string.h>

#include "camera/mjpeg_stream.h"
#include "unity.h"

void setUp(void) {}
void tearDown(void) {}

// Two fake "JPEGs": SOI, some bytes including a stuffed FF 00 and an FF D8
// that isn't at a frame start, then EOI.
static const uint8_t kFrameA[] = {0xFF, 0xD8, 0x01, 0xFF, 0x00, 0x02, 0xFF, 0xD8, 0x03, 0xFF, 0xD9};
static const uint8_t kFrameB[] = {0xFF, 0xD8, 0xAA, 0xBB, 0xFF, 0xD9};

// cscore-style response: headers, then parts with their own headers and a
// boundary line between them.
static size_t build_stream(uint8_t *out, const char *status) {
  size_t n = 0;
  n +=
      (size_t)sprintf((char *)out + n,
                      "%s\r\nServer: CameraServer/1.0\r\n"
                      "Content-Type: multipart/x-mixed-replace;boundary=boundarydonotcross\r\n\r\n",
                      status);
  n += (size_t)sprintf(
      (char *)out + n,
      "--boundarydonotcross\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
      (unsigned)sizeof(kFrameA));
  memcpy(out + n, kFrameA, sizeof(kFrameA));
  n += sizeof(kFrameA);
  n += (size_t)sprintf(
      (char *)out + n,
      "\r\n--boundarydonotcross\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
      (unsigned)sizeof(kFrameB));
  memcpy(out + n, kFrameB, sizeof(kFrameB));
  n += sizeof(kFrameB);
  n += (size_t)sprintf((char *)out + n, "\r\n--boundarydonotcross\r\n");
  return n;
}

typedef struct {
  uint8_t frames[4][32];
  size_t sizes[4];
  size_t count;
} collected_t;

// Feeds `data` in `chunk`-byte pieces, collecting each completed frame and
// then handing the parser its buffer back (as camera_stream.cpp does after
// a handoff).
static void feed(mjpeg_stream_t *s, uint8_t *buf, size_t cap, const uint8_t *data, size_t len,
                 size_t chunk, collected_t *out) {
  for (size_t off = 0; off < len; off += chunk) {
    size_t piece = len - off < chunk ? len - off : chunk;
    const uint8_t *p = data + off;
    while (piece > 0) {
      bool done = false;
      const size_t used = mjpeg_stream_push(s, p, piece, &done);
      TEST_ASSERT_TRUE(used <= piece);
      p += used;
      piece -= used;
      if (done) {
        TEST_ASSERT_TRUE(out->count < 4);
        memcpy(out->frames[out->count], buf, s->len);
        out->sizes[out->count] = s->len;
        ++out->count;
        mjpeg_stream_set_buffer(s, buf, cap);
      }
      if (used == 0 && !done) {
        break;
      }
    }
  }
}

static void test_frames_at_every_chunk_size(void) {
  uint8_t stream[512];
  const size_t len = build_stream(stream, "HTTP/1.0 200 OK");
  for (size_t chunk = 1; chunk <= len; ++chunk) {
    uint8_t buf[64];
    mjpeg_stream_t s;
    mjpeg_stream_init(&s, buf, sizeof(buf));
    collected_t got;
    memset(&got, 0, sizeof(got));
    feed(&s, buf, sizeof(buf), stream, len, chunk, &got);
    char msg[32];
    snprintf(msg, sizeof(msg), "chunk=%u", (unsigned)chunk);
    TEST_ASSERT_EQUAL_INT_MESSAGE(200, s.http_status, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(2, got.count, msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(sizeof(kFrameA), got.sizes[0], msg);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(kFrameA, got.frames[0], sizeof(kFrameA), msg);
    TEST_ASSERT_EQUAL_UINT_MESSAGE(sizeof(kFrameB), got.sizes[1], msg);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(kFrameB, got.frames[1], sizeof(kFrameB), msg);
    TEST_ASSERT_EQUAL_UINT32(2, s.frames);
  }
}

static void test_non_200_is_an_error(void) {
  uint8_t stream[512];
  const size_t len = build_stream(stream, "HTTP/1.1 404 Not Found");
  uint8_t buf[64];
  mjpeg_stream_t s;
  mjpeg_stream_init(&s, buf, sizeof(buf));
  collected_t got;
  memset(&got, 0, sizeof(got));
  feed(&s, buf, sizeof(buf), stream, len, 7, &got);
  TEST_ASSERT_EQUAL_INT(MJPEG_STREAM_ERROR, s.state);
  TEST_ASSERT_EQUAL_INT(404, s.http_status);
  TEST_ASSERT_EQUAL_UINT(0, got.count);
}

static void test_oversize_frame_is_dropped_and_next_one_kept(void) {
  uint8_t stream[512];
  const size_t len = build_stream(stream, "HTTP/1.1 200 OK");
  // Frame A (11 bytes) doesn't fit in 8; frame B (6) does.
  uint8_t buf[8];
  mjpeg_stream_t s;
  mjpeg_stream_init(&s, buf, sizeof(buf));
  collected_t got;
  memset(&got, 0, sizeof(got));
  feed(&s, buf, sizeof(buf), stream, len, 3, &got);
  TEST_ASSERT_EQUAL_UINT(1, got.count);
  TEST_ASSERT_EQUAL_MEMORY(kFrameB, got.frames[0], sizeof(kFrameB));
  TEST_ASSERT_EQUAL_UINT32(1, s.dropped_oversize);
}

static void test_no_buffer_skips_whole_frames(void) {
  uint8_t stream[512];
  const size_t len = build_stream(stream, "HTTP/1.1 200 OK");
  mjpeg_stream_t s;
  mjpeg_stream_init(&s, NULL, 0);
  bool done = false;
  size_t used = 0;
  while (used < len) {
    used += mjpeg_stream_push(&s, stream + used, len - used, &done);
    TEST_ASSERT_FALSE(done);
  }
  TEST_ASSERT_EQUAL_UINT32(0, s.frames);
  TEST_ASSERT_EQUAL_UINT32(2, s.dropped_no_buffer);
}

// A buffer handed back mid-frame must not pick up that frame's tail as if
// it were a whole frame: only the next SOI starts one.
static void test_buffer_returned_mid_frame_waits_for_next_soi(void) {
  uint8_t stream[512];
  const size_t len = build_stream(stream, "HTTP/1.1 200 OK");
  mjpeg_stream_t s;
  mjpeg_stream_init(&s, NULL, 0);
  // Feed up to the middle of frame A with no buffer.
  const uint8_t *a = NULL;
  for (size_t i = 0; i + 1 < len; ++i) {
    if (stream[i] == 0xFF && stream[i + 1] == 0xD8) {
      a = stream + i;
      break;
    }
  }
  TEST_ASSERT_NOT_NULL(a);
  const size_t mid = (size_t)(a - stream) + 4;
  bool done = false;
  size_t used = 0;
  while (used < mid) {
    used += mjpeg_stream_push(&s, stream + used, mid - used, &done);
  }
  uint8_t buf[64];
  mjpeg_stream_set_buffer(&s, buf, sizeof(buf));
  collected_t got;
  memset(&got, 0, sizeof(got));
  feed(&s, buf, sizeof(buf), stream + mid, len - mid, 5, &got);
  TEST_ASSERT_EQUAL_UINT(1, got.count);
  TEST_ASSERT_EQUAL_MEMORY(kFrameB, got.frames[0], sizeof(kFrameB));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_frames_at_every_chunk_size);
  RUN_TEST(test_non_200_is_an_error);
  RUN_TEST(test_oversize_frame_is_dropped_and_next_one_kept);
  RUN_TEST(test_no_buffer_skips_whole_frames);
  RUN_TEST(test_buffer_returned_mid_frame_waits_for_next_soi);
  return UNITY_END();
}
