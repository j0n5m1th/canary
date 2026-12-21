#include "lwip_tcp_close.h"
#include "uptime_ms.h"
#include "systemcore_diag_client.h"
#include "hub_link.h"
#include "systemcore_diag_alerts.h"
#include "systemcore_diag_logging.h"
#include "systemcore_diag_phonehome.h"
#include "systemcore_diag_pkg_alert.h"

#include <cstdio>
#include <cstring>

#include "pico/stdlib.h"

#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/tcp.h"

#include "debug_log.h"
#include "network/tcp_queue.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_handshake.h"
#include "nt4/nt4_subscriptions.h"
#include "ws_session/ws_frame.h"
#include "ws_session/ws_session.h"
#include "hub_demand.h"
#include "systemcore_diag_protocol.h"
#include "systemcore_diag_schedule.h"

namespace {

// --- The Hub link (port 6810) ---------------------------------------------
// A second, independent, subscribe-only NT4-over-WebSocket client -- see
// systemcore_diag_protocol.h's header comment for why this can't share
// networktables_ws.c's shared topic table. Deliberately simpler than
// the main client: no topic table and no general publish path -- it subscribes to exactly
// kSystemcoreDiagTopicNames (an explicit list, not a "" prefix-subscribe-
// everything): the hub is a shared, undocumented server, so the board asks
// it only for the topics it shows (ADR 0016). The
// only values this connection ever sends are the package alert and its hub
// time ping, published from systemcore_diag_pkg_alert.cpp. This file is the SRAM-resident part of the Hub
// client (hub_link.h is its interface): the receive path, the core subscriptions, and the keepalive;
// hub_demand.h paces the Demand groups. Everything cold sits in its own flash-resident object
// (systemcore_diag_alerts.cpp, systemcore_diag_pkg_alert.cpp, systemcore_diag_hub_open.cpp, systemcore_diag_phonehome.cpp,
// systemcore_diag_logging.cpp), and the HTTP status clients are polled beside it through systemcore_clients.h, not from here.

// Sized off a real measurement, not a guess: subscribing to all 13 known
// topics (see kSystemcoreDiagTopicNames) in one request produces one
// combined 1338-byte announce-burst text frame -- comfortably the largest
// single frame this connection would ever see, and far too big to justify
// given the AMOLED164 target's tight RAM budget. The server replies to
// each subscribe request independently (confirmed live against a real
// Systemcore), so hub_send_subscribe() sends one topic per request instead
// of one combined request -- measured 95-128 bytes per reply. 256 leaves
// real margin over that.
// Measured on a real Systemcore with the on-demand topics subscribed: the hub batches the values that changed
// in one tick into one binary frame, up to ~540 bytes (the 236-byte IMU record alone nearly fills the old
// 256-byte buffer, and rode along with the faults the Factory page shows). A page with six readout cards
// on a real board then logged 700-750 byte frames being skipped twice a second against a 640-byte buffer
// (the IMU, faults, both interfaces and the CAN rates ready in one tick), so it is 1024. A frame bigger
// than this is still skipped whole (the session's skip rule, ws_session.c): it is sized for the usual
// batch, not the largest conceivable one.
// The alerts prefix subscription (alerts_hub.h) is the largest burst: with 28 alert topics the hub sent three
// announce frames of 1435, 1457 and 1259 bytes (it splits a reply at about 1.46 KB), so the buffer must hold
// one of those whole: 1536.
#define HUB_RX_BUF 1536

using systemcore_diag_schedule::HubAction;
using systemcore_diag_schedule::HubState;

HubState s_hub_state = HubState::kIdle;
struct tcp_pcb *s_hub_pcb;
uint32_t
    s_hub_retry_at_ms;  // when a kRetry attempt may begin (systemcore_diag_schedule::reached())
char s_hub_rx[HUB_RX_BUF];
// The WebSocket session on s_hub_rx (ws_session.h): the receive path, the frame loop, ping/pong,
// close and the read and upgrade timeouts. This client supplies the handlers below. Bound by
// systemcore_diag_client_init(); idle (and so inert) until hub_connected().
ws_session_t s_hub_ws;

// When the TCP connect began, for the connect deadline (hub_poll): the session only starts once the
// connection is open.
uint32_t s_hub_connect_started_ms;
// When the keepalive ping last went out (systemcore_diag_schedule.h).
uint32_t s_hub_last_ping_ms;

// Set when hub_close() had to tcp_abort() the pcb (tcp_close failed, which
// would otherwise leak it). A callback that did so must return ERR_ABRT.
bool s_hub_aborted;

// Which on-demand topic groups the widgets on screen want, and which of them are subscribed.
hub_demand::Demand s_demand;

// The next connect attempt, from kRetry, may begin kHubRetryMs from now.
void hub_retry_later() {
  s_hub_retry_at_ms = uptime_ms() + systemcore_diag_schedule::kHubRetryMs;
}

err_t hub_cb_result() {
  return lwip_tcp_callback_result(s_hub_aborted);
}

// Queued-or-failed classification: network/tcp_queue.h. ERR_MEM is the send buffer being full (nothing
// was queued: the send is owed and tried again, see ws_session.h); a hard tcp_output() error comes back
// as another error, and the link is closed (hub_link::close) -- correct, since a pcb that refuses
// tcp_output() that way is in trouble.
err_t hub_send(const void *data, size_t len) {
  if (s_hub_pcb == nullptr) {
    return ERR_CONN;
  }
  return tcp_queue_request(s_hub_pcb, data, len);
}

}  // namespace

// --- hub_link.h: what the rest of the Systemcore client sees of the link --------------------------

namespace hub_link {

err_t send_raw(const void *data, size_t len) {
  return hub_send(data, len);
}

HubState state() {
  return s_hub_state;
}

// One NT4 text or binary message as a WebSocket frame. Every message this client sends goes through these
// two. A message that does not fit its frame is ERR_VAL (it never will).
err_t send_text(const char *payload, size_t len) {
  uint8_t frame[kTxBuf + 64];
  const size_t frame_len = ws_build_text_frame(payload, len, frame, sizeof(frame));
  return frame_len != 0 ? hub_send(frame, frame_len) : static_cast<err_t>(ERR_VAL);
}

err_t send_binary(const uint8_t *payload, size_t len) {
  uint8_t frame[kTxBuf + 64];
  const size_t frame_len = ws_build_binary_frame(payload, len, frame, sizeof(frame));
  return frame_len != 0 ? hub_send(frame, frame_len) : static_cast<err_t>(ERR_VAL);
}

// One request per call (a distinct subuid each) rather than one request covering every topic -- see
// HUB_RX_BUF's own comment for why: the server replies to each subscribe independently, so this keeps
// every single announce reply as small as it can possibly be.
err_t send_subscribe(const char *const *topics, size_t count, uint32_t subuid,
                     const char *options_json) {
  char payload[kTxBuf];
  const size_t payload_len =
      nt4_subscribe_payload_build(topics, count, subuid, options_json, payload, sizeof(payload));
  return payload_len != 0 ? send_text(payload, payload_len) : static_cast<err_t>(ERR_VAL);
}

void close(const char *reason) {
  if (reason != nullptr) {
    // The same channels the Robot program's close_connection() uses (src/nt4/networktables_ws.c):
    // the bare UART line plus the primary debug-log channel (sequenced UART + UDP + the NT4 debug-log
    // sink). Trace-only here meant a hub disconnect's cause was visible only to a UDP capture; a close
    // is a once-per-disconnect lifecycle event, so the primary channel's blocking write is the right
    // one (debug_log.h).
    debug_log_uart_printf("[SystemcoreDiag] hub connection closed: %s\n", reason);
    debug_log_linef("[SystemcoreDiag] hub connection closed: %s\n", reason);
  }
  if (s_hub_pcb != nullptr) {
    s_hub_aborted = lwip_tcp_release(&s_hub_pcb);
  }
  ws_session_end(&s_hub_ws);
  s_demand.hub_closed();
  hub_alerts::on_close();
  // The topics died with the connection: the next one publishes them again, and measures the hub's clock again.
  systemcore_diag_pkg_hub_reset();
  for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
    systemcore_diag_invalidate_group(static_cast<systemcore_diag_group_t>(g));
  }
  s_hub_state = HubState::kRetry;
  hub_retry_later();
}

void want(systemcore_diag_group_t group) {
  s_demand.want(group, uptime_ms());
}

bool demand_subscribed(systemcore_diag_group_t group) {
  return s_demand.subscribed(group);
}

bool demand_busy() {
  return s_demand.busy();
}

}  // namespace hub_link

namespace {

// The sends the session keeps owed under ERR_MEM (ws_session_settle()); hub_ws_resend() rebuilds each.
enum : uint8_t { kOwedUpgrade = 1, kOwedCoreSubscribe = 2, kOwedPing = 4 };

err_t hub_send_one_unsubscribe(uint32_t subuid) {
  char payload[hub_link::kTxBuf];
  const size_t payload_len = nt4_unsubscribe_payload_build(subuid, payload, sizeof(payload));
  return payload_len != 0 ? hub_link::send_text(payload, payload_len) : static_cast<err_t>(ERR_VAL);
}

err_t hub_send_ping() {
  uint8_t frame[WS_CLIENT_FRAME_OVERHEAD_MAX];
  return hub_send(frame, ws_build_ping_frame(frame, sizeof(frame)));
}

// Follows the demand module (hub_demand.h), which sequences one group at a time and asks for one topic's
// request per call. A topic's subuid is its slot + 1, the same as the core topics', so each is unique for the
// life of the connection.
//
// Subscribing is paced, one topic per hub_demand::kSubscribeGapMs: the hub answers every request that
// arrives within one of its ~100 ms ticks with ONE text frame holding all their announces (measured: 20
// back-to-back subscribes came back as frames of 1479 and 808 bytes), and a frame bigger than HUB_RX_BUF is
// skipped whole -- its topics would then never be announced. One request per tick keeps every reply small.
static_assert(hub_demand::kOwedRetryMs == WS_SESSION_SEND_RETRY_MS,
              "an owed on-demand topic retries on the session's one retry delay");

// The one topic's request the demand module asks for.
hub_demand::Result hub_demand_send(hub_demand::Kind kind, size_t topic) {
  const uint32_t subuid = static_cast<uint32_t>(topic + 1);
  const err_t err =
      kind == hub_demand::Kind::kSubscribe
          ? hub_link::send_subscribe(kSystemcoreDiagTopicNames + topic, 1, subuid, "{}")
          : hub_send_one_unsubscribe(subuid);
  return err == ERR_OK    ? hub_demand::Result::kSent
         : err == ERR_MEM ? hub_demand::Result::kOwed
                          : hub_demand::Result::kFailed;
}

void hub_demand_poll() {
  if (!s_demand.step(uptime_ms(), s_hub_state == HubState::kOpen, hub_demand_send)) {
    hub_link::close("on-demand subscribe send failed");
  }
}

// A quiet hub link is pinged every kHubPingIntervalMs (the hub sends nothing on a quiet link); the
// session drops it when nothing at all has arrived for WS_SESSION_READ_TIMEOUT_MS.
void hub_keepalive_poll() {
  if (s_hub_state != HubState::kOpen) {
    return;
  }
  const uint32_t now = uptime_ms();
  if (!systemcore_diag_schedule::hub_ping_due(now, s_hub_last_ping_ms)) {
    return;
  }
  s_hub_last_ping_ms = now;  // a refused ping is owed to the session, not due again at once
  (void)ws_session_settle(&s_hub_ws, kOwedPing, hub_send_ping(), time_us_32(),
                          "keepalive ping send failed");
}

// --- this client's side of the WebSocket session (ws_session.h) ----------------------------------

err_t hub_ws_send(void *ctx, const void *data, size_t len) {
  (void)ctx;
  return hub_send(data, len);
}

err_t hub_ws_resend(void *ctx, uint8_t kind) {
  (void)ctx;
  switch (kind) {
    case kOwedUpgrade:
      return hub_link::send_upgrade_request();
    case kOwedCoreSubscribe:
      return hub_link::send_core_subscribes(false);
    default:
      return hub_send_ping();
  }
}

bool hub_ws_accept_upgrade(void *ctx, const char *head) {
  (void)ctx;
  return nt4_validate_upgrade_response(head);
}

void hub_ws_on_open(void *ctx) {
  (void)ctx;
  s_hub_state = HubState::kOpen;
  if (!ws_session_settle(&s_hub_ws, kOwedCoreSubscribe, hub_link::send_core_subscribes(true),
                         time_us_32(), "subscribe send failed")) {
    return;  // a hard send error closed the link
  }
  s_hub_last_ping_ms = uptime_ms();
  hub_alerts::on_open(s_hub_last_ping_ms);
}

void hub_ws_on_text(void *ctx, const char *payload, size_t len) {
  (void)ctx;
  systemcore_diag_protocol_ingest_text_frame(payload, len);
}

// Leading time-sync pongs (answers to the package-alert publisher's own ping) belong to that
// publisher's hub clock; the records after them are the topics' values.
void hub_ws_on_binary(void *ctx, const uint8_t *payload, size_t len) {
  (void)ctx;
  systemcore_diag_pkg_alert_ingest_binary(payload, len);
}

void hub_ws_on_close(void *ctx, const char *reason) {
  (void)ctx;
  hub_link::close(reason);
}

// No on_binary_stream: a frame bigger than HUB_RX_BUF is skipped whole.
const ws_session_ops_t kHubWsOps = {
    hub_ws_send,      hub_ws_resend, hub_ws_accept_upgrade, hub_ws_on_open,   hub_ws_on_text,
    hub_ws_on_binary, nullptr,       hub_ws_on_close,       "SystemcoreDiag",
};

err_t hub_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
  (void)arg;
  s_hub_aborted = false;
  if (p == nullptr) {
    hub_link::close("remote closed");
    return hub_cb_result();
  }
  if (err != ERR_OK) {
    pbuf_free(p);
    hub_link::close("recv error");
    return hub_cb_result();
  }
  // The session buffers, acknowledges and drains what arrived; it may close the link through
  // hub_ws_on_close() on the way (s_hub_aborted then says whether lwIP must be told ERR_ABRT).
  ws_session_receive(&s_hub_ws, pcb, p, time_us_32());
  pbuf_free(p);
  return hub_cb_result();
}

void hub_err(void *arg, err_t err) {
  (void)arg;
  debug_log_linef("[SystemcoreDiag] tcp_err %d", (int)err);
  s_hub_pcb = nullptr;  // already invalid -- see tcp_err()'s own contract
  hub_link::close("tcp_err");
}

err_t hub_connected(void *arg, struct tcp_pcb *pcb, err_t err) {
  (void)arg;
  s_hub_aborted = false;
  if (err != ERR_OK) {
    hub_link::close("connect failed");
    return hub_cb_result();
  }
  s_hub_pcb = pcb;
  s_hub_state = HubState::kWaitHttp;
  ws_session_begin(&s_hub_ws, time_us_32());  // the upgrade deadline counts from here
  (void)ws_session_settle(&s_hub_ws, kOwedUpgrade, hub_link::send_upgrade_request(), time_us_32(),
                          "upgrade request send failed");
  return hub_cb_result();
}

void hub_begin_connect() {
  ip4_addr_t server_addr;
  if (ip4addr_aton(nt4_server_ip(), &server_addr) != 1) {
    s_hub_state = systemcore_diag_schedule::state_after_failed_attempt();
    hub_retry_later();
    return;
  }
  struct tcp_pcb *pcb = tcp_new();
  if (pcb == nullptr) {
    s_hub_state = systemcore_diag_schedule::state_after_failed_attempt();
    hub_retry_later();
    return;
  }
  tcp_arg(pcb, nullptr);
  tcp_err(pcb, hub_err);
  tcp_recv(pcb, hub_recv);

  s_hub_pcb = pcb;
  s_hub_state = HubState::kConnecting;
  s_hub_connect_started_ms = uptime_ms();  // the connect deadline counts from here (hub_poll)

  if (tcp_connect(pcb, (const ip_addr_t *)&server_addr, hub_link::kPort, hub_connected) != ERR_OK) {
    tcp_abort(pcb);
    s_hub_pcb = nullptr;
    s_hub_state = systemcore_diag_schedule::state_after_failed_attempt();
    hub_retry_later();
  }
}

void hub_poll() {
  // Only worth attempting once this board's own main NT4 connection is up
  // (both the hub and the phone-home responder live on that same host) --
  // see nt4_server_ip()'s own contract for what it returns otherwise.
  const bool main_nt4_connected = nt4_is_connected();
  const uint32_t now = uptime_ms();
  const bool retry_due = main_nt4_connected && s_hub_state == HubState::kRetry &&
                         systemcore_diag_schedule::reached(now, s_hub_retry_at_ms);
  switch (systemcore_diag_schedule::hub_poll_action(main_nt4_connected, s_hub_state, retry_due)) {
    case HubAction::kReturnToIdle:
      hub_link::close(nullptr);
      s_hub_state = HubState::kIdle;
      break;
    case HubAction::kBeginConnect:
      hub_begin_connect();
      break;
    case HubAction::kWait:
      break;
  }
  if (systemcore_diag_schedule::hub_connect_timed_out(s_hub_state, now, s_hub_connect_started_ms)) {
    hub_link::close("connect timeout");
  }
  // The session's upgrade and read timeouts and what it owes (the pong, the upgrade request, the core
  // subscribes, the keepalive ping).
  ws_session_poll(&s_hub_ws, time_us_32());
  hub_keepalive_poll();
  hub_demand_poll();
}

// The cold parts of the Hub client (the phone-home, the alerts subscription, the package alert, the
// diagnostics logging) live in flash: this SRAM-resident poll calls them only this often, so a pass in
// between costs one compare and no flash fetch.
constexpr uint32_t kColdPollMs = 100;
uint32_t s_cold_poll_at_ms;

}  // namespace

void systemcore_diag_client_init() {
  s_cold_poll_at_ms = 0;
  ws_session_init(&s_hub_ws, &kHubWsOps, nullptr, s_hub_rx, sizeof s_hub_rx);
  systemcore_diag_protocol_reset();
  systemcore_diag_phonehome_init();
}

void systemcore_diag_client_poll() {
  hub_poll();
  const uint32_t now = uptime_ms();
  if (systemcore_diag_schedule::reached(now, s_cold_poll_at_ms)) {
    s_cold_poll_at_ms = now + kColdPollMs;
    systemcore_diag_phonehome_poll();
    hub_alerts::poll();
    systemcore_diag_pkg_alert_poll();
    systemcore_diag_log_diagnostics_periodically();
  }
}

bool systemcore_diag_hub_open() {
  return s_hub_state == HubState::kOpen;
}
