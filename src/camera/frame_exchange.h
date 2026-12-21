// The camera frame handoff between the cores: two buffers, each in exactly one state (Free,
// Filling, Ready, Decoding), every transition under one lock. core0 fills a buffer from the HTTP
// stream and hands it over; core1 takes the newest Ready one, decodes it and gives it back (ADR
// 0012). Pure, header-only and templated on a Port, so the same code runs on both cores with no
// indirection per frame and is host-tested with a fake lock:
//
//   struct Port {
//     uint32_t acquire();          // take the lock (blocking), return what release() needs
//     void release(uint32_t);      // drop it
//     void wake();                 // tell core1 a frame is Ready (__sev); outside the lock
//   };
//
// Policy: the newest frame wins. A frame handed off while an older one is still Ready (core1 has
// not started on it) supersedes it, and that older frame counts as dropped. A frame is never
// taken from under core1: only Ready buffers change hands, and a Decoding one stays put until
// core1 calls finish().
//
// Threading: claim_fill(), fill_buffer(), hand_off(), open() and release_idle() are core0's;
// take_newest() and finish() are core1's; any_decoding() is for core0 after a close.
#pragma once

#include <stddef.h>
#include <stdint.h>

template <class Port>
class FrameExchange {
public:
  enum State : uint8_t { kFree, kFilling, kReady, kDecoding };

  // A frame core1 owns until it calls finish(slot). `buffer` is null when nothing was Ready.
  struct Frame {
    const uint8_t *buffer;
    size_t size;
    int slot;
  };

  struct HandOff {
    // The buffer the parser continues into, or null when both are busy (it then skips frames).
    uint8_t *next_buffer;
    // An older Ready frame was superseded unseen by core1: count it as dropped.
    bool dropped_older;
  };

  Port &port() {
    return port_;
  }
  const Port &port() const {
    return port_;
  }

  // Starts a stream over two buffers, both Free. The sequence counter keeps counting across
  // streams (only the order within one matters).
  void open(uint8_t *a, uint8_t *b) {
    slots_[0] = {a, 0, 0, kFree};
    slots_[1] = {b, 0, 0, kFree};
    fill_ = -1;
  }

  // The buffer the parser is filling, or null.
  uint8_t *fill_buffer() const {
    return fill_ >= 0 ? slots_[fill_].buffer : nullptr;
  }

  // Gives the parser a free buffer if it has none. Returns the buffer when this call claimed one,
  // null when it already had one or none is free. Safe mid-frame: the parser keeps skipping the
  // frame it started without one.
  uint8_t *claim_fill() {
    if (fill_ >= 0) {
      return nullptr;
    }
    const uint32_t saved = port_.acquire();
    for (int i = 0; i < 2; ++i) {
      if (slots_[i].state == kFree && slots_[i].buffer != nullptr) {
        slots_[i].state = kFilling;
        fill_ = i;
        break;
      }
    }
    port_.release(saved);
    return fill_ >= 0 ? slots_[fill_].buffer : nullptr;
  }

  // A complete frame of `size` bytes is in the fill buffer: make it Ready for core1 and move the
  // parser onto the other buffer if that is free, or holds only an older Ready frame this one
  // supersedes. Requires a fill buffer.
  HandOff hand_off(size_t size) {
    const int done = fill_;
    const int other = 1 - done;
    HandOff result = {nullptr, false};
    const uint32_t saved = port_.acquire();
    slots_[done].size = size;
    slots_[done].sequence = ++sequence_;
    slots_[done].state = kReady;
    if (slots_[other].state == kReady) {
      slots_[other].state = kFree;
      result.dropped_older = true;
    }
    if (slots_[other].state == kFree) {
      slots_[other].state = kFilling;
      fill_ = other;
    } else {
      fill_ = -1;
    }
    port_.release(saved);
    port_.wake();
    result.next_buffer = fill_ >= 0 ? slots_[fill_].buffer : nullptr;
    return result;
  }

  // core1: the newest Ready frame, now Decoding; buffer is null if none is Ready.
  Frame take_newest() {
    int pick = -1;
    const uint32_t saved = port_.acquire();
    for (int i = 0; i < 2; ++i) {
      if (slots_[i].state == kReady &&
          (pick < 0 || (int32_t)(slots_[i].sequence - slots_[pick].sequence) > 0)) {
        pick = i;
      }
    }
    if (pick >= 0) {
      slots_[pick].state = kDecoding;
    }
    port_.release(saved);
    if (pick < 0) {
      return {nullptr, 0, -1};
    }
    return {slots_[pick].buffer, slots_[pick].size, pick};
  }

  // core1: done with the frame take_newest() returned.
  void finish(int slot) {
    const uint32_t saved = port_.acquire();
    slots_[slot].state = kFree;
    port_.release(saved);
  }

  // Close, one pass: takes back every buffer core1 has not started on (Free, no buffer) and
  // returns true while one is still Decoding. That one keeps its state and buffer, so a close
  // that gives up waiting strands it until core1's finish(); callers retry until false or a
  // deadline.
  bool release_idle() {
    bool decoding = false;
    const uint32_t saved = port_.acquire();
    for (Slot &slot : slots_) {
      if (slot.state == kDecoding) {
        decoding = true;
      } else {
        slot.state = kFree;
        slot.buffer = nullptr;
      }
    }
    port_.release(saved);
    fill_ = -1;
    return decoding;
  }

  bool any_decoding() {
    const uint32_t saved = port_.acquire();
    const bool decoding = slots_[0].state == kDecoding || slots_[1].state == kDecoding;
    port_.release(saved);
    return decoding;
  }

private:
  struct Slot {
    uint8_t *buffer;
    size_t size;
    uint32_t sequence;
    volatile State state;
  };

  Slot slots_[2] = {};
  uint32_t sequence_ = 0;
  int fill_ = -1;  // core0 only
  Port port_ = {};
};
