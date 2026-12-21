#include "nt4_clock_sync.h"

static bool s_has_offset = false;
static int64_t s_offset_us = 0;

static bool s_has_best_rtt = false;
static uint64_t s_best_rtt_us = 0;
static uint64_t s_best_rtt_at_us = 0;  // local time the best sample was taken.

// Pings sent and not yet answered (oldest overwritten first).
static uint64_t s_pending_ping_us[NT4_CLOCK_SYNC_MAX_PENDING_PINGS];
static bool s_pending_used[NT4_CLOCK_SYNC_MAX_PENDING_PINGS];
static unsigned s_pending_next = 0;

void nt4_clock_sync_reset(void) {
  s_has_offset = false;
  s_offset_us = 0;
  s_has_best_rtt = false;
  s_best_rtt_us = 0;
  s_best_rtt_at_us = 0;
  for (unsigned i = 0; i < NT4_CLOCK_SYNC_MAX_PENDING_PINGS; ++i) {
    s_pending_used[i] = false;
  }
  s_pending_next = 0;
}

void nt4_clock_sync_note_ping_sent(uint64_t local_time_us) {
  s_pending_ping_us[s_pending_next] = local_time_us;
  s_pending_used[s_pending_next] = true;
  s_pending_next = (s_pending_next + 1) % NT4_CLOCK_SYNC_MAX_PENDING_PINGS;
}

// Consumes the outstanding ping with this timestamp; false if there is none.
static bool take_pending_ping(uint64_t local_time_us) {
  for (unsigned i = 0; i < NT4_CLOCK_SYNC_MAX_PENDING_PINGS; ++i) {
    if (s_pending_used[i] && s_pending_ping_us[i] == local_time_us) {
      s_pending_used[i] = false;
      return true;
    }
  }
  return false;
}

void nt4_clock_sync_on_pong(uint64_t server_time_us, int64_t echoed_local_time_us,
                            uint64_t now_local_us) {
  if (echoed_local_time_us < 0 || (uint64_t)echoed_local_time_us > now_local_us) {
    return;  // malformed or out-of-order -- not a real measurement.
  }
  // Keep every int64 conversion/sum below safe from overflow.
  if (now_local_us > NT4_CLOCK_SYNC_MAX_TIME_US || server_time_us > NT4_CLOCK_SYNC_MAX_TIME_US) {
    return;
  }
  // Only a reply to a ping this client actually sent (and has not been answered yet) counts:
  // an unsolicited or replayed id=-1 record must not be able to steer the estimate.
  if (!take_pending_ping((uint64_t)echoed_local_time_us)) {
    return;
  }

  const uint64_t rtt_us = now_local_us - (uint64_t)echoed_local_time_us;
  if (rtt_us > NT4_CLOCK_SYNC_MAX_RTT_US) {
    return;  // implausibly slow -- not a usable measurement.
  }
  // Only an improved (smaller) RTT updates the estimate, but the best sample ages out so one
  // early lucky/bad sample cannot pin the offset for the whole connection.
  const bool best_is_fresh =
      s_has_best_rtt && now_local_us - s_best_rtt_at_us < NT4_CLOCK_SYNC_BEST_RTT_MAX_AGE_US;
  if (best_is_fresh && rtt_us >= s_best_rtt_us) {
    return;
  }
  s_has_best_rtt = true;
  s_best_rtt_us = rtt_us;
  s_best_rtt_at_us = now_local_us;

  // "the client shall use the timestamp in the message plus 1/2 the RTT
  // as the server time equivalent to the current local time" (NT4.1
  // spec, "Timestamps").
  const uint64_t server_time_now_estimate = server_time_us + rtt_us / 2;
  s_offset_us = (int64_t)server_time_now_estimate - (int64_t)now_local_us;
  s_has_offset = true;
}

bool nt4_clock_sync_has_offset(void) {
  return s_has_offset;
}

uint64_t nt4_clock_sync_to_server_time(uint64_t local_time_us) {
  if (!s_has_offset) {
    return local_time_us;
  }
  return (uint64_t)((int64_t)local_time_us + s_offset_us);
}
