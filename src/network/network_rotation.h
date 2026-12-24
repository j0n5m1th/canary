#pragma once

#include <stddef.h>
#include <stdint.h>

// The rotation through the network candidates (network_candidates.h): the board
// tries each address in turn for kCandidateTimeoutMs, and while an NT4 connection
// is up, or has only just dropped, it locks on that one. A link down for
// kUnlockAfterMs unlocks it: the host may have given this board's adapter another
// name, and with it another address, while the board stayed powered (a Systemcore
// reboot, ADR 0020). Pure logic -- no lwIP, no clock: every time is
// passed in, so it is host-tested (tests/network/test_network_rotation.cpp).
// usb_netif.cpp owns the instance and does the netif / NT4 work each step asks for.

namespace network_rotation {

// How long one candidate is given to reach an NT4 server before the next is tried.
constexpr uint32_t kCandidateTimeoutMs = 8000;

// How long a locked candidate may stay disconnected before the rotation resumes: longer than a
// robot-code restart usually takes, so that one reconnects where it was.
constexpr uint32_t kUnlockAfterMs = 30000;

enum class Step : uint8_t {
  kNone,     // keep waiting
  kLocked,   // NT4 connected: this candidate is the one (reported once)
  kAdvance,  // the candidate's time, or a lock's, ran out: apply next_index()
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

  // Call every main-loop iteration. Locks on a connection; otherwise asks for the next
  // candidate once the current one's time is up, or, if locked, once the link has been
  // down for kUnlockAfterMs.
  Step poll(bool nt4_connected, uint32_t now_ms) {
    if (nt4_connected) {
      down_ = false;
      if (locked_) {
        return Step::kNone;
      }
      locked_ = true;
      has_connected_ = true;
      return Step::kLocked;
    }
    if (locked_) {
      if (!down_) {
        down_ = true;
        down_since_ms_ = now_ms;
      }
      if (now_ms - down_since_ms_ < kUnlockAfterMs) {
        return Step::kNone;
      }
      locked_ = false;
      down_ = false;
      return Step::kAdvance;
    }
    return ms_left(now_ms) <= 0 ? Step::kAdvance : Step::kNone;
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
  // Whether a connection has ever been up, locked or not.
  bool has_connected() const {
    return has_connected_;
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
  bool has_connected_ = false;
  bool down_ = false;  // locked and disconnected, since down_since_ms_
  uint32_t down_since_ms_ = 0;
  uint32_t deadline_ms_ = 0;
  uint32_t attempts_ = 0;
};

}  // namespace network_rotation
