#include "camera/camera_bench.h"

#include <cstring>

#include "camera/camera_bench_fixtures.h"
#include "camera/camera_jpeg.h"
#include "debug_log.h"
#include "hardware/clocks.h"
#include "lvgl.h"
#include "nt4/networktables_ws.h"
#include "pico/multicore.h"
#include "pico/time.h"

namespace {

struct Result {
  uint8_t fixture;
  uint8_t scale;
  bool in_ram;
  bool ok;
  uint16_t out_w, out_h;
  int subsample;
  uint32_t min_us, avg_us;
  uint32_t blocks;
};

constexpr int kRepeats = 3;
constexpr size_t kMaxResults = 64;
Result s_results[kMaxResults];
volatile uint32_t s_result_count = 0;
volatile bool s_done = false;
uint32_t s_logged = 0;
bool s_started = false;

// A network frame would be in SRAM, so fixtures that fit are copied here
// before timing; bigger ones are decoded straight from flash (XIP).
// Borrowed from LVGL's pool at start: static SRAM is spoken for. Don't open
// the Camera page while the bench runs -- both use core1.
constexpr size_t kFrameCapacity = 16 * 1024;
uint8_t *s_frame = nullptr;

alignas(8) uint32_t s_core1_stack[4 * 1024 / 4];

uint32_t s_block_count = 0;
int s_bench_scale = 0;
int fixed_scale(const camera_jpeg_info_t *, void *) {
  return s_bench_scale;
}
bool count_block(const camera_jpeg_block_t *, void *) {
  ++s_block_count;
  return true;
}

void publish(const Result &r) {
  if (s_result_count < kMaxResults) {
    s_results[s_result_count] = r;
    __dmb();
    s_result_count = s_result_count + 1;
  }
}

void measure(uint8_t fixture_index, int scale) {
  const CameraBenchFixture &fx = kCameraBenchFixtures[fixture_index];
  const bool in_ram = s_frame != nullptr && fx.size <= kFrameCapacity;
  const uint8_t *data = fx.data;
  if (in_ram) {
    memcpy(s_frame, fx.data, fx.size);
    data = s_frame;
  }
  Result r{};
  r.fixture = fixture_index;
  r.scale = (uint8_t)scale;
  r.in_ram = in_ram;
  r.ok = true;
  r.min_us = UINT32_MAX;
  uint64_t total = 0;
  for (int i = 0; i < kRepeats; ++i) {
    s_block_count = 0;
    const uint64_t t0 = time_us_64();
    camera_jpeg_info_t info{};
    s_bench_scale = scale;
    const bool ok = camera_jpeg_decode(data, fx.size, fixed_scale, count_block, nullptr, &info);
    r.out_w = (uint16_t)info.out_width;
    r.out_h = (uint16_t)info.out_height;
    r.subsample = info.subsample;
    const uint32_t dt = (uint32_t)(time_us_64() - t0);
    r.ok = r.ok && ok;
    if (dt < r.min_us)
      r.min_us = dt;
    total += dt;
  }
  r.avg_us = (uint32_t)(total / kRepeats);
  r.blocks = s_block_count;
  publish(r);
}

void core1_main() {
  for (uint8_t f = 0; f < kCameraBenchFixtureCount; ++f) {
    for (int scale = 0; scale <= 2; ++scale) {
      measure(f, scale);
    }
  }
  __dmb();
  s_done = true;
  while (true) {
    __wfe();
  }
}

}  // namespace

void camera_bench_poll(void) {
  if (!s_started) {
    // Wait for NT4 so the UDP log is on the subnet the listener shares.
    if (!nt4_is_connected())
      return;
    s_started = true;
    // The production camera widget checks both allocations (nt4_camera_stream.cpp); so does the
    // bench. A missing frame buffer is not fatal here -- the run still measures, and every result
    // says "flash" -- but say so, so a flash-only run is never mistaken for the ram numbers.
    s_frame = static_cast<uint8_t *>(lv_malloc(kFrameCapacity));
    if (s_frame == nullptr) {
      debug_log_linef("[cambench] no memory for the frame buffer: measuring from flash");
    }
    void *workspace = lv_malloc(camera_jpeg_workspace_size());
    if (workspace == nullptr ||
        !camera_jpeg_set_workspace(workspace, camera_jpeg_workspace_size())) {
      debug_log_linef("[cambench] no memory for the decoder");
      return;
    }
    debug_log_linef("[cambench] start: sys_clk=%lu kHz, %u fixtures",
                    (unsigned long)(clock_get_hz(clk_sys) / 1000),
                    (unsigned)kCameraBenchFixtureCount);
    multicore_launch_core1_with_stack(core1_main, s_core1_stack, sizeof(s_core1_stack));
    return;
  }
  // One line per iteration at most: the UDP queue holds DEBUG_LOG_QUEUE_LEN lines.
  if (s_logged < s_result_count) {
    const Result &r = s_results[s_logged++];
    const CameraBenchFixture &fx = kCameraBenchFixtures[r.fixture];
    debug_log_trace_linef(
        "[cambench] JPEGDEC %s (%uB %s) scale=1/%u -> %ux%u sub=0x%02x min=%luus avg=%luus "
        "blocks=%lu%s",
        fx.name, (unsigned)fx.size, r.in_ram ? "ram" : "flash", 1u << r.scale, r.out_w, r.out_h,
        r.subsample, (unsigned long)r.min_us, (unsigned long)r.avg_us, (unsigned long)r.blocks,
        r.ok ? "" : " FAILED");
    return;
  }
  static bool s_done_logged = false;
  if (s_done && !s_done_logged) {
    s_done_logged = true;
    debug_log_linef("[cambench] done");
  }
}
