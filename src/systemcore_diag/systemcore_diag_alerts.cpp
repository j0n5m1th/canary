// The Systemcore's alerts as read from the Hub (systemcore_diag_alerts.h): /Netcomm/Alerts/..., read from
// the Hub instead of from TCP 1740, which is the Driver Station's channel (the board polling it every
// second kicked the real Driver Station off). One prefix subscription per Hub session: the alert set is
// small and the Pre-Match page's Alert Count needs it all the time, so it is not an on-demand group. It is
// sent a little after the core subscribes, so the two replies never share one of the hub's batched frames,
// and once the hub has had time to answer, whatever the snapshot did not mention is dropped. Cold code, so
// its own flash-resident object like the rest of this directory outside systemcore_diag_client.cpp.

#include "systemcore_diag_alerts.h"

#include "alerts/alerts_hub.h"
#include "alerts/alerts_table.h"
#include "hub_link.h"
#include "systemcore_diag_pkg_alert.h"
#include "uptime_ms.h"

namespace {

constexpr uint32_t kAlertsSubscribeDelayMs = 500;
constexpr uint32_t kAlertsSnapshotMs = 3000;
bool s_alerts_subscribed;
bool s_alerts_swept;  // the snapshot was taken: the table is current
uint32_t s_alerts_subscribe_at_ms;
uint32_t s_alerts_sweep_at_ms;

}  // namespace

namespace hub_alerts {

void on_open(uint32_t now_ms) {
  s_alerts_subscribe_at_ms = now_ms + kAlertsSubscribeDelayMs;
}

void on_close() {
  alerts_hub_reset();
  s_alerts_subscribed = false;
  s_alerts_swept = false;
}

void poll() {
  if (hub_link::state() != systemcore_diag_schedule::HubState::kOpen) {
    return;
  }
  const uint32_t now = uptime_ms();
  if (!s_alerts_subscribed) {
    // Not while an on-demand group is being subscribed: its paced replies must stay small too.
    if (hub_link::demand_busy() || static_cast<int32_t>(now - s_alerts_subscribe_at_ms) < 0) {
      return;
    }
    static const char *const kPrefix[] = {ALERTS_HUB_PREFIX};
    const err_t err = hub_link::send_subscribe(kPrefix, 1, ALERTS_HUB_SUBUID, "{\"prefix\":true}");
    if (err == ERR_MEM) {
      return;  // owed: the next poll subscribes again
    }
    if (err != ERR_OK) {
      hub_link::close("alerts subscribe send failed");
      return;
    }
    // Replies arrive in a later receive callback, never during the send: start the snapshot once the
    // subscribe is queued, not on every refused attempt.
    alerts_hub_reset();
    alerts_table_begin_snapshot();
    s_alerts_subscribed = true;
    s_alerts_sweep_at_ms = now + kAlertsSnapshotMs;
    return;
  }
  if (!s_alerts_swept && static_cast<int32_t>(now - s_alerts_sweep_at_ms) >= 0) {
    // Everything the hub still has was announced by now: an entry it did not mention is gone from the robot.
    // This board's own package alert is not the hub's to mention (apply_local): keep it.
    systemcore_diag_pkg_alert_apply_local();
    alerts_table_end_snapshot();
    s_alerts_swept = true;
  }
}

bool swept() {
  return s_alerts_swept;
}

}  // namespace hub_alerts

const char *systemcore_diag_alerts_status() {
  switch (hub_link::state()) {
    case systemcore_diag_schedule::HubState::kIdle:
      return "Idle";
    case systemcore_diag_schedule::HubState::kRetry:
      return "Retrying";
    case systemcore_diag_schedule::HubState::kOpen:
      return s_alerts_swept ? "Connected" : "Connecting";
    case systemcore_diag_schedule::HubState::kConnecting:
    case systemcore_diag_schedule::HubState::kWaitHttp:
      break;
  }
  return "Connecting";
}
