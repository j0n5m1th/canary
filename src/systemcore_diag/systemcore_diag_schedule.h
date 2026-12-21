#pragma once

#include <cstdint>

namespace systemcore_diag_schedule {

constexpr uint32_t kPhonehomeIntervalMs = 5000;
constexpr uint32_t kHubRetryMs = 3000;
constexpr uint32_t kDiagnosticsLogIntervalMs = 4000;
// An open hub link is pinged this often (the hub sends nothing on a quiet link). The session drops
// it when nothing at all has arrived for WS_SESSION_READ_TIMEOUT_MS (ws_session.h): three missed
// pings.
constexpr uint32_t kHubPingIntervalMs = 30000;

// A connect that is neither accepted nor refused is dropped this long after it began, not left to lwIP's
// own give-up (about 85 s of SYN retries).
constexpr uint32_t kHubConnectTimeoutMs = 10000;

enum class HubState { kIdle, kConnecting, kWaitHttp, kOpen, kRetry };
enum class HubAction { kWait, kBeginConnect, kReturnToIdle };

// The state a connect attempt that fails before any connection exists (a bad address, no free pcb,
// tcp_connect refusing) must leave behind. Never kIdle: kIdle begins an attempt on every poll, so a
// failure parked there would retry tens of thousands of times a second instead of every kHubRetryMs.
constexpr HubState state_after_failed_attempt() {
  return HubState::kRetry;
}

// These take uptime_ms() values (uint32, wraps every 49.7 days): the signed difference is right
// across the wrap.
inline bool reached(uint32_t now_ms, uint32_t at_ms) {
  return static_cast<int32_t>(now_ms - at_ms) >= 0;
}

inline bool hub_ping_due(uint32_t now_ms, uint32_t last_ping_ms) {
  return static_cast<int32_t>(now_ms - last_ping_ms) >= static_cast<int32_t>(kHubPingIntervalMs);
}

inline bool hub_connect_timed_out(HubState state, uint32_t now_ms, uint32_t since_ms) {
  return state == HubState::kConnecting &&
         static_cast<int32_t>(now_ms - since_ms) >= static_cast<int32_t>(kHubConnectTimeoutMs);
}

inline bool deadline_due(int64_t time_until_deadline_us) {
  return time_until_deadline_us <= 0;
}

// A phone-home reply is genuine only if it came from the NT4 server the query was sent to. Both
// are IPv4 addresses in network byte order (lwIP's ip4_addr_get_u32()); 0 means "no server known"
// and never matches, so an unparsable server address accepts nothing. The reply's source port is
// not checked: the protocol notes give it only as 5808/5809, so it is not known to be fixed.
inline bool phonehome_reply_source_ok(uint32_t source_addr, uint32_t server_addr) {
  return server_addr != 0 && source_addr == server_addr;
}

inline HubAction hub_poll_action(bool main_nt4_connected, HubState state, bool retry_due) {
  if (!main_nt4_connected) {
    return state == HubState::kIdle ? HubAction::kWait : HubAction::kReturnToIdle;
  }

  if (state == HubState::kIdle || (state == HubState::kRetry && retry_due)) {
    return HubAction::kBeginConnect;
  }
  return HubAction::kWait;
}

}  // namespace systemcore_diag_schedule
