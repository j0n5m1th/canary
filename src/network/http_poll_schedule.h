#pragma once

#include <cstdint>

#include "network/wanted.h"

// The two deadlines an on-demand HTTP poll client keeps between its exchanges: whether readers still want
// the traffic (network::Wanted, wanted.h), and when the next request may go out. Pure, clock-free logic
// beside http_get.h: the caller supplies uptime_ms(), so the timing rules are host-testable without lwIP.
// HttpPoller (http_poller.h) keeps one Schedule per client and is its only user.
//
// The two deadlines answer different questions and are deliberately not merged into one "next try":
//
// Wanted is the readers' claim on the network. Each poll is a fresh TCP connection the Systemcore
// forwards, so a client no widget is reading must stop connecting entirely rather than keep a reading
// warm.
//
// next_at is the client's pacing between exchanges, and whoever ends an exchange sets it: a good
// reading waits out the refresh period, a failure the shorter retry. It survives the client ceasing
// to be wanted: the cadence runs when a reader returns. Keeping the last reading is the client's choice.
//
// next_at is a uint32 of milliseconds compared by the signed difference, folded once per poll at the top
// of the client's poll() and never left holding an elapsed value, for the reason wanted.h gives for the
// claim's deadline: it is folded to 0, the "due now" sentinel.
//
// Packed for the reason wanted.h gives (9 bytes scheduled).

namespace http_poll_schedule {

class NETWORK_PACKED Schedule : public network::Wanted {
public:
  // expire(), then fold an elapsed next_at into the "due now" 0, then report whether a request may
  // go out: still wanted and nothing scheduled. A client reads the answer once, at the top of its
  // poll, and lets its own checks below decide whether a request goes out this pass: a pass that
  // starts none (no link, an exchange still running) leaves a due schedule due for the next one.
  bool expire_and_due(uint32_t now_ms) {
    expire(now_ms);
    if (next_at_ms_ != 0 && static_cast<int32_t>(now_ms - next_at_ms_) >= 0) {
      next_at_ms_ = 0;
    }
    return wanted() && next_at_ms_ == 0;
  }

  // Nothing scheduled: due as soon as anything wants it. 0 is the sentinel for that, which is why
  // set_next_at() takes a deadline and the fold above is what turns it back.
  bool due() const {
    return next_at_ms_ == 0;
  }

  // Schedule the next exchange at an absolute uptime_ms() value, or ask straight away.
  void set_next_at(uint32_t ms) {
    next_at_ms_ = ms;
  }
  void clear_next_at() {
    next_at_ms_ = 0;
  }

  // Start over (client init): neither the claim nor the pacing deadline survives. Not named abort():
  // Wanted::abort() clears only the claim, and a same-named member here would hide it.
  void reset() {
    abort();
    next_at_ms_ = 0;
  }

private:
  uint32_t next_at_ms_ = 0;
};

#if defined(__GNUC__)
static_assert(sizeof(Schedule) == 9,
              "the packed schedule is 9 bytes: SRAM is nearly full (wanted.h)");
#endif

}  // namespace http_poll_schedule
