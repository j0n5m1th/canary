// The diagnostics page's value providers: device identity (firmware version, uptime), the NT4 /
// alerts link status strings, the board's IMU and touch readouts, and the network address and
// candidate state (read from network/usb_netif.cpp through its accessors). Kept out of the main loop's
// translation units on purpose: they run from SRAM, which is nearly full, and these are read a
// few times a second at most. Host builds use
// tests/fakes/fake_diagnostics.cpp instead of this file.

#include "diagnostics.h"

#include <string.h>

#include "board/board.h"
#include "cstr_copy.h"
#include "diagnostics_uptime.h"
#include "firmware_version.h"
#include "identity/device_identity.h"
#include "network/network_candidates.h"
#include "nt4/networktables_ws.h"
#include "pico/time.h"
#include "systemcore_diag/systemcore_diag_alerts.h"

bool diagnostics_provide_firmware_version(char *out, size_t out_size) {
  firmware_version_format(out, out_size);
  return true;
}

bool diagnostics_provide_uptime(char *out, size_t out_size) {
  diagnostics_format_uptime(time_us_64() / 1000000ull, out, out_size);
  return true;
}

// Copies a status string into a provider's out buffer (cstr_copy.h); always "has a value".
static bool copy_text_or_empty(char *out, size_t out_size, const char *src) {
  cstr_copy(out, out_size, src);
  return true;
}

bool diagnostics_provide_nt4_status(char *out, size_t out_size) {
  return copy_text_or_empty(out, out_size, nt4_status());
}

bool diagnostics_provide_nt4_diagnostics(char *out, size_t out_size) {
  return copy_text_or_empty(out, out_size, nt4_diagnostics());
}

bool diagnostics_provide_alerts_status(char *out, size_t out_size) {
  return copy_text_or_empty(out, out_size, systemcore_diag_alerts_status());
}

bool diagnostics_provide_orientation(char *out, size_t out_size) {
  return canary_board_diagnostics_orientation(out, out_size);
}

bool diagnostics_provide_touch_status(char *out, size_t out_size) {
  return canary_board_diagnostics_touch_status(out, out_size);
}

// The two providers that read the networking state usb_netif.cpp owns, through its accessors (network_candidates.h).

bool diagnostics_provide_usb_ip(char *out, size_t out_size) {
  // The device ID first: it is how the robot program addresses this board (docs/nt4-api.md).
  char ip[16];
  canary_netif_ip_text(ip, sizeof(ip));
  snprintf(out, out_size, "%s  %s", device_id(), ip);
  return true;
}

// Which network candidate is active, whether it is locked in or still being probed, how many candidates
// have been tried since boot and, while probing, how long until the next rotation: state the screen did
// not otherwise expose, so "just started trying tier 1" and "cycled through all three and never connected"
// can be told apart at a glance.
bool diagnostics_provide_network_diag(char *out, size_t out_size) {
  NetworkProbeState state;
  canary_network_state(&state);
  const NetworkCandidate &candidate = g_network_candidates[state.index];
  if (state.locked) {
    snprintf(out, out_size, "%s locked (#%lu)", candidate.label, (unsigned long)state.attempts);
    return true;
  }
  const int64_t remaining_us = state.microseconds_left;
  const long remaining_s = remaining_us > 0 ? static_cast<long>(remaining_us / 1000000) : 0;
  snprintf(out, out_size, "%s #%lu (%lds left)", candidate.label, (unsigned long)state.attempts,
           remaining_s);
  return true;
}
