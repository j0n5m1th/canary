#pragma once

// The camera stream's connection lifecycle as a pure, hardware-free module: when to connect, when
// to retry, when a quiet connection is declared dead, and what state to report. No lwIP, Pico,
// LVGL or core1 dependency, so it is host-tested on its own
// (tests/camera/test_camera_connection.cpp), header-only like
// src/drivers/common/touch_gesture.h.
//
// camera_stream.cpp is the adapter: it owns the lwIP pcb and feeds this module events (connect
// attempted, bytes arrived, connection lost, HTTP error) and a millisecond clock; this module
// answers what to do next (poll()) and what camera_stream_state() / camera_stream_http_status()
// report. The clock is uint32_t milliseconds (uptime_ms()) and every comparison is wrap-safe.
//
// The same module holds the one 3 s threshold, kCameraStallMs, used twice: the connection layer
// reconnects a connection that has gone quiet that long, and StreamFreshnessTracker (the camera
// widget's "frames stopped advancing" signal) calls the picture stalled after the same time, so
// the "No signal" overlay appears right as the reconnects begin.

#include <cstddef>
#include <cstdint>
#include <cstdio>

// What camera_stream_state() reports. The failure states' words double as the caption's
// fault line (docs/internals/behavior.md CAM-DISP-005), so a new state must name itself in
// to_string() and classify itself in the widget's status_is_routine() -- both switches have
// no default, so forgetting either fails the build.
enum class CameraStreamState {
  kClosed,      // not open: initial, or after camera_stream_release()
  kConnecting,  // the GET is out, the response has not started
  kStreaming,   // bytes are arriving
  kRetrying,    // a connection died or went silent; reconnecting on a timer
  kCore1Busy,   // open() refused: core1 may still be writing the old stream's frame buffers
  kBadUrl,      // open() refused: the URL does not parse
  kHttpError,   // the server answered non-200; the code is camera_stream_http_status()
};

// The word a state is shown as. kHttpError falls through to its prefix;
// camera_stream_state_text() gives it the number.
inline const char *camera_stream_state_to_string(CameraStreamState state) {
  switch (state) {
    case CameraStreamState::kClosed:
      return "Closed";
    case CameraStreamState::kConnecting:
      return "Connecting";
    case CameraStreamState::kStreaming:
      return "Streaming";
    case CameraStreamState::kRetrying:
      return "Retrying";
    case CameraStreamState::kCore1Busy:
      return "Core1 busy";
    case CameraStreamState::kBadUrl:
      return "Bad URL";
    case CameraStreamState::kHttpError:
      break;
  }
  return "HTTP";
}

// The status line for a state: its word, or "HTTP nnn" for kHttpError.
inline void camera_stream_state_text(CameraStreamState state, uint16_t http_status, char *out,
                                     size_t size) {
  if (state == CameraStreamState::kHttpError) {
    snprintf(out, size, "HTTP %u", (unsigned)http_status);
  } else {
    snprintf(out, size, "%s", camera_stream_state_to_string(state));
  }
}

// Delay before every connection attempt after a failure.
constexpr uint32_t kCameraRetryMs = 1000;
// A stream quiet this long is reconnected: a camera server sends frames continuously, so silence
// means a dead connection lwIP has not noticed yet (e.g. the server's process restarted). Also
// how long decoded frames may stop advancing before the widget calls the picture stalled.
constexpr uint32_t kCameraStallMs = 3000;

class CameraConnection {
public:
  // What camera_stream_poll() must do next.
  enum class Poll {
    kIdle,        // nothing
    kConnectNow,  // attempt a connection, then report connecting(), connect_failed() or
                  // connect_deferred()
    kWatching,    // connecting or streaming, not yet stalled
    kStalled,     // quiet past kCameraStallMs; already moved to retrying: close the pcb
  };

  bool is_open() const {
    return conn_ != Conn::kClosed;
  }
  CameraStreamState state() const {
    return state_;
  }
  // The server's answer while state() is kHttpError (stays set until the next loss or close).
  uint16_t http_status() const {
    return http_status_;
  }

  // A stream was opened: the first connection attempt is due now. The reported state is left as
  // it was until the attempt starts.
  void open(uint32_t now_ms) {
    conn_ = Conn::kRetry;
    retry_at_ms_ = now_ms;
  }

  // open() was refused (kBadUrl, kCore1Busy); nothing is open.
  void refuse(CameraStreamState state) {
    state_ = state;
  }

  // The stream was closed. A no-op if it was not open (the last refusal stays reported).
  void close() {
    if (conn_ == Conn::kClosed) {
      return;
    }
    conn_ = Conn::kClosed;
    state_ = CameraStreamState::kClosed;
    http_status_ = 0;
  }

  Poll poll(uint32_t now_ms) {
    switch (conn_) {
      case Conn::kClosed:
        return Poll::kIdle;
      case Conn::kRetry:
        return (int32_t)(now_ms - retry_at_ms_) >= 0 ? Poll::kConnectNow : Poll::kIdle;
      case Conn::kConnecting:
      case Conn::kStreaming:
        if (now_ms - last_rx_ms_ > kCameraStallMs) {
          connection_lost(now_ms);
          return Poll::kStalled;
        }
        return Poll::kWatching;
    }
    return Poll::kIdle;
  }

  // A connection attempt could not start (USB not ready, no pcb): try again after the delay. The
  // reported state is unchanged.
  void connect_deferred(uint32_t now_ms) {
    retry_at_ms_ = now_ms + kCameraRetryMs;
  }
  // The attempt started (tcp_connect issued). The stall timeout covers connecting too.
  void connecting(uint32_t now_ms) {
    conn_ = Conn::kConnecting;
    last_rx_ms_ = now_ms;
    state_ = CameraStreamState::kConnecting;
  }
  // tcp_connect itself failed after connecting(): retry after the delay, state stays kConnecting.
  void connect_failed(uint32_t now_ms) {
    conn_ = Conn::kRetry;
    retry_at_ms_ = now_ms + kCameraRetryMs;
  }
  // Bytes arrived, or the request went out on a connected socket: either is activity.
  void activity(uint32_t now_ms) {
    last_rx_ms_ = now_ms;
  }
  // A whole segment was parsed without an HTTP error: the first one makes the stream kStreaming.
  void data_ok() {
    if (conn_ == Conn::kConnecting) {
      conn_ = Conn::kStreaming;
      state_ = CameraStreamState::kStreaming;
    }
  }
  // The connection died, the server closed it, or it went silent: retry after the delay. Ignored
  // once closed.
  void connection_lost(uint32_t now_ms) {
    retry(now_ms, CameraStreamState::kRetrying, 0);
  }
  // The server answered with a non-200 status: retry after the delay, reporting the code.
  void http_error(uint32_t now_ms, uint16_t status) {
    retry(now_ms, CameraStreamState::kHttpError, status);
  }

private:
  enum class Conn { kClosed, kConnecting, kStreaming, kRetry };

  void retry(uint32_t now_ms, CameraStreamState state, uint16_t http_status) {
    if (conn_ != Conn::kClosed) {
      conn_ = Conn::kRetry;
      retry_at_ms_ = now_ms + kCameraRetryMs;
      state_ = state;
      http_status_ = http_status;
    }
  }

  Conn conn_ = Conn::kClosed;
  CameraStreamState state_ = CameraStreamState::kClosed;
  uint16_t http_status_ = 0;
  uint32_t retry_at_ms_ = 0;
  uint32_t last_rx_ms_ = 0;
};

enum class StreamFreshness {
  // No frame has decoded since the stream was (re)opened -- the connection layer's own status
  // text ("Connecting", "Retrying") is the right thing to show; nothing has been drawn that could
  // be stale.
  kPending,
  // Frames are advancing, or stopped for less than kStreamStaleAfterMs -- a live (or momentarily
  // quiet) picture on the panel.
  kLive,
  // Frames had been advancing and stopped for kStreamStaleAfterMs: the panel is showing an
  // orphaned frame no one owns.
  kStalled,
};

// The connection layer reconnects within ~3 s of a camera being unplugged, but the video pixels
// are blitted straight to the panel by core1, outside LVGL, so nothing repaints them when the
// frames stop: the display just freezes on the last frame. The widget that owns the stream needs
// a "frames stopped advancing" signal, distinct from the connection state (which it already shows
// before the first frame decodes), to decide when to blank the orphaned frame and say so.
constexpr uint32_t kStreamStaleAfterMs = kCameraStallMs;

// Deliberately driven ONLY by the decoded-frame counter and a clock, never by the connection
// state: a stream can be kStreaming (bytes still arriving) while decoding nothing usable, and
// kRetrying while frames are still draining from the pipeline. Frames actually reaching the panel
// is the only thing the user can see.
//
// Feed it (stats.frames_decoded, now_ms) once per caption update (~1 Hz is plenty -- the
// threshold is seconds). Callers keep one per open stream; no reset call is needed when the
// stream is reopened, because camera_stream_open() zeroes frames_decoded, which the kPending
// branch below picks up as a fresh start.
struct StreamFreshnessTracker {
  uint32_t last_frames_decoded = 0;
  uint32_t last_progress_ms = 0;

  StreamFreshness observe(uint32_t frames_decoded, uint32_t now_ms) {
    if (frames_decoded == 0) {
      // Nothing drawn yet (never decoded, or the stream was just reopened -- its stats reset to
      // zero). Re-baseline so the first frame of the new stream reads as progress.
      last_frames_decoded = 0;
      last_progress_ms = now_ms;
      return StreamFreshness::kPending;
    }
    if (frames_decoded != last_frames_decoded) {
      last_frames_decoded = frames_decoded;
      last_progress_ms = now_ms;
      return StreamFreshness::kLive;
    }
    // Unsigned subtraction: correct across a now_ms() wrap.
    return (uint32_t)(now_ms - last_progress_ms) > kStreamStaleAfterMs ? StreamFreshness::kStalled
                                                                       : StreamFreshness::kLive;
  }
};
