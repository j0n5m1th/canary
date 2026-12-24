// The "Connecting" page's data: fills the splash widget's own model (see
// widgets/lv_connection_splash_format.h) from the network-candidate rotation
// in network/usb_netif.cpp, the USB link state and the NT4 client. Flash-resident:
// The main loop's files run from SRAM, which is nearly full, and this is read a few times a second.
// Host builds use tests/fakes/fake_diagnostics.cpp instead.

#include "diagnostics_splash.h"

#include <cstdio>

#include "widgets/nothrow_new.h"

#include "identity/device_identity.h"
#include "network/network_candidates.h"
#include "nt4/networktables_ws.h"
#include "tusb.h"
#include "widgets/lv_connection_splash.h"

namespace {

// The client's transport phase in the splash's own vocabulary: the widget's wording
// compares those enumerators, not nt4_status()'s display strings.
LVConnectionSplashState splash_state(nt4_state_t state) {
  switch (state) {
    case NT4_CONNECTING:
      return LVConnectionSplashState::kConnecting;
    case NT4_WAIT_HTTP:
      return LVConnectionSplashState::kWaitingHttp;
    case NT4_OPEN:
      return LVConnectionSplashState::kConnected;
    case NT4_RETRY:
      return LVConnectionSplashState::kRetrying;
    case NT4_IDLE:
      return LVConnectionSplashState::kIdle;
  }
  // No default: on the labels above: -Werror=switch fails the build if
  // nt4_state_t gains an enumerator, so this line stays unreachable.
  return LVConnectionSplashState::kIdle;
}

void connection_splash_fetch(LVConnectionSplashModel *out) {
  NetworkProbeState probe;
  canary_network_state(&probe);

  *out = LVConnectionSplashModel{};
  std::snprintf(out->device_id, sizeof(out->device_id), "%s", device_id());
  out->reconnecting = probe.has_connected;
  out->usb_ready = tud_ready();
  out->candidate_count = (uint8_t)kNetworkCandidateCount;
  out->current = (uint8_t)probe.index;
  out->attempt = nt4_connect_attempts();
  out->seconds_left = (probe.locked || probe.microseconds_left <= 0)
                          ? 0
                          : (uint32_t)(probe.microseconds_left / 1000000);
  out->state = splash_state(nt4_state());
  for (size_t i = 0; i < kNetworkCandidateCount && i < LVConnectionSplashModel::kMaxServers; ++i) {
    out->candidates[i].label = g_network_candidates[i].label;
    ip4addr_ntoa_r(&g_network_candidates[i].server_ip, out->candidates[i].ip,
                   sizeof(out->candidates[i].ip));
  }
}

}  // namespace

LVConnectionSplash *connection_splash_create(lv_obj_t *parent) {
  return new (kNoThrow) LVConnectionSplash(parent, &connection_splash_fetch);
}
