#pragma once

#include <cstdint>

// Keeps a CANivore reading as unhealthy for a while after its error or drop counters last rose. The counters
// only ever tick up, and a bus with a flaky connector errors in bursts: without the hold a burst would flash
// red for a single hub update (about half a second) and be missed. Clock-free: callers pass the time. Host-
// tested by test_canivore_hold.

namespace canivore {

constexpr uint32_t kUnhealthyHoldMs = 5000;

class Hold {
public:
  // `error_seq` is systemcore_diag_canivore_t::error_seq, a count of the updates in which a counter rose.
  // The first call only records it: a counter that rose before anyone was looking says nothing now.
  bool unhealthy(uint32_t error_seq, uint32_t now_ms) {
    if (!seen_) {
      seen_ = true;
      seq_ = error_seq;
      return false;
    }
    if (error_seq != seq_) {
      seq_ = error_seq;
      until_ms_ = now_ms + kUnhealthyHoldMs;
      holding_ = true;
    }
    if (holding_ && static_cast<int32_t>(until_ms_ - now_ms) <= 0) {
      holding_ = false;
    }
    return holding_;
  }

  void reset() {
    seen_ = false;
    holding_ = false;
  }

private:
  bool seen_ = false;
  bool holding_ = false;
  uint32_t seq_ = 0;
  uint32_t until_ms_ = 0;
};

}  // namespace canivore
