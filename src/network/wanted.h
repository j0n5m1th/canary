#pragma once

#include <cstdint>

// Wanted: the claim readers make on a data source, "somebody still wants this". A source that is not
// Wanted starts no new traffic; keeping its last reading is up to the source. Pure, clock-free logic: the caller supplies
// the uptime in milliseconds, so the timing rules are host-testable without lwIP. Used by HttpPoller
// (one claim per HTTP client, through http_poll_schedule.h's Schedule) and by hub_demand.h (one claim per
// hub topic group).
//
// Each want() keeps the claim alive for the duration the caller gives it, so a widget that keeps reading
// keeps the traffic going, and a source nobody is reading any more -- its page is not up, nothing calls
// want() -- stops asking the network entirely rather than keeping a reading warm.
//
// The deadline is a uint32 of milliseconds compared by the signed difference, the wrap-safe fold for a
// deadline less than 2^31 ms (~24.8 days) away. It is folded once per poll, by expire(), and never left
// holding an elapsed value: once the clock has wrapped past an expired deadline by 2^31 ms the fold
// flips sign and the stale deadline reads as a future one, which would start traffic nobody asked for.
// That is also why the claim needs its own ever_wanted flag rather than a "fold the deadline to a
// sentinel" trick: the flag must be set exactly by want() and cleared exactly by expiry, or a fresh poll
// at a large uptime would find a zeroed or stale deadline on the wanted side of the fold.
//
// Packed: SRAM is nearly full and a client keeps these in .bss. Separate file-statics were free of
// padding -- the linker pools globals by size, so three bools cost 3 bytes total -- and a plain struct
// would pay the padding a single object cannot share. Packed restores the exact byte count (5 per
// claim), trading one unaligned uint32 read per poll for it: safe on the M33, and nothing in the SDK
// enables the unaligned-access trap. Header-only inline members, like hub_demand.h: state this small is
// not worth a translation unit of its own.
//
// An object of a packed class that is a file-static is also declared alignas(1) at its call site:
// packed alone shrinks the size, but GCC's ARM backend still raises such a variable's alignment back to
// the word at -O2, and the linker then inserts fill after every one. The object-level alignas(1) marks
// the alignment as chosen, which skips the raise, and the object then packs into .bss without any gaps.

#if defined(__GNUC__)
#define NETWORK_PACKED __attribute__((packed))
#else
#define NETWORK_PACKED  // host tests: layout is the firmware's business, not the logic's
#endif

namespace network {

class NETWORK_PACKED Wanted {
public:
  // A widget that reads the source calls it every time it polls: the claim stays alive until
  // wanted_for_ms after now_ms.
  void want(uint32_t now_ms, uint32_t wanted_for_ms) {
    wanted_until_ms_ = now_ms + wanted_for_ms;
    ever_wanted_ = true;
  }

  // An expired claim becomes "not wanted" here, once per poll (see the wrap note above). The deadline
  // itself is kept as it was: ever_wanted_ is what wanted() reads, and a fresh want() overwrites it.
  void expire(uint32_t now_ms) {
    if (ever_wanted_ && static_cast<int32_t>(now_ms - wanted_until_ms_) >= 0) {
      ever_wanted_ = false;
    }
  }

  // What a client gates its traffic on, after expire() has run for this pass.
  bool wanted() const {
    return ever_wanted_;
  }

  // Start over: no claim. A want() afterwards is wanted at once.
  void abort() {
    wanted_until_ms_ = 0;
    ever_wanted_ = false;
  }

private:
  uint32_t wanted_until_ms_ = 0;
  bool ever_wanted_ = false;
};

#if defined(__GNUC__)
static_assert(sizeof(Wanted) == 5, "the packed claim is 5 bytes: SRAM is nearly full");
#endif

}  // namespace network
