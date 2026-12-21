// Fuzz harness: the MJPEG multipart stream parser (src/camera/mjpeg_stream.c) fed in chunks the way
// TCP delivers it, and camera_jpeg_prevalidate() on the same bytes taken as one JPEG. The first
// input byte picks the chunk size (a marker split across segments is the interesting case).

#include <stdint.h>
#include <stdlib.h>

#include "camera/camera_jpeg.h"
#include "camera/mjpeg_stream.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

#define FRAME_CAP 256u  // small, so the oversize path is reached

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
  if (size == 0) {
    return 0;
  }
  const size_t chunk = 1u + (data[0] % 97u);
  const uint8_t *stream = data + 1;
  const size_t stream_len = size - 1;

  uint8_t *buf =
      (uint8_t *)malloc(FRAME_CAP);  // exact size: a write past the cap is visible to ASan
  if (buf == NULL) {
    abort();
  }
  mjpeg_stream_t s;
  mjpeg_stream_init(&s, buf, FRAME_CAP);
  for (size_t off = 0; off < stream_len; off += chunk) {
    size_t piece = stream_len - off < chunk ? stream_len - off : chunk;
    const uint8_t *p = stream + off;
    while (piece > 0) {
      bool done = false;
      const size_t used = mjpeg_stream_push(&s, p, piece, &done);
      if (used > piece) {
        abort();
      }
      p += used;
      piece -= used;
      if (done) {
        mjpeg_stream_set_buffer(&s, buf, FRAME_CAP);
      }
      if (used == 0 && !done) {
        break;
      }
    }
  }
  free(buf);

  (void)camera_jpeg_prevalidate(data, size);
  return 0;
}
