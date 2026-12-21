#include "uptime_ms.h"
#include "hwmon_client.h"

#include <cstdio>
#include <cstring>

#include "pico/time.h"

#include "lwip/ip_addr.h"

#include "channel_status.h"
#include "hwmon_parse.h"
#include "network/http_get.h"
#include "network/http_poller.h"
#include "network/systemcore_session.h"
#include "systemcore_diag/systemcore_diag_client.h"

namespace {

constexpr uint16_t kHwmonPort = 4802;
constexpr uint32_t kWantedForMs = 10000;  // a widget's request keeps the polling alive this long
constexpr uint32_t kRequestTimeoutMs = 3000;   // a fetch that has not finished by then is dropped
constexpr uint32_t kBetweenRequestsMs = 2000;  // the two pages alternate, so each is read every 4 s
constexpr uint32_t kStaleAfterMs = 12000;      // a reading older than this is no longer shown

enum class Page : uint8_t { kUsb, kI2c };

Page s_page = Page::kUsb;

hwmon_usb_scan_t s_usb_scan;
hwmon_i2c_scan_t s_i2c_scan;

// A reading is shown while it is recent and from the Systemcore session that is open (a reading from the
// session before is not).
struct UsbReading {
  systemcore_session::Stamp from;
  uint8_t ports = 0;
  uint8_t mask = 0;
  uint32_t at_ms = 0;
} s_usb;
struct I2cReading {
  systemcore_session::Stamp from;
  uint8_t buses = 0;
  uint8_t devices[HWMON_I2C_MAX_BUSES] = {};
  uint32_t at_ms = 0;
} s_i2c;

const char *path() {
  return s_page == Page::kUsb ? "/api/usb" : "/api/i2c";
}

bool on_data(const uint8_t *data, size_t len) {
  if (s_page == Page::kUsb) {
    hwmon_usb_scan_feed(&s_usb_scan, reinterpret_cast<const char *>(data), len);
  } else {
    hwmon_i2c_scan_feed(&s_i2c_scan, reinterpret_cast<const char *>(data), len);
  }
  return true;
}

// The whole response has arrived: keep what was scanned. True if it was a usable reading.
bool keep_scanned_reading() {
  const uint32_t now = uptime_ms();
  if (s_page == Page::kUsb) {
    uint8_t ports, mask;
    if (!hwmon_usb_scan_result(&s_usb_scan, &ports, &mask)) {
      return false;
    }
    s_usb.from.take();
    s_usb.ports = ports;
    s_usb.mask = mask;
    s_usb.at_ms = now;
    return true;
  }
  uint8_t buses, devices[HWMON_I2C_MAX_BUSES] = {};
  if (!hwmon_i2c_scan_result(&s_i2c_scan, &buses, devices, HWMON_I2C_MAX_BUSES)) {
    return false;
  }
  s_i2c.from.take();
  s_i2c.buses = buses;
  memcpy(s_i2c.devices, devices, sizeof(devices));
  s_i2c.at_ms = now;
  return true;
}

// Ends the exchange; the next request is due after the gap, for the other page after a good reading and
// for the same page after a failure. True if it was a good reading.
bool on_done(HttpGetResult result, int) {
  bool ok = false;
  if (result == HttpGetResult::kPeerClosed) {
    ok = keep_scanned_reading();
  }
  if (ok) {
    s_page = s_page == Page::kUsb ? Page::kI2c : Page::kUsb;
  }
  return ok;
}

// Before each request: the server's address, and a fresh scan of the page about to be asked for.
bool prepare(ip4_addr_t *host) {
  if (!http_poller_systemcore_host(host)) {
    return false;
  }
  if (s_page == Page::kUsb) {
    hwmon_usb_scan_init(&s_usb_scan);
  } else {
    hwmon_i2c_scan_init(&s_i2c_scan);
  }
  return true;
}

constexpr HttpPollerClient kClient = {kHwmonPort,          // port
                                      kRequestTimeoutMs,   // timeout_ms
                                      kWantedForMs,        // wanted_for_ms
                                      kBetweenRequestsMs,  // ok_gap_ms
                                      kBetweenRequestsMs,  // fail_gap_ms
                                      false,               // always_wanted
                                      nullptr,             // extra_headers
                                      prepare,             // prepare
                                      path,                // path
                                      on_data,             // on_data
                                      on_done};            // on_done
HttpPoller s_poller(&kClient);

}  // namespace

void hwmon_client_init() {
  s_poller.init();
  s_usb = UsbReading{};
  s_i2c = I2cReading{};
}

void hwmon_client_want() {
  s_poller.want();
}

void hwmon_client_poll() {
  s_poller.poll();
}

bool hwmon_usb_ports(uint8_t *port_count, uint8_t *occupied_mask) {
  if (!s_usb.from.valid() || static_cast<uint32_t>(uptime_ms() - s_usb.at_ms) > kStaleAfterMs) {
    return false;
  }
  *port_count = s_usb.ports;
  *occupied_mask = s_usb.mask;
  return true;
}

bool hwmon_i2c_buses(uint8_t *bus_count, uint8_t *device_counts, size_t max_buses) {
  if (!s_i2c.from.valid() || static_cast<uint32_t>(uptime_ms() - s_i2c.at_ms) > kStaleAfterMs) {
    return false;
  }
  *bus_count = s_i2c.buses < max_buses ? s_i2c.buses : static_cast<uint8_t>(max_buses);
  memcpy(device_counts, s_i2c.devices, *bus_count);
  return true;
}

// --- ChannelStatusProvider implementations ----------------------------------------------------------------

namespace {
// The overall fault flag of one subsystem, from the hub's IOFaults word.
uint8_t fault_of(bool (*subsystem_ok)(bool *)) {
  bool ok;
  if (!subsystem_ok(&ok)) {
    return CHANNEL_FAULT_UNKNOWN;
  }
  return ok ? CHANNEL_FAULT_NONE : CHANNEL_FAULT_PRESENT;
}
}  // namespace

// USB: the fault flag, and one channel per port of the Systemcore's USB hub (active = a device attached).
bool hwmon_provide_usb_status(channel_status_t *out) {
  *out = {};
  hwmon_client_want();
  out->fault = fault_of(systemcore_diag_provide_usb_ok);
  bool any = out->fault != CHANNEL_FAULT_UNKNOWN;
  uint8_t ports, mask;
  if (hwmon_usb_ports(&ports, &mask)) {
    out->count = ports < CHANNEL_STATUS_MAX ? ports : CHANNEL_STATUS_MAX;
    for (uint8_t i = 0; i < out->count; ++i) {
      out->state[i] = (mask >> i) & 1u ? CHANNEL_ACTIVE : CHANNEL_IDLE;
    }
    any = true;
  } else {
    out->count = 4;  // the hub's four ports, none read yet
  }
  return any;
}

// I2C: one channel per Systemcore I2C port (/dev/i2c-1, /dev/i2c-10; active = a device answered on it). No
// fault word: the display and IMU faults belong to the RT subsystem's own internal bus, not to these ports.
bool hwmon_provide_i2c_status(channel_status_t *out) {
  *out = {};
  hwmon_client_want();
  out->fault = CHANNEL_FAULT_NOT_REPORTED;
  bool any = false;
  uint8_t buses, devices[CHANNEL_STATUS_MAX];
  if (hwmon_i2c_buses(
          &buses, devices,
          CHANNEL_STATUS_MAX < HWMON_I2C_MAX_BUSES ? CHANNEL_STATUS_MAX : HWMON_I2C_MAX_BUSES)) {
    out->count = buses;
    for (uint8_t i = 0; i < buses; ++i) {
      out->state[i] = devices[i] > 0 ? CHANNEL_ACTIVE : CHANNEL_IDLE;
    }
    any = true;
  } else {
    out->count = 2;  // the Systemcore's two I2C buses, none read yet
  }
  return any;
}
