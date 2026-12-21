#pragma once

#include <cstddef>
#include <cstdint>

#include "lwip/err.h"
#include "systemcore_diag_protocol.h"
#include "systemcore_diag_schedule.h"

// The Hub link: this Board's one connection to the Systemcore's internal NT4 hub (port 6810), as the rest
// of the Systemcore client sees it. The interface of systemcore_diag_client.cpp, whose implementation is
// the SRAM-resident receive path, the on-demand subscribes and the keepalive (the Demand group stepping is
// hub_demand.h's). What sits on the link is its own module and goes through here: the alerts subscription
// (systemcore_diag_alerts.h), the package alert publisher (systemcore_diag_pkg_alert.h), the readout
// providers (systemcore_diag_providers.cpp) and the cold diagnostics logging.

namespace hub_link {

// The largest NT4 message a sender builds: one subscribe request, or one package-alert publish or value
// message. Every sender builds its payload into a buffer this wide, and the link wraps it in a WebSocket
// frame (kTxBuf + 64 bytes).
constexpr size_t kTxBuf = 160;

// The Hub's TCP port.
constexpr uint16_t kPort = 6810;

// The link's state machine state (kOpen once the WebSocket handshake is done; systemcore_diag_hub_open()
// in systemcore_diag_client.h answers that for callers outside this directory).
systemcore_diag_schedule::HubState state();

// One NT4 text or binary message as a WebSocket frame on the open link. ERR_OK queued; ERR_MEM the TCP send
// buffer is full and nothing was queued (the send is owed: the caller tries again from its next poll and
// keeps the link open, ws_session.h); anything else failed for good (the caller closes the link with
// close()).
err_t send_text(const char *payload, size_t len);
err_t send_binary(const uint8_t *payload, size_t len);

// One subscribe request for `count` topics (a distinct subuid each; options_json such as "{}"), with the
// same result.
err_t send_subscribe(const char *const *topics, size_t count, uint32_t subuid,
                     const char *options_json);

// Bytes straight onto the link, outside any frame (the HTTP upgrade request), with the same result.
err_t send_raw(const void *data, size_t len);

// The once-per-connection sends, in systemcore_diag_hub_open.cpp (flash: cold, run once per connection or
// again only after an ERR_MEM). Both return the send's result and are owed under ERR_MEM, so a call
// resumes where the refused one stopped. The upgrade request; the core topics, one request each (from_start:
// the handshake just finished, begin at the first topic and say so in the log; otherwise carry on from the
// topic that was refused, so one the hub accepted is never sent twice).
err_t send_upgrade_request();
err_t send_core_subscribes(bool from_start);

// Drop the link and schedule a retry (reason: what to log, nullptr for the silent return to idle). Every
// teardown goes through this; it also resets what lives and dies with a connection (the alerts
// subscription, the package alert's topics).
void close(const char *reason);

// A widget on screen wants this on-demand Demand group of the hub subscribed (the link reads the demand
// each poll and subscribes or lets go accordingly), and whether a group is subscribed right now. Only
// systemcore_diag_providers.cpp asks for a group (from the one place that reads an on-demand topic: the
// topic names its group); only the diagnostics logging asks whether one is subscribed.
void want(systemcore_diag_group_t group);
bool demand_subscribed(systemcore_diag_group_t group);

// A Demand group is being subscribed or let go: its paced replies must stay small, so nothing else
// subscribes meanwhile.
bool demand_busy();

}  // namespace hub_link
