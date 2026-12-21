// Stand-in for src/camera/camera_stream.cpp (lwIP + core1), so
// test_page_activation_memory can build the Camera page's NT4CameraStream
// for real -- its frame buffers come out of the same LVGL pool that test
// watches. Records open/close so a stream left open is visible, and models the real module's
// ownership rule once: a release that "timed out" (fake_camera_stream_set_close_result(false))
// keeps the memory allocated and refuses every later reservation.

#include "camera/camera_jpeg.h"
#include "camera/camera_stream.h"
#include "fake_camera_stream.h"

namespace {
bool s_open = false;
bool s_close_result = true;
bool s_busy = false;  // the last open was refused because core1 was still decoding
int s_open_count = 0;
void *s_workspace = nullptr;
bool s_workspace_at_open = false;
// What camera_stream_reserve() holds, and whether a timed-out release stranded it.
void *s_held_workspace = nullptr;
uint8_t *s_held_a = nullptr;
uint8_t *s_held_b = nullptr;
size_t s_capacity = 0;
bool s_stranded = false;
CameraStreamStats s_stats = {};
lv_area_t s_dest = {};
CameraStreamState s_state_override = CameraStreamState::kClosed;
bool s_state_overridden = false;
uint16_t s_http_status = 0;
int s_set_dest_calls = 0;
}  // namespace

// At least the real JPEGIMAGE (test_camera_jpeg.c fails if it grows past this), so the pool
// budget the page tests measure is not flattered.
size_t camera_jpeg_workspace_size(void) {
  return 18 * 1024;
}

bool camera_jpeg_set_workspace(void *mem, size_t size) {
  s_workspace = size >= camera_jpeg_workspace_size() ? mem : nullptr;
  return s_workspace != nullptr;
}

void *fake_camera_jpeg_workspace() {
  return s_workspace;
}

bool fake_camera_stream_opened_with_workspace() {
  return s_workspace_at_open;
}

lv_area_t fake_camera_stream_dest() {
  return s_dest;
}

void free_held() {
  camera_jpeg_set_workspace(nullptr, 0);
  lv_free(s_held_workspace);
  lv_free(s_held_a);
  lv_free(s_held_b);
  s_held_workspace = nullptr;
  s_held_a = s_held_b = nullptr;
  s_capacity = 0;
}

CameraMemory camera_stream_reserve() {
  if (s_stranded) {
    return CameraMemory::kRestartNeeded;
  }
  s_held_workspace = lv_malloc(camera_jpeg_workspace_size());
  if (s_held_workspace == nullptr ||
      !camera_jpeg_set_workspace(s_held_workspace, camera_jpeg_workspace_size())) {
    free_held();
    return CameraMemory::kOutOfMemory;
  }
  for (size_t capacity : kCameraFrameCapacities) {
    s_held_a = static_cast<uint8_t *>(lv_malloc(capacity));
    s_held_b = static_cast<uint8_t *>(lv_malloc(capacity));
    if (s_held_a != nullptr && s_held_b != nullptr) {
      s_capacity = capacity;
      return CameraMemory::kReady;
    }
    lv_free(s_held_a);
    lv_free(s_held_b);
    s_held_a = s_held_b = nullptr;
  }
  free_held();
  return CameraMemory::kOutOfMemory;
}

size_t camera_stream_frame_capacity() {
  return s_capacity;
}

bool camera_stream_open(const char *url, const lv_area_t &dest) {
  s_dest = dest;
  // As the firmware: a reopen while core1 may still hold the old buffers is refused.
  s_busy = !s_close_result;
  s_open = !s_busy && url != nullptr && s_capacity != 0;
  s_open_count += s_open ? 1 : 0;
  s_workspace_at_open = s_open && s_workspace != nullptr;
  return s_open;
}

void camera_stream_release() {
  s_open = false;
  if (s_close_result) {
    free_held();
  } else {
    s_stranded = true;
  }
}

void fake_camera_stream_set_close_result(bool core1_idle) {
  s_close_result = core1_idle;
}

int fake_camera_stream_open_count() {
  return s_open_count;
}

void fake_camera_stream_reset() {
  s_open = false;
  free_held();  // core1 "finished" whatever it was doing, so nothing stays stranded across tests
  s_stranded = false;
  s_close_result = true;
  s_busy = false;
  s_open_count = 0;
  s_workspace_at_open = false;
  s_stats = {};
  s_dest = {};
  s_state_overridden = false;
  s_http_status = 0;
  s_set_dest_calls = 0;
}

void fake_camera_stream_set_stats(const CameraStreamStats &stats) {
  s_stats = stats;
}

void camera_stream_set_dest(const lv_area_t &dest) {
  s_dest = dest;
  ++s_set_dest_calls;
}

int fake_camera_stream_set_dest_count() {
  return s_set_dest_calls;
}

void camera_stream_poll() {}

CameraStreamState camera_stream_state() {
  if (s_state_overridden) {
    return s_state_override;
  }
  return s_busy   ? CameraStreamState::kCore1Busy
         : s_open ? CameraStreamState::kStreaming
                  : CameraStreamState::kClosed;
}

uint16_t camera_stream_http_status() {
  return s_http_status;
}

void fake_camera_stream_set_state(CameraStreamState state, uint16_t http_status) {
  s_state_overridden = true;
  s_state_override = state;
  s_http_status = http_status;
}

void fake_camera_stream_clear_state() {
  s_state_overridden = false;
  s_http_status = 0;
}

void camera_stream_get_stats(CameraStreamStats *out) {
  *out = s_stats;
}
