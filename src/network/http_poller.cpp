#include "network/http_poller.h"

#include "debug_log.h"
#include "robot_contact/robot_contact.h"
#include "nt4/networktables_ws.h"
#include "uptime_ms.h"

const HttpGetCallbacks HttpPoller::kCallbacks = {&http_poller_build_request, &HttpPoller::on_data,
                                                 &HttpPoller::on_done};

bool HttpPoller::on_data(void *ctx, const uint8_t *data, size_t len) {
  return static_cast<HttpPoller *>(ctx)->client_->on_data(data, len);
}

void HttpPoller::on_done(void *ctx, HttpGetResult result, int err) {
  static_cast<HttpPoller *>(ctx)->finish_attempt(result, err);
}

// An attempt is over, whether the exchange ran or the request never started: the client says how it
// went and the next one is due after the matching gap.
void HttpPoller::finish_attempt(HttpGetResult result, int err) {
  http_poller_log_transport_failure(result, client_->port, err);
  const bool ok = client_->on_done(result, err);
  schedule_.set_next_at(uptime_ms() + (ok ? client_->ok_gap_ms : client_->fail_gap_ms));
}

void HttpPoller::init() {
  http_get_abort(&get_);
  schedule_.reset();
}

void HttpPoller::want() {
  schedule_.want(uptime_ms(), client_->wanted_for_ms);
}

void HttpPoller::begin_request(uint32_t now_ms) {
  ip4_addr_t host;
  if (!client_->prepare(&host)) {
    schedule_.set_next_at(now_ms + client_->fail_gap_ms);
    return;
  }
  if (http_get_start(&get_, &host, client_->port, client_->timeout_ms, &kCallbacks, this) !=
      HttpGetStart::kStarted) {
    debug_log_trace_linef("[HttpPoller] port %u: request not started", (unsigned)client_->port);
    finish_attempt(HttpGetResult::kConnectFailed, 0);
  }
}

void HttpPoller::poll() {
  const uint32_t now = uptime_ms();
  // A client nobody has to ask for keeps its own claim alive.
  if (client_->always_wanted) {
    schedule_.want(now, client_->wanted_for_ms);
  }
  // Expire the claim and fold an elapsed pacing deadline into "due now" here, once per poll; the
  // checks below only decide whether the request actually goes out this pass.
  const bool due = schedule_.expire_and_due(now);
  if (!nt4_is_connected()) {
    http_get_abort(&get_);
    // No link, no schedule: ask straight away once the Systemcore is back.
    schedule_.clear_next_at();
    return;
  }
  if (http_get_active(&get_)) {
    http_get_poll(&get_, now);  // a service gone quiet is dropped at the timeout
    return;
  }
  // The robot is enabled: no new request goes out to the robot network (one already running is let
  // finish). The client keeps its last reading and the polling resumes when the lock lifts.
  if (!robot_contact::may_contact_robot()) {
    return;
  }
  if (due) {
    begin_request(now);
  }
}
