#include "uptime_ms.h"
#include "pkg_version_client.h"

#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "lwip/ip_addr.h"

#include "firmware_version.h"
#include "network/http_poller.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "pkg_version.h"

namespace {

constexpr uint32_t kPollEveryMs = 15000;
constexpr uint32_t kRequestTimeoutMs = 3000;
constexpr size_t kBodyMax = 512;  // the package's whole body is about 330 bytes

bool s_installed = false;
char s_body[kBodyMax];
size_t s_body_len = 0;

// What the check concluded: the service answered 2xx and closed the connection (kAnswered: the body is
// classified), the answer was not 2xx or nothing listens on the package's port (kAbsent), or nothing
// new (kUnknown, a transient failure).
enum class Outcome { kAnswered, kAbsent, kUnknown };

// What the package check settled on: a package of this version, no package, or nothing new.
enum class Verdict { kInstalled, kAbsent, kUnknown };

void apply(Verdict verdict, const char *version) {
  if (verdict == Verdict::kUnknown) {
    return;
  }
  s_installed = verdict == Verdict::kInstalled;
  pkg_alert_t alert;
  pkg_version_alert(verdict == Verdict::kInstalled ? version : nullptr, firmware_version(), &alert);
  systemcore_diag_set_package_alert(alert.active, alert.level, alert.text);
}

// Only an answer that is complete enough to be sure of says "not the package": anything that may merely be
// cut short (the response buffer filled, the connection closed early) changes nothing.
Verdict judge(Outcome outcome, char *version, size_t version_size) {
  if (outcome == Outcome::kAbsent) {
    return Verdict::kAbsent;
  }
  if (outcome == Outcome::kUnknown) {
    return Verdict::kUnknown;
  }
  switch (pkg_version_classify_body(s_body, s_body_len, version, version_size)) {
    case PKG_RESPONSE_VERSION:
      return Verdict::kInstalled;
    case PKG_RESPONSE_NOT_PACKAGE:
      return s_body_len >= kBodyMax ? Verdict::kUnknown : Verdict::kAbsent;
    case PKG_RESPONSE_UNKNOWN:
      break;
  }
  return Verdict::kUnknown;
}

const char *path() {
  return PKG_VERSION_PATH;
}

bool on_data(const uint8_t *data, size_t len) {
  const size_t room = kBodyMax - s_body_len;
  const size_t n = len < room ? len : room;
  memcpy(s_body + s_body_len, data, n);
  s_body_len += n;
  return true;
}

// Ends the exchange; the next one is due after the poll interval. A refused connection (the Systemcore
// answers the connect with a reset: nothing listens on the package's port) means the package is not
// installed, and so does a non-2xx HTTP answer (something else listens: a 404, a redirect; its status is
// `err`). Anything else says nothing either way, so the alert is left as it was: a timeout, an abort, an
// unreachable network, a reset in the middle of a transfer, bytes that are not HTTP (kHttpError with err
// 0), and a chunked body (kTruncated: its framing can split the JSON keys).
bool on_done(HttpGetResult result, int err) {
  Outcome outcome = Outcome::kUnknown;
  if (result == HttpGetResult::kPeerClosed) {
    outcome = Outcome::kAnswered;
  } else if (result == HttpGetResult::kRefused ||
             (result == HttpGetResult::kHttpError && err != 0)) {
    outcome = Outcome::kAbsent;  // nothing listens, or something else does: a 404, a redirect, ...
  }
  char version[PKG_VERSION_TEXT_MAX] = {};
  apply(judge(outcome, version, sizeof(version)), version);
  return outcome == Outcome::kAnswered;
}

// Before each request: the server's address, and an empty buffer for the body.
bool prepare(ip4_addr_t *host) {
  if (!http_poller_systemcore_host(host)) {
    return false;
  }
  s_body_len = 0;
  return true;
}

// Polled whether or not anything reads it: the check exists to raise an alert. The pause is the same
// after a good exchange and a failed one.
constexpr HttpPollerClient kClient = {PKG_VERSION_PORT,   // port
                                      kRequestTimeoutMs,  // timeout_ms
                                      kPollEveryMs,       // wanted_for_ms
                                      kPollEveryMs,       // ok_gap_ms
                                      kPollEveryMs,       // fail_gap_ms
                                      true,               // always_wanted
                                      nullptr,            // extra_headers
                                      prepare,            // prepare
                                      path,               // path
                                      on_data,            // on_data
                                      on_done};           // on_done
HttpPoller s_poller(&kClient);

}  // namespace

void pkg_version_client_init() {
  s_installed = false;
  s_poller.init();
}

void pkg_version_client_poll() {
  s_poller.poll();
}

bool pkg_version_client_package_installed() {
  return s_installed;
}
