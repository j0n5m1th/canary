#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

// One candidate NT4 server the board may try. The splash only borrows the label;
// ip is a copy target, sized for a dotted quad plus terminator.
struct LVConnectionSplashServer {
  const char *label = nullptr;  // e.g. "systemcore-usb0"
  char ip[16] = {};             // the NT4 server's address, dotted quad
};

// The NT4 transport phase the wording follows. This is the splash's own vocabulary
// (the widgets layer stays free of nt4 includes); the diagnostics producer maps the
// client's `nt4_state_t` (nt4/nt4_transport_lifecycle.h) onto it. The nt4_status()
// strings ("Waiting HTTP", "Retrying", ...) are for display and diagnostics only --
// the wording below compares these enumerators, never a strcmp.
enum class LVConnectionSplashState : uint8_t {
  kIdle,         // nothing in flight (before the first start, or after a close)
  kConnecting,   // a TCP connect is in flight
  kWaitingHttp,  // the TCP link is up, the HTTP upgrade answer is awaited
  kRetrying,     // waiting out the retry delay before the next attempt
  kConnected,    // the WebSocket session is open (the splash is on its way out)
};

// Everything the "Connecting" page shows, as plain data (the LVSystemMenuModel
// pattern): the page wiring fetches it from the diagnostics layer through the
// widget's LVConnectionSplashProvider (lv_connection_splash.h), and nothing here
// knows where it came from. The strings are borrowed: every candidates[].label
// must stay valid until the provider is next called.
struct LVConnectionSplashModel {
  static constexpr size_t kMaxServers = 4;

  bool reconnecting = false;    // a connection was up earlier in this power cycle, so this is a
                                // re-connect, not a first one
  bool usb_ready = false;       // the USB host has configured the link (nothing can connect before)
  uint8_t candidate_count = 0;  // entries used in candidates[]
  uint8_t current = 0;          // index of the server being tried (or the locked one)
  uint32_t attempt = 0;         // NT4 connection attempts since the last connection (or boot)
  uint32_t seconds_left = 0;    // until the next server is tried; 0 once locked
  LVConnectionSplashState state =
      LVConnectionSplashState::kIdle;  // what the client is doing right now
  LVConnectionSplashServer candidates[kMaxServers];
  char device_id[8] = {};  // which board this is (identity/device_identity.h), "" if unknown
};

// What the "Connecting" page says, as pure functions of that model: no LVGL,
// no clock, so every wording and row rule is host-tested
// (test_lv_connection_splash_format.cpp) and the widget
// (lv_connection_splash.cpp) only places the strings.
//
// A first connection says "Connecting"; once a connection has been up and then
// dropped it says "Reconnecting". Either way one server is shown: the one being
// tried (before the first connection the countdown says when the next one is), or,
// just after a drop, the one that connection used (locked until the rotation
// resumes, network_rotation.h).
namespace lv_connection_splash {

constexpr size_t kTitleMax = 16;
constexpr size_t kDetailMax = 40;
constexpr size_t kAttemptMax = 56;
constexpr size_t kRowTextMax = 24;
constexpr size_t kHintMax = 48;

inline const char *title(const LVConnectionSplashModel &s) {
  return s.reconnecting ? "Reconnecting" : "Connecting";
}

// One short line under the title: why nothing is connected yet.
inline void detail(const LVConnectionSplashModel &s, char *out, size_t out_size) {
  const char *text = "Looking for the robot";
  if (!s.usb_ready) {
    text = "Waiting for the USB link";
  } else if (s.state == LVConnectionSplashState::kWaitingHttp) {
    text = "Server is answering";
  } else if (s.state == LVConnectionSplashState::kRetrying) {
    text = "No answer, retrying";
  } else if (s.reconnecting) {
    text = "Lost the robot connection";
  }
  std::snprintf(out, out_size, "%s", text);
}

// "Attempt 7", with the time until the next server is tried while still looking
// for the first one: "Attempt 7 - next server in 5 s". Empty until the USB link is
// up (no attempt can be made before it).
inline void attempt_line(const LVConnectionSplashModel &s, char *out, size_t out_size) {
  if (!s.usb_ready || s.attempt == 0) {
    std::snprintf(out, out_size, "%s", s.usb_ready ? "Starting" : "");
    return;
  }
  if (!s.reconnecting && s.candidate_count > 1 && s.seconds_left > 0) {
    std::snprintf(out, out_size, "Attempt %lu - next server in %lu s",
                  static_cast<unsigned long>(s.attempt),
                  static_cast<unsigned long>(s.seconds_left));
    return;
  }
  std::snprintf(out, out_size, "Attempt %lu", static_cast<unsigned long>(s.attempt));
}

// The last line: how to reach the System menu, and which board this is (what the robot program
// addresses it by). Two lines on a narrow page, one on a wide one.
inline void hint(const LVConnectionSplashModel &s, bool stacked, char *out, size_t out_size) {
  if (s.device_id[0] == '\0') {
    std::snprintf(out, out_size, "Long-press for System menu");
    return;
  }
  std::snprintf(out, out_size, "ID %s%sLong-press for System menu", s.device_id,
                stacked ? "\n" : "  -  ");
}

// Only the server being tried is shown (just after a drop, the one that connection used):
// the user cares where the board is looking now, not about the list it will rotate through.
inline size_t row_count(const LVConnectionSplashModel &s) {
  return s.candidate_count == 0 ? 0 : 1;
}

inline size_t row_candidate(const LVConnectionSplashModel &s, size_t /*row*/) {
  return s.current;
}

// The row is highlighted while something is actually being tried: not before the USB link is up.
inline bool row_is_current(const LVConnectionSplashModel &s, size_t row) {
  return s.usb_ready && row_candidate(s, row) == s.current;
}

// The server's name ("systemcore-usb0") and address ("172.27.0.1"). The name is cut to fit
// kRowTextMax rather than overflowing; a missing label is shown as "?".
inline void row_label(const LVConnectionSplashModel &s, size_t row, char *out, size_t out_size) {
  const size_t i = row_candidate(s, row);
  const char *label =
      (i < s.candidate_count && s.candidates[i].label != nullptr) ? s.candidates[i].label : "?";
  std::snprintf(out, out_size, "%s", label);
}

inline void row_address(const LVConnectionSplashModel &s, size_t row, char *out, size_t out_size) {
  const size_t i = row_candidate(s, row);
  std::snprintf(out, out_size, "%s", i < s.candidate_count ? s.candidates[i].ip : "");
}

}  // namespace lv_connection_splash
