#include "uptime_ms.h"
#include "wifi_ap_client.h"

#include <cstdio>
#include <cstring>

#include "lwip/ip_addr.h"
#include "network/http_get.h"
#include "network/http_poller.h"
#include "network/systemcore_session.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "wifi_ap_parse.h"

namespace {

constexpr uint16_t kDiagnosticsPort = 4800;
constexpr uint32_t kWantedForMs = 10000;  // a widget's request keeps the fetching alive this long
constexpr uint32_t kRequestTimeoutMs = 3000;  // a fetch that has not finished by then is dropped
constexpr uint32_t kRefreshMs = 30000;  // a successful reading is re-read this often while wanted
constexpr uint32_t kRetryMs = 3000;     // after a failed fetch

wifi_ap_scan_t s_scan;
// The access point read from the Systemcore of the session that is open (none in another one).
systemcore_session::Stamp s_reading;
char s_suffix[WIFI_AP_SUFFIX_MAX];
char s_password[WIFI_AP_PASSWORD_MAX];

const char *path() {
  return "/api/wifi";
}

bool on_data(const uint8_t *data, size_t len) {
  wifi_ap_scan_feed(&s_scan, reinterpret_cast<const char *>(data), len);
  return true;
}

// The exchange ended: keep what was scanned if the service closed after a whole answer. True if it
// was a good reading (re-read after kRefreshMs; a failure is retried after kRetryMs).
bool on_done(HttpGetResult result, int) {
  bool ok = false;
  if (result == HttpGetResult::kPeerClosed) {
    ok = wifi_ap_scan_result(&s_scan, s_suffix, sizeof(s_suffix), s_password, sizeof(s_password));
    if (ok) {
      s_reading.take();
    }
  }
  return ok;
}

bool prepare(ip4_addr_t *host) {
  if (!http_poller_systemcore_host(host)) {
    return false;
  }
  wifi_ap_scan_init(&s_scan);
  return true;
}

constexpr HttpPollerClient kClient = {kDiagnosticsPort,   // port
                                      kRequestTimeoutMs,  // timeout_ms
                                      kWantedForMs,       // wanted_for_ms
                                      kRefreshMs,         // ok_gap_ms
                                      kRetryMs,           // fail_gap_ms
                                      false,              // always_wanted
                                      nullptr,            // extra_headers
                                      prepare,            // prepare
                                      path,               // path
                                      on_data,            // on_data
                                      on_done};           // on_done
HttpPoller s_poller(&kClient);

}  // namespace

void wifi_ap_client_init() {
  s_poller.init();
  s_reading.drop();
}

void wifi_ap_client_want() {
  s_poller.want();
}

void wifi_ap_client_poll() {
  s_poller.poll();
}

bool wifi_ap_client_get(char *suffix, size_t suffix_size, char *password, size_t password_size) {
  if (!s_reading.valid()) {
    return false;
  }
  snprintf(suffix, suffix_size, "%s", s_suffix);
  snprintf(password, password_size, "%s", s_password);
  return true;
}

bool wifi_ap_provide_summary(char *out, size_t out_size) {
  wifi_ap_client_want();
  char ip[24] = "";
  char suffix[WIFI_AP_SUFFIX_MAX] = "";
  char password[WIFI_AP_PASSWORD_MAX] = "";
  const bool have_ip = systemcore_diag_provide_wifi_ip(ip, sizeof(ip));
  wifi_ap_client_get(suffix, sizeof(suffix), password, sizeof(password));
  return wifi_ap_format(have_ip ? ip : nullptr, suffix, password, out, out_size);
}
