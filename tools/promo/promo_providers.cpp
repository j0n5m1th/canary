// Scriptable stand-ins for the board's local value providers, for promo_render (see tools/promo/README.md).
//
// The firmware's diagnostics / Systemcore / radio rows are read from hardware over the network
// (src/systemcore_diag, src/radio) and cannot run on a host. The test fakes return fixed strings; these
// return whatever the scenario script last set, so a promo can show them changing and so a capture taken
// from a real Systemcore + board (tools/promo/capture.py) can be played back into the same rows.
//
//   prov <key> <value...>            a text row, e.g. `prov radio.signal -52 dBm`
//   can <bus> <state> <util%> [fd]   one CAN bus: state = ok|fault|unknown
//
// Keys and their defaults are the table below: one place, so a new row is one line.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#include "diagnostics/diagnostics.h"
#include "diagnostics/diagnostics_splash.h"
#include "radio/radio_client.h"
#include "systemcore_diag/systemcore_diag_client.h"
#include "systemcore_status/hwmon_client.h"
#include "systemcore_status/wifi_ap_client.h"
#include "widgets/lv_connection_splash.h"

namespace {

std::map<std::string, std::string> &store() {
  static std::map<std::string, std::string> values = {
      {"diag.usb_ip", "3FA9C2  172.28.5.1"},
      {"diag.nt4_status", "Idle"},
      {"diag.nt4_diagnostics", "F0 T0 B0 A0 V0 U0 E0 K0/256 S0/12"},
      {"diag.network", "dev-host-dhcp locked (#1)"},
      {"diag.firmware", "v1.0.0 (a1b2c3d)"},
      {"diag.uptime", "2h 05m"},
      {"diag.orientation", "landscape"},
      {"diag.touch", "ok"},
      {"diag.alerts_status", "Idle"},
      {"sys.team", "1234"},
      {"sys.wifi_ip", "172.30.0.1"},
      {"sys.wifi_ap", "IP 172.30.0.1\nSSID 9C306A2A\nPW 1c3a4103"},
      {"sys.eth_ip", "10.12.34.2"},
      {"sys.canfd", "No"},
      {"sys.can_health", "S0:OK S1:OK S2:OK S3:OK S4:OK"},
      {"sys.cpu", "8.5%"},
      {"sys.temp",
       "59.0\xC2\xB0"
       "C"},
      {"sys.storage", "4.8 GB"},
      {"sys.ram", "3.4 GB"},
      {"sys.emmc", "good"},
      {"sys.faults", "none"},
      {"sys.osver", "limelightosr-2027.0.0-alpha17"},
      {"sys.battery", ""},       // volts; set by the scenario
      {"sys.code_running", ""},  // 1 / 0; set by the scenario
      {"sys.usb_ok", "1"},
      {"sys.rsl_ok", "1"},
      {"sys.io_ok", "1"},
      {"sys.i2c_ok", "1"},
      {"sys.display_ok", "1"},
      {"sys.imu_ok", "1"},
      {"conn.mode",
       "first"},  // the Connecting splash: "first" server, or "reconnecting" after a drop
      {"radio.bandwidth", ""},  // Mbps; set by the scenario
      {"radio.reachable", "Yes"},
      {"radio.status", "ACTIVE"},
      {"radio.version", "VH-109_2.0.1-02062026"},
      {"radio.band", "2.4GHz"},
      {"radio.ssid", "FRC-1234"},
      {"radio.signal", "-47 dBm"},
      {"radio.snr", "45 dB"},
      {"radio.trip", "12.4 ms"},
  };
  return values;
}

can_status_t g_can = {};
bool g_can_initialized = false;

bool provide(const char *key, char *out, size_t out_size) {
  const auto it = store().find(key);
  if (it == store().end()) {
    return false;
  }
  std::strncpy(out, it->second.c_str(), out_size - 1);
  out[out_size - 1] = '\0';
  return true;
}

// A number or a flag the scenario last set under `key` ("" or unset = no value yet).
bool provide_number(const char *key, double *out) {
  const auto it = store().find(key);
  if (it == store().end() || it->second.empty()) {
    return false;
  }
  *out = std::atof(it->second.c_str());
  return true;
}

void init_can() {
  if (g_can_initialized) {
    return;
  }
  g_can_initialized = true;
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    g_can.buses[i].health = CAN_BUS_HEALTHY;
    g_can.buses[i].utilization_known = true;
    g_can.buses[i].can_fd_known = true;
  }
}

}  // namespace

bool promo_provider_set(const char *key, const char *value) {
  if (store().find(key) == store().end()) {
    return false;
  }
  store()[key] = value;
  return true;
}

void promo_can_set(int bus, const char *state, double utilization_percent, bool fd) {
  init_can();
  if (bus < 0 || bus >= static_cast<int>(CAN_STATUS_BUS_COUNT)) {
    return;
  }
  can_bus_status_t &b = g_can.buses[bus];
  b.health = std::strcmp(state, "fault") == 0     ? CAN_BUS_UNHEALTHY
             : std::strcmp(state, "unknown") == 0 ? CAN_BUS_HEALTH_UNKNOWN
                                                  : CAN_BUS_HEALTHY;
  b.utilization_known = std::strcmp(state, "unknown") != 0;
  b.utilization_hundredths_percent = static_cast<uint16_t>(utilization_percent * 100.0 + 0.5);
  b.can_fd = fd;
  b.can_fd_known = true;
}

// ---- diagnostics.h -------------------------------------------------------------------------
bool diagnostics_provide_usb_ip(char *o, size_t n) {
  return provide("diag.usb_ip", o, n);
}
bool diagnostics_provide_nt4_status(char *o, size_t n) {
  return provide("diag.nt4_status", o, n);
}
bool diagnostics_provide_nt4_diagnostics(char *o, size_t n) {
  return provide("diag.nt4_diagnostics", o, n);
}
bool diagnostics_provide_network_diag(char *o, size_t n) {
  return provide("diag.network", o, n);
}
bool diagnostics_provide_firmware_version(char *o, size_t n) {
  return provide("diag.firmware", o, n);
}
bool diagnostics_provide_uptime(char *o, size_t n) {
  return provide("diag.uptime", o, n);
}

// The "Connecting" page's data: the board looking for its first server on the second
// Systemcore slot, USB up. The promo's scenarios script only the mode, via `conn.mode`.
static void promo_connection_splash_fetch(LVConnectionSplashModel *out) {
  *out = LVConnectionSplashModel{};
  out->usb_ready = true;
  out->candidate_count = 3;
  out->current = 1;
  out->attempt = 4;
  out->seconds_left = 5;
  out->state = LVConnectionSplashState::kRetrying;
  char mode[16] = {};
  if (provide("conn.mode", mode, sizeof(mode)) && std::string(mode) == "reconnecting") {
    // A connection dropped (the Systemcore is rebooting): only the server it used is listed.
    out->reconnecting = true;
    out->current = 0;
    out->attempt = 3;
    out->seconds_left = 0;
  }
  std::snprintf(out->device_id, sizeof(out->device_id), "3FA9C2");
  const char *labels[3] = {"systemcore-usb0", "systemcore-usb1", "dev-host-dhcp"};
  const char *ips[3] = {"172.27.0.1", "172.26.0.1", "172.28.5.2"};
  for (int i = 0; i < 3; ++i) {
    out->candidates[i].label = labels[i];
    std::snprintf(out->candidates[i].ip, sizeof(out->candidates[i].ip), "%s", ips[i]);
  }
}

LVConnectionSplash *connection_splash_create(lv_obj_t *parent) {
  return LVConnectionSplash::create(parent, &promo_connection_splash_fetch);
}
bool diagnostics_provide_orientation(char *o, size_t n) {
  return provide("diag.orientation", o, n);
}
bool diagnostics_provide_touch_status(char *o, size_t n) {
  return provide("diag.touch", o, n);
}
bool diagnostics_provide_alerts_status(char *o, size_t n) {
  return provide("diag.alerts_status", o, n);
}

// ---- systemcore_diag_client.h --------------------------------------------------------------
void systemcore_diag_client_init() {}
void systemcore_diag_client_poll() {}
bool systemcore_diag_provide_battery_volts(double *volts) {
  return provide_number("sys.battery", volts);
}
bool systemcore_diag_provide_code_running(bool *running) {
  double v;
  if (!provide_number("sys.code_running", &v)) {
    return false;
  }
  *running = v != 0.0;
  return true;
}
namespace {
bool provide_flag(const char *key, bool *ok) {
  double v;
  if (!provide_number(key, &v)) {
    return false;
  }
  *ok = v != 0.0;
  return true;
}
}  // namespace
bool systemcore_diag_provide_usb_ok(bool *ok) {
  return provide_flag("sys.usb_ok", ok);
}
bool systemcore_diag_provide_rsl_ok(bool *ok) {
  return provide_flag("sys.rsl_ok", ok);
}
bool systemcore_diag_provide_io_ok(bool *ok) {
  return provide_flag("sys.io_ok", ok);
}
bool systemcore_diag_provide_i2c_ok(bool *ok) {
  return provide_flag("sys.i2c_ok", ok);
}
bool systemcore_diag_provide_display_ok(bool *ok) {
  return provide_flag("sys.display_ok", ok);
}
bool systemcore_diag_provide_imu_ok(bool *ok) {
  return provide_flag("sys.imu_ok", ok);
}
bool systemcore_diag_provide_io_status(channel_status_t *out) {
  *out = {CHANNEL_FAULT_NONE,
          6,
          {CHANNEL_IDLE, CHANNEL_ACTIVE, CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_ACTIVE, CHANNEL_IDLE}};
  return true;
}
bool hwmon_provide_usb_status(channel_status_t *out) {
  *out = {CHANNEL_FAULT_NONE, 4, {CHANNEL_IDLE, CHANNEL_IDLE, CHANNEL_ACTIVE, CHANNEL_IDLE}};
  return true;
}
bool hwmon_provide_i2c_status(channel_status_t *out) {
  *out = {CHANNEL_FAULT_NOT_REPORTED, 2, {CHANNEL_IDLE, CHANNEL_IDLE}};
  return true;
}
// The Systemcore readout presets (brownout, IO link, IMU, network, ...): no promo scene shows them.
bool systemcore_diag_provide_brownout_ok(bool *ok) {
  (void)ok;
  return false;
}
bool systemcore_diag_provide_io_link_ok(bool *ok) {
  (void)ok;
  return false;
}
bool systemcore_diag_provide_code_ready(bool *ready) {
  (void)ready;
  return false;
}
bool systemcore_diag_provide_watchdog_active(bool *active) {
  (void)active;
  return false;
}
bool systemcore_diag_provide_rail_3v3(char *o, size_t n) {
  (void)o;
  (void)n;
  return false;
}
bool systemcore_diag_provide_io_rate(char *o, size_t n) {
  (void)o;
  (void)n;
  return false;
}
bool systemcore_diag_provide_console_line(char *o, size_t n) {
  (void)o;
  (void)n;
  return false;
}
bool systemcore_diag_provide_console_error(char *o, size_t n) {
  (void)o;
  (void)n;
  return false;
}
bool systemcore_diag_provide_crash_info(char *o, size_t n) {
  (void)o;
  (void)n;
  return false;
}
bool systemcore_diag_provide_fault_counts(readout_t *out) {
  (void)out;
  return false;
}
bool systemcore_diag_provide_imu_attitude(readout_t *out) {
  (void)out;
  return false;
}
bool systemcore_diag_provide_imu_motion(readout_t *out) {
  (void)out;
  return false;
}
bool systemcore_diag_provide_net_wlan0(readout_t *out) {
  (void)out;
  return false;
}
bool systemcore_diag_provide_net_eth0(readout_t *out) {
  (void)out;
  return false;
}
bool systemcore_diag_provide_can_fps(readout_t *out) {
  (void)out;
  return false;
}
bool systemcore_diag_provide_robot_info(readout_t *out) {
  (void)out;
  return false;
}
bool systemcore_diag_provide_canivore_status(const char *name, canivore_status_t *out) {
  (void)name;
  (void)out;
  return false;
}
bool systemcore_diag_provide_mc_banks(readout_t *out) {
  (void)out;
  return false;
}
bool systemcore_diag_provide_team(char *o, size_t n) {
  return provide("sys.team", o, n);
}
bool systemcore_diag_provide_wifi_ip(char *o, size_t n) {
  return provide("sys.wifi_ip", o, n);
}
bool wifi_ap_provide_summary(char *o, size_t n) {
  return provide("sys.wifi_ap", o, n);
}
bool systemcore_diag_provide_eth_ip(char *o, size_t n) {
  return provide("sys.eth_ip", o, n);
}
bool systemcore_diag_provide_canfd_active(char *o, size_t n) {
  return provide("sys.canfd", o, n);
}
bool systemcore_diag_provide_can_health(char *o, size_t n) {
  return provide("sys.can_health", o, n);
}
bool systemcore_diag_provide_can_status(can_status_t *out) {
  if (out == nullptr) {
    return false;
  }
  init_can();
  *out = g_can;
  return true;
}
bool systemcore_diag_provide_cpu_percent(char *o, size_t n) {
  return provide("sys.cpu", o, n);
}
bool systemcore_diag_provide_temp_celsius(char *o, size_t n) {
  return provide("sys.temp", o, n);
}
bool systemcore_diag_provide_storage_avail(char *o, size_t n) {
  return provide("sys.storage", o, n);
}
bool systemcore_diag_provide_ram_avail(char *o, size_t n) {
  return provide("sys.ram", o, n);
}
bool systemcore_diag_provide_emmc_status(char *o, size_t n) {
  return provide("sys.emmc", o, n);
}
bool systemcore_diag_provide_faults(char *o, size_t n) {
  return provide("sys.faults", o, n);
}
bool systemcore_diag_provide_osver(char *o, size_t n) {
  return provide("sys.osver", o, n);
}

// ---- radio_client.h ------------------------------------------------------------------------
void radio_client_init() {}
void radio_client_poll() {}
bool radio_provide_reachable(char *o, size_t n) {
  return provide("radio.reachable", o, n);
}
bool radio_provide_status(char *o, size_t n) {
  return provide("radio.status", o, n);
}
bool radio_provide_version(char *o, size_t n) {
  return provide("radio.version", o, n);
}
bool radio_provide_band(char *o, size_t n) {
  return provide("radio.band", o, n);
}
bool radio_provide_ssid(char *o, size_t n) {
  return provide("radio.ssid", o, n);
}
bool radio_provide_signal(char *o, size_t n) {
  return provide("radio.signal", o, n);
}
bool radio_provide_snr(char *o, size_t n) {
  return provide("radio.snr", o, n);
}
bool radio_provide_trip(char *o, size_t n) {
  return provide("radio.trip", o, n);
}
bool radio_provide_bandwidth_mbps(double *mbps) {
  return provide_number("radio.bandwidth", mbps);
}
