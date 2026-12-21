#pragma once

#include <stddef.h>
#include <stdint.h>

// The rotation through the network candidates (network_candidates.h): the board
// tries each address in turn for kCandidateTimeoutMs, and once an NT4 connection
// has been up it locks on that one. Pure logic -- no lwIP, no clock: every time is
// passed in, so it is host-tested (tests/network/test_network_rotation.cpp).
// usb_netif.cpp owns the instance and does the netif / NT4 work each step asks for.

namespace network_rotation {

// How long one candidate is given to reach an NT4 server before the next is tried.
constexpr uint32_t kCandidateTimeoutMs = 8000;

enum class Step : uint8_t {
  kNone,     // keep waiting
  kLocked,   // NT4 connected: this candidate is the one (reported once)
  kAdvance,  // the timeout passed with no connection: apply next_index()
};

class Rotation {
public:
  explicit Rotation(size_t candidate_count) : count_(candidate_count) {}

  // A candidate has just been applied (the netif and NT4 client are pointed at it).
  void applied(size_t index, uint32_t now_ms) {
    index_ = index;
    deadline_ms_ = now_ms + kCandidateTimeoutMs;
    ++attempts_;
  }

  // Call every main-loop iteration. Locks on the first connection; otherwise asks for
  // the next candidate once the current one's time is up. Does nothing once locked.
  Step poll(bool nt4_connected, uint32_t now_ms) {
    if (locked_) {
      return Step::kNone;
    }
    if (nt4_connected) {
      locked_ = true;
      return Step::kLocked;
    }
    if (ms_left(now_ms) <= 0) {
      return Step::kAdvance;
    }
    return Step::kNone;
  }

  // The candidate to apply after an kAdvance.
  size_t next_index() const {
    return count_ == 0 ? 0 : (index_ + 1) % count_;
  }

  // Milliseconds until the next candidate is tried; negative once due. Meaningless
  // before the first applied().
  int32_t ms_left(uint32_t now_ms) const {
    return static_cast<int32_t>(deadline_ms_ - now_ms);
  }

  bool locked() const {
    return locked_;
  }
  size_t index() const {
    return index_;
  }
  // Candidates applied since boot (the first counts as attempt 1).
  uint32_t attempts() const {
    return attempts_;
  }

private:
  size_t count_;
  size_t index_ = 0;
  bool locked_ = false;
  uint32_t deadline_ms_ = 0;
  uint32_t attempts_ = 0;
};

}  // namespace network_rotation
