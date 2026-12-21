#pragma once

#include <cstdint>

// The Systemcore's alerts as read from the Hub: the /Netcomm/Alerts/ prefix subscription of each Hub
// session and the snapshot sweep that follows it (the alert table and the id map are alerts/alerts_table.h
// and alerts/alerts_hub.h). Flash-resident (systemcore_diag_alerts.cpp); the Hub link (hub_link.h) tells it
// when a session opens and closes, and the Hub client's cold poll drives it.

namespace hub_alerts {

// A Hub session just opened (now_ms: the uptime): the subscription goes out a little later, so its reply
// never shares one of the hub's batched frames with the core subscriptions' replies.
void on_open(uint32_t now_ms);

// The session closed: the alert topic ids die with it. The table itself is kept: what was last known
// stays on screen until the next snapshot replaces it.
void on_close();

// Sends the subscription when due, and, once the hub has had time to answer, drops whatever the snapshot
// did not mention.
void poll();

// The snapshot of this session has been taken: the alert table is current, so the package alert may be
// written to it and published (systemcore_diag_pkg_alert.cpp waits for this).
bool swept();

}  // namespace hub_alerts

// Where the Systemcore's alerts come from: the hub's /Netcomm/Alerts/ topics (alerts/alerts_hub.h), kept in
// alerts/alerts_table.h's table. "Idle" before the main NT4 connection is up, "Connecting" while the hub
// connects or the alert snapshot is being taken, "Connected" once it has been, "Retrying" after the hub
// connection dropped. The Diagnostics page shows it.
const char *systemcore_diag_alerts_status();
