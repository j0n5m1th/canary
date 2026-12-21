#pragma once

#include <cstdint>

#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "poll_rate_limiter.h"

// The poll skeleton every single-value NT4 widget shares: the NT4BoundTopic + PollRateLimiter pair,
// the constructor's topic copy, and the "did anything arrive, and is the limiter ready?" check that
// opens poll() -- which NT4BooleanBox, NT4ControlWordBoolBox, NT4VoltageView, NT4BandwidthView,
// NT4Pose2d, NT4ChassisVelocities, the KeyValues, NT4MatchTime, NT4ColorView and NT4NumericGauge<>
// (the gauges' base) each hold instead of the two members. A widget calls set() from its
// constructor, starts poll() with `if (!gate_.ready()) return;`, then reads through topic().
//
// It is only the shared *gate*, never the read: each widget still owns its own poll() body in its
// own object file, because poll() runs ~30k times/s and page_manager's thunk for it lives in SRAM.
// So everything here is a one-line inline forward into the two members it holds -- no heap, no
// virtuals, no vtable, and exactly the bytes the two members already cost.
class NT4PollGate {
public:
  // Defaults to kDefaultPollRateLimitMs -- see that constant's own doc comment
  // (poll_rate_limiter.h) for the reasoning.
  explicit NT4PollGate(uint32_t poll_rate_limit_ms) : rate_limiter_(poll_rate_limit_ms) {}

  // Call once from the widget's constructor with its topic name.
  void set(const char *topic) {
    topic_.set(topic);
  }

  // True when the widget should read and repaint: the first call, the first value, a changed value
  // (coalesced to one repaint per interval), or the limiter's slow idle refresh.
  bool ready() {
    return rate_limiter_.ready_on_change(uptime_ms(), topic_.generation());
  }

  // The time-only check (PollRateLimiter::ready) for a widget reading one of the board's own
  // sources instead of the topic: there is no generation to compare against there.
  bool ready_local() {
    return rate_limiter_.ready(uptime_ms());
  }

  // The bound topic: the widget's own reads (get_bool(), get_double(), get_raw(), ...) go here.
  NT4BoundTopic &topic() {
    return topic_;
  }

  // The topic name, for the lookups that take a name rather than the cached ref.
  const char *name() const {
    return topic_.name();
  }

private:
  NT4BoundTopic topic_;
  PollRateLimiter rate_limiter_;
};
