#include "radio_client.h"

#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "lwip/ip_addr.h"

#include "debug_log.h"
#include "network/http_poller.h"
#include "network/systemcore_session.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_topics.h"
#include "radio_client_schedule.h"
#include "radio_status_parser.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "uptime_ms.h"

namespace {

// ~1 Hz (kPollIntervalMs), deliberately conservative: the radio's own dataAgeMs is 1000
// in the captured body, so it isn't refreshing faster than ~1 Hz anyway, and every
// poll is a new TCP connection the Systemcore forwards.
// The VH-109 status body measured 1250 bytes; 1536 still leaves ~290
// bytes of slack for a longer SSID/version on a future firmware, while
// fitting the AMOLED164's RAM budget (this and DEBUG_LOG_QUEUE_LEN together are what
// closes the link-time overflow).
constexpr size_t kBodyCap = 1536;

ip4_addr_t s_radio_addr;
char s_radio_ip[16] = {};

char s_body[kBodyCap];
size_t s_body_len = 0;

radio_status_t s_status = {};
// The current reading (s_status and the trip time): dropped by a failed request, and it belongs to the
// Systemcore session it came from, so with the link down, or in a later session, there is none.
systemcore_session::Stamp s_reading;
uint32_t s_request_start_us = 0;  // stamped in prepare(), before the connect
uint32_t s_trip_us = 0;

// Polling is on demand: a request goes out only while a widget has read one of the radio_provide_*
// functions in the last kWantedForMs. Each poll is a fresh TCP connection (SYN .. FIN, ~10 Ethernet
// frames over the USB link, forwarded by the Systemcore to the radio), so polling a reading nothing
// is showing would be ~50 frames/s of pure churn on the host's USB stack (same pattern as hwmon_client).
constexpr uint32_t kWantedForMs = 5000;

// The radio address comes from the Systemcore's own eth0 address (learned
// over phone-home), which is the only place the team number is available
// to a board on the isolated USB subnet. Returns false until that address
// has arrived in this session and is on a 10.x FRC segment.
bool refresh_radio_address() {
  char eth0[32];
  if (!systemcore_diag_provide_eth_ip(eth0, sizeof(eth0))) {
    return false;
  }
  char ip[16];
  if (!radio_derive_ip_from_eth0(eth0, ip, sizeof(ip))) {
    return false;
  }
  if (strcmp(ip, s_radio_ip) == 0 && ip4addr_aton(ip, &s_radio_addr) == 1) {
    return true;  // unchanged and already resolved
  }
  if (ip4addr_aton(ip, &s_radio_addr) != 1) {
    return false;
  }
  snprintf(s_radio_ip, sizeof(s_radio_ip), "%s", ip);
  debug_log_linef("[Radio] target radio at %s (from eth0 %s)", ip, eth0);
  return true;
}

// Parses the accumulated body and updates the displayed state. True if it was a usable reading (the next
// poll is then due on the normal 1 Hz cadence; a failure backs off for longer).
bool parse_body_and_update_status() {
  // s_body is the response body (HttpGet has already checked the status). The request is HTTP/1.1, so
  // the body may be chunked: the JSON starts at the first '{', and a chunk-size line before it is skipped.
  const char *json = static_cast<const char *>(memchr(s_body, '{', s_body_len));
  if (json == nullptr) {
    debug_log_linef("[Radio] no JSON body in %u response bytes", (unsigned)s_body_len);
    s_reading.drop();
    return false;
  }
  radio_status_t parsed;
  const radio_status_parse_result_t r =
      radio_status_parse(json, s_body_len - static_cast<size_t>(json - s_body), &parsed);
  // A body that filled the buffer is cut off; use it if its leading fields were read.
  const bool truncated_but_usable = r == RADIO_STATUS_PARSE_INCOMPLETE && s_body_len >= kBodyCap &&
                                    radio_status_usable_when_truncated(&parsed);
  if (r != RADIO_STATUS_PARSE_OK && !truncated_but_usable) {
    debug_log_linef("[Radio] status parse failed (%d) after %u bytes", (int)r,
                    (unsigned)s_body_len);
    s_reading.drop();
    return false;
  }
  s_status = parsed;
  s_reading.take();
  s_trip_us = (uint32_t)(time_us_32() - s_request_start_us);
  return true;
}

const char *path() {
  return "/status";
}

bool on_data(const uint8_t *data, size_t len) {
  size_t left = len;
  if (s_body_len + left > kBodyCap) {
    left = kBodyCap - s_body_len;
  }
  if (left > 0) {
    memcpy(s_body + s_body_len, data, left);
    s_body_len += left;
  }
  // Body larger than the buffer: stop and parse what we have (the fields we read
  // are near the front) rather than dropping the whole reading.
  return s_body_len < kBodyCap;
}

// True for a usable reading. A request that could not even be started arrives here as kConnectFailed.
bool on_done(HttpGetResult result, int err) {
  switch (result) {
    case HttpGetResult::kPeerClosed:  // Connection: close, so the whole response has arrived
    case HttpGetResult::kTruncated:   // closed early: parse what came, as the parser decides
    case HttpGetResult::kStopped:
      return parse_body_and_update_status();
    case HttpGetResult::kHttpError:
      debug_log_linef("[Radio] HTTP answer %d", err);
      s_reading.drop();
      return false;
    case HttpGetResult::kTcpError:
    case HttpGetResult::kRefused:
    case HttpGetResult::kTimeout:
      // The radio is past the Systemcore, so a stalled TCP connection has to be reaped by the client.
    case HttpGetResult::kConnectFailed:
    case HttpGetResult::kSendFailed:
    case HttpGetResult::kRecvError:
      s_reading.drop();
      return false;
  }
  return false;
}

// Before each request: the radio's address, an empty body, and the round-trip start. The address is
// not known until the Systemcore's phone-home has answered; until then this refuses, and the poller
// asks again after the failure gap (2 s): the poller has one retry rule for every client, and a missing
// radio address is a failed attempt like any other (test_radio_client pins the 2 s). The
// start is stamped here, before the connect, so the reported trip time covers the whole HTTP exchange
// -- TCP connect + GET + response -- which is the latency a driver station actually feels, not just
// the response time after an already-open connection.
bool prepare(ip4_addr_t *host) {
  if (!refresh_radio_address()) {
    return false;
  }
  *host = s_radio_addr;
  s_body_len = 0;
  s_request_start_us = time_us_32();
  return true;
}

constexpr char kExtraHeaders[] = "User-Agent: canary\r\nAccept: application/json\r\n";

constexpr HttpPollerClient kClient = {80,                                        // port
                                      radio_client_schedule::kRequestTimeoutMs,  // timeout_ms
                                      kWantedForMs,                              // wanted_for_ms
                                      radio_client_schedule::kPollIntervalMs,    // ok_gap_ms
                                      radio_client_schedule::kRetryBackoffMs,    // fail_gap_ms
                                      false,                                     // always_wanted
                                      kExtraHeaders,                             // extra_headers
                                      prepare,                                   // prepare
                                      path,                                      // path
                                      on_data,                                   // on_data
                                      on_done};                                  // on_done
HttpPoller s_poller(&kClient);

uint32_t s_asked_ms = 0;  // when a provider last asked

// The radio answered the last request, in this Systemcore session. Every provider asks this first,
// which also marks the radio Wanted (a widget polls them every main-loop pass while its page is up).
// A reading nothing has asked about for so long that polling stopped is old, and dropped.
bool have_reading() {
  const uint32_t now = uptime_ms();
  if (now - s_asked_ms > kWantedForMs) {
    s_reading.drop();
  }
  s_asked_ms = now;
  s_poller.want();
  return s_reading.valid();
}

// The current reading's active band, or nullptr (no current reading, or no band).
const radio_band_t *current_band() {
  return have_reading() ? radio_status_active_band(&s_status) : nullptr;
}

bool no_value(char *out, size_t out_size) {
  snprintf(out, out_size, "--");
  return true;
}

}  // namespace

void radio_client_init() {
  s_poller.init();
  s_radio_ip[0] = '\0';
  s_reading.drop();
}

// Needs the NT4 connection up: that's what tells us which Systemcore we attached to
// (nt4_server_ip()), and its phone-home reply is where the team number -- and so the radio address --
// comes from. The poller drops a running request when the link goes and starts nothing while the
// robot is enabled or nothing has read the radio lately.
void radio_client_poll() {
  s_poller.poll();
}

// --- LocalKeyValueProvider implementations ---------------------------------

// The active band's bandwidth. False (the bar shows "--") without a current reading that has the field.
bool radio_provide_bandwidth_mbps(double *mbps) {
  const radio_band_t *band = current_band();
  if (band == nullptr || !band->have_bandwidth) {
    return false;
  }
  *mbps = band->bandwidth_used_mbps;
  return true;
}

bool radio_provide_reachable(char *out, size_t out_size) {
  snprintf(out, out_size, "%s", have_reading() ? "Yes" : "No");
  return true;
}

bool radio_provide_status(char *out, size_t out_size) {
  if (!have_reading() || !s_status.have_status) {
    return no_value(out, out_size);
  }
  snprintf(out, out_size, "%s", s_status.status);
  return true;
}

bool radio_provide_version(char *out, size_t out_size) {
  if (!have_reading() || !s_status.have_version) {
    return no_value(out, out_size);
  }
  snprintf(out, out_size, "%s", s_status.version);
  return true;
}

bool radio_provide_band(char *out, size_t out_size) {
  if (!have_reading()) {
    return no_value(out, out_size);
  }
  snprintf(out, out_size, "%s", radio_status_active_band_label(&s_status));
  return true;
}

bool radio_provide_ssid(char *out, size_t out_size) {
  const radio_band_t *band = current_band();
  if (band == nullptr || !band->have_ssid) {
    return no_value(out, out_size);
  }
  snprintf(out, out_size, "%s", band->ssid);
  return true;
}

bool radio_provide_signal(char *out, size_t out_size) {
  const radio_band_t *band = current_band();
  if (band == nullptr || !band->have_signal_dbm) {
    return no_value(out, out_size);
  }
  snprintf(out, out_size, "%d dBm", (int)band->signal_dbm);
  return true;
}

bool radio_provide_snr(char *out, size_t out_size) {
  const radio_band_t *band = current_band();
  if (band == nullptr || !band->have_snr) {
    return no_value(out, out_size);
  }
  snprintf(out, out_size, "%d dB", (int)band->signal_noise_ratio);
  return true;
}

bool radio_provide_trip(char *out, size_t out_size) {
  if (!have_reading()) {
    return no_value(out, out_size);
  }
  // Whole milliseconds with one decimal -- a radio round trip is tens of
  // ms, so sub-ms precision is noise from the main loop's own scheduling.
  snprintf(out, out_size, "%.1f ms", (double)s_trip_us / 1000.0);
  return true;
}
