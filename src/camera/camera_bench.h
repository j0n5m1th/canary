#pragma once

// On-device JPEG decode benchmark (only built with -DCANARY_CAMERA_BENCH_FIXTURES=<dir>).
// Runs every baked-in fixture through JPEGDEC on core1, so the
// main loop keeps running while it does, and reports the timings over the
// UDP debug log from core0.

void camera_bench_poll(void);
