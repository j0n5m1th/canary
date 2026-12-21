#pragma once

#include <cstdint>

#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_clock_sync.h"
#include "nt4/nt4_publish.h"
#include "robot_contact/robot_contact.h"

// The gate every widget write passes before it goes out: a value may be published only when the
// link is up, the clock offset is known (an unsynced timestamp would lose "largest timestamp
// wins" and the robot would ignore the write), a publisher exists (the pool may have been full)
// and the Robot-contact lock is off (robot_contact::locked(): the touchscreen is dropped while the
// robot is enabled, so a tap should not get here; this is the second guard). The widgets that grey
// themselves out (NT4Selectable's card) track the conditions one
// by one for display, but the send itself always asks this one predicate.
inline bool nt4_link_allows_publish(uint32_t pubuid) {
  return nt4_is_connected() && nt4_clock_sync_has_offset() && pubuid != NT4_INVALID_PUBUID &&
         !robot_contact::locked();
}

// The same gate as a tap handler uses it (NT4CommandButton, NT4ToggleSwitch): refused taps do
// nothing, not even visually.
//
// `logged` is the widget's once-per-episode flag: the first refused tap logs why (tag and topic
// name the widget), later ones stay quiet until a tap goes through and re-arms it.
inline bool nt4_tap_may_publish(bool &logged, const char *tag, const char *topic, uint32_t pubuid) {
  if (nt4_link_allows_publish(pubuid)) {
    logged = false;
    return true;
  }
  if (!logged) {
    logged = true;
    debug_log_trace_linef("[%s] %s: tap ignored (connected=%d synced=%d publisher=%d)", tag, topic,
                          nt4_is_connected() ? 1 : 0, nt4_clock_sync_has_offset() ? 1 : 0,
                          pubuid != NT4_INVALID_PUBUID ? 1 : 0);
  }
  return false;
}
