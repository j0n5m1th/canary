#pragma once

#include <cstdint>

// When the board saves a support bundle on its own: once, after an FMS match has ended. Pure (every time
// is passed in), host-tested (tests/log_store/test_log_auto_capture.cpp).
//
// A match is "an FMS-attached robot was enabled". It has ended when the robot has then stayed disabled
// for kSettleMs: the gap between autonomous and teleop is a few seconds of disabled, and a bundle must
// never be asked for while the robot may be enabled again. FMS may still be attached then (it stays
// until the Driver Station leaves), which is fine: the robot is disabled. One capture per match; a
// failed one is retried a couple of times, spaced apart, then given up.
//
// NOT TESTED WITH A REAL FMS: only with simulated matches (a ControlWord published to a Systemcore's NT4
// server, and the development-only /Canary/DevMatch topic). The timing here (kSettleMs) is a guess at a real
// field's behavior. See docs/internals/saved-logs.md.
namespace log_store {

class AutoCapture {
public:
  static constexpr uint32_t kSettleMs = 15000;
  static constexpr uint32_t kRetryGapMs = 30000;
  static constexpr uint8_t kAttempts = 3;

  // Call every poll. True on the call that should start a fetch.
  bool update(bool robot_known, bool enabled, bool fms_attached, bool systemcore_answering,
              bool busy, uint32_t now_ms) {
    if (!robot_known) {
      disabled_since_valid_ = false;
      return false;
    }
    if (enabled) {
      disabled_since_valid_ = false;
      if (fms_attached) {
        armed_ = true;  // a real match is running (again): a new capture is owed after it
        attempts_ = 0;
      }
      return false;
    }
    if (!disabled_since_valid_) {
      disabled_since_valid_ = true;
      disabled_since_ms_ = now_ms;
    }
    if (!armed_ || busy || !systemcore_answering)
      return false;
    if (now_ms - disabled_since_ms_ < kSettleMs)
      return false;
    if (attempts_ > 0 && static_cast<int32_t>(now_ms - retry_at_ms_) < 0)
      return false;
    ++attempts_;
    return true;
  }

  // How the fetch it asked for ended.
  void on_result(bool ok, uint32_t now_ms) {
    if (ok || attempts_ >= kAttempts) {
      armed_ = false;
      return;
    }
    retry_at_ms_ = now_ms + kRetryGapMs;
  }

  bool armed() const {
    return armed_;
  }

private:
  bool armed_ = false;
  bool disabled_since_valid_ = false;
  uint32_t disabled_since_ms_ = 0;
  uint32_t retry_at_ms_ = 0;
  uint8_t attempts_ = 0;
};

}  // namespace log_store
