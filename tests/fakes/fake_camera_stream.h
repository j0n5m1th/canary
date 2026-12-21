#pragma once

// Test controls for fake_camera_stream.cpp.

#include "camera/camera_stream.h"

// Whether core1 was idle when camera_stream_release() (or a reopen) closes the stream: true = idle,
// false = the wait timed out, so release keeps the memory and later reservations are refused.
void fake_camera_stream_set_close_result(bool core1_idle);
// Calls to camera_stream_open() that succeeded since the last reset.
int fake_camera_stream_open_count();
void fake_camera_stream_reset();
// The decoder workspace the widget last handed camera_jpeg_set_workspace() (null once cleared).
void *fake_camera_jpeg_workspace();
// Whether the last successful camera_stream_open() found a workspace already set.
bool fake_camera_stream_opened_with_workspace();
// What camera_stream_get_stats() reports next (all zero after a reset).
void fake_camera_stream_set_stats(const CameraStreamStats &stats);
// What camera_stream_state()/camera_stream_http_status() report; http_status is the server's
// answer for kHttpError (0 for the other states).
void fake_camera_stream_set_state(CameraStreamState state, uint16_t http_status = 0);
// Back to derived from the open state, as fake_camera_stream_reset() leaves it.
void fake_camera_stream_clear_state();
// Calls to camera_stream_set_dest() since the last reset.
int fake_camera_stream_set_dest_count();
// The video area the stream was last opened with or told to move to (zeros before any).
lv_area_t fake_camera_stream_dest();
