#include "uptime_ms.h"
#include "robot_contact/robot_contact.h"

#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "poll_rate_limiter.h"
#include "robot_contact/robot_contact_lock.h"

// Flash-resident (not in ld/default_text_excludes.incl): the NT4 read runs a few times a second at
// most. The hot reads are the inline ones in robot_contact.h.

using namespace robot_contact;

namespace {

// The Robot enabling or the FMS attaching happens at human timescales, so a few ControlWord reads a
// second is plenty and keeps the NT4 lookup off the hot path.
constexpr uint32_t kPollMs = 250;

}  // namespace

void robot_contact_init() {
  nt4_subscribe_permanent(kControlWordTopic);
}

void robot_contact_poll() {
  static PollRateLimiter s_limiter(kPollMs);
  static nt4_topic_ref_t s_ref;
  static uint32_t s_generation;
  // The ControlWord's stamp as of the last pass made while NT4 was down. A topic's last value
  // survives a disconnect, so after a reconnect it is the Robot's state only once it has been stored
  // again: until then the Robot is unknown (and the lock holds for the grace), never the old word.
  static uint32_t s_stale_generation;
  static bool s_was_connected;
  static RobotContactLock s_lock;
  // The lock must not wait for the next tick when the Robot enables, so a new ControlWord value is
  // read at once (one cheap lookup per iteration); the clocks inside the lock (the grace after
  // connecting, the hold after a drop) run on the 250 ms tick.
  const uint32_t now_ms = uptime_ms();
  const uint32_t generation = nt4_value_generation_ref(&s_ref, kControlWordTopic);
  const bool value_moved = generation != s_generation;
  const bool connected = nt4_is_connected();
  // A new connection is evaluated at once too, not on the next tick: the unknown-Robot lock must
  // already hold when the first touch after connecting arrives.
  const bool connection_moved = connected != s_was_connected;
  if (!value_moved && !connection_moved && !s_limiter.ready(now_ms)) {
    return;
  }
  s_generation = generation;
  s_was_connected = connected;
  if (!connected) {
    s_stale_generation = generation;
  }

  uint8_t raw[kControlWordBytes];
  size_t length = 0;
  const bool fresh = connected && generation != s_stale_generation;
  const bool have_value =
      fresh && nt4_get_raw_ref(&s_ref, kControlWordTopic, raw, sizeof(raw), &length);
  detail::g_state =
      robot_state_from_control_word(have_value ? raw : nullptr, have_value ? length : 0);

  const bool locked = s_lock.update(now_ms, connected, detail::g_state);
  if (locked != detail::g_locked) {
    detail::g_locked = locked;
    debug_log_linef("[Contact] touch input %s (robot %s)", locked ? "disabled" : "enabled",
                    locked ? "enabled or not yet known" : "disabled or unreachable");
  }
}
