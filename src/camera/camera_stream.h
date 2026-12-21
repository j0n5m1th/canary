#pragma once

// A live MJPEG camera stream drawn straight onto the panel. The one camera
// widget on screen (nt4_widgets/nt4_camera_stream.h) drives it: it reserves the stream's memory
// when its page activates and releases it when the page deactivates. This module owns that memory
// (the decoder's state and the two frame buffers) because it alone knows whether core1 may still
// be decoding into it.
//
// Split across the two cores:
//
//   core0 (camera_stream_poll(), lwIP callbacks): an HTTP GET against the
//   stream URL, parsed by mjpeg_stream.h into one of two frame buffers. A
//   complete frame is handed to core1; if core1 is still busy with the
//   other buffer, frames are dropped here (newest wins) rather than backing
//   up TCP, which would only add latency.
//
//   core1 (launched on first open, then idle whenever no stream is open):
//   decodes each handed-off frame with JPEGDEC (camera_jpeg.h) and writes
//   its pixels to the panel as they're produced, a strip at a time, via
//   canary_board_blit() -- no full-frame buffer anywhere, and no main-
//   loop stall on core0 however long a decode takes.
//
// Only IPv4 literal hosts ("http://10.12.34.11:5800/"); there's no DNS
// client here to resolve a name with.

#include <cstddef>
#include <cstdint>
#include <cstdio>

#ifndef CANARY_STACK_WATERMARK
#define CANARY_STACK_WATERMARK 0
#endif

#include "camera/camera_connection.h"
#include "lvgl.h"

struct CameraStreamStats {
  uint32_t frames_received;  // complete JPEGs off the wire
  uint32_t frames_decoded;   // drawn to the panel
  uint32_t frames_dropped;   // received but superseded, or no buffer free, or over the buffer
  uint32_t frames_oversize;  // of those, the ones larger than a frame buffer
  uint32_t decode_errors;
  uint32_t last_decode_us;  // decode + blit time of the last frame
  uint32_t bytes_received;
  uint16_t source_width;
  uint16_t source_height;
  uint16_t drawn_width;  // after decode-time scaling
  uint16_t drawn_height;
};

// What camera_stream_reserve() reports; the widget maps each to a caption.
enum class CameraMemory {
  kReady,          // the decoder state and frame pair are held; camera_stream_open() may run
  kOutOfMemory,    // LVGL's pool had no room for them; nothing is held
  kRestartNeeded,  // an earlier release found core1 possibly still decoding: nothing is safe to reuse
};

// The sizes camera_stream_reserve() tries for each frame buffer, largest first. 16 KiB is the
// original capacity and covers a 640x480 frame at the design quality (~16 KB, from the OV9281);
// the pool is sized so the board selects it (check the camera `open` log line). The smaller
// entries are fallbacks when the pool is tight.
constexpr size_t kCameraFrameCapacities[] = {16 * 1024, 12 * 1024, 8 * 1024};

// Reserves the memory one camera view needs from LVGL's pool: the decoder's state first (a fixed
// need, handed to camera_jpeg_set_workspace()), then the largest frame pair that is left (each
// buffer bounds the largest JPEG accepted). Held until camera_stream_release(). Once a release
// timed out with core1 possibly still using what it held, that memory stays allocated for good
// and this returns kRestartNeeded. A reserve while memory is already held changes nothing.
CameraMemory camera_stream_reserve();

// Bytes in each reserved frame buffer (the size a skipped frame exceeded); 0 while none is held.
size_t camera_stream_frame_capacity();

// Starts streaming `url` into the logical-coordinate rectangle `dest`, using the reserved memory.
// Closes any stream already open. False if the URL can't be parsed, nothing is reserved, or core1
// may still be decoding the previous stream (state kCore1Busy; try again later).
bool camera_stream_open(const char *url, const lv_area_t &dest);

// Closes the stream, waits (bounded) for core1 to finish any frame in progress, and frees the
// reserved memory. If the wait times out core1 may still be writing into that memory, so it is
// kept and marked stranded instead: this module is the only owner of that rule.
void camera_stream_release();

// Where frames are drawn; takes effect from the next frame.
void camera_stream_set_dest(const lv_area_t &dest);

// Call every main-loop iteration while open: connects/reconnects.
void camera_stream_poll();

CameraStreamState camera_stream_state();

// The server's non-200 answer while the state is kHttpError; 0 for every other state.
uint16_t camera_stream_http_status();

void camera_stream_get_stats(CameraStreamStats *out);

// Whether core 1 (the decoder) has been launched. Once it has, it executes from flash for good, so a flash
// write has to park it (the log store does).
bool camera_stream_core1_launched();

#if CANARY_STACK_WATERMARK
uint32_t camera_stream_core1_stack_peak_bytes();
size_t camera_stream_core1_stack_size_bytes();
#endif
