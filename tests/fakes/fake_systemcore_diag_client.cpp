// Test-only fake implementation of systemcore_diag/systemcore_diag_client.h
// -- same reasoning as fake_diagnostics.cpp: page_registry.cpp references
// these by name as WidgetDescriptor::provider function pointers, so the
// real symbols must exist to link, but their actual content doesn't matter
// for a memory/construction test -- only that a value is available,
// matching production's own behavior once the Systemcore hub/phone-home
// data has arrived. systemcore_diag_client_init()/_poll() aren't called by
// anything under test here (nothing drives the real lwIP transport in a
// host build), so they're stubbed as no-ops.

#include "systemcore_diag/systemcore_diag_client.h"
#include "systemcore_status/hwmon_client.h"
#include "systemcore_status/wifi_ap_client.h"

#include <cstring>

namespace {
void fill(char *out, size_t out_size, const char *value) {
  std::strncpy(out, value, out_size - 1);
  out[out_size - 1] = '\0';
}
}  // namespace

void systemcore_diag_client_init() {}
void systemcore_diag_client_poll() {}

namespace {
bool g_has_battery = false;
double g_battery = 0.0;
bool g_has_code_running = false;
bool g_code_running = false;
bool g_has_subsystems = false;
bool g_subsystem_ok[6] = {};
bool g_has_channels[3] = {};
channel_status_t g_channels[3] = {};
}  // namespace

// Test hooks: the hub's battery voltage and robot-code flag, absent by default (the widgets then show
// their "no value yet" state, as on a board that has not heard from the hub).
void fake_systemcore_diag_set_battery(bool has, double volts) {
  g_has_battery = has;
  g_battery = volts;
}

void fake_systemcore_diag_set_code_running(bool has, bool running) {
  g_has_code_running = has;
  g_code_running = running;
}

bool systemcore_diag_provide_battery_volts(double *volts) {
  if (!g_has_battery) {
    return false;
  }
  *volts = g_battery;
  return true;
}

bool systemcore_diag_provide_code_running(bool *running) {
  if (!g_has_code_running) {
    return false;
  }
  *running = g_code_running;
  return true;
}

// Test hook: the six IOFaults-derived subsystem flags at once (ok = no fault); absent by default.
void fake_systemcore_diag_set_subsystems(bool has, bool usb_ok, bool rsl_ok, bool io_ok,
                                         bool i2c_ok, bool display_ok, bool imu_ok) {
  g_has_subsystems = has;
  g_subsystem_ok[0] = usb_ok;
  g_subsystem_ok[1] = rsl_ok;
  g_subsystem_ok[2] = io_ok;
  g_subsystem_ok[3] = i2c_ok;
  g_subsystem_ok[4] = display_ok;
  g_subsystem_ok[5] = imu_ok;
}

namespace {
bool subsystem(int index, bool *ok) {
  if (!g_has_subsystems) {
    return false;
  }
  *ok = g_subsystem_ok[index];
  return true;
}
}  // namespace

bool systemcore_diag_provide_usb_ok(bool *ok) {
  return subsystem(0, ok);
}
bool systemcore_diag_provide_rsl_ok(bool *ok) {
  return subsystem(1, ok);
}
bool systemcore_diag_provide_io_ok(bool *ok) {
  return subsystem(2, ok);
}
bool systemcore_diag_provide_i2c_ok(bool *ok) {
  return subsystem(3, ok);
}

bool systemcore_diag_provide_display_ok(bool *ok) {
  return subsystem(4, ok);
}
bool systemcore_diag_provide_imu_ok(bool *ok) {
  return subsystem(5, ok);
}

// Test hook: the channel status each group reports (absent by default). `group` 0 = IO, 1 = USB, 2 = I2C.
void fake_systemcore_diag_set_channels(int group, bool has, uint8_t fault, uint8_t count,
                                       const uint8_t *states) {
  if (group < 0 || group > 2) {
    return;
  }
  g_has_channels[group] = has;
  g_channels[group] = {};
  g_channels[group].fault = fault;
  g_channels[group].count = count > CHANNEL_STATUS_MAX ? CHANNEL_STATUS_MAX : count;
  for (uint8_t i = 0; i < g_channels[group].count && states != nullptr; ++i) {
    g_channels[group].state[i] = states[i];
  }
}

namespace {
bool channels(int group, channel_status_t *out) {
  if (!g_has_channels[group]) {
    return false;
  }
  *out = g_channels[group];
  return true;
}
}  // namespace

bool systemcore_diag_provide_io_status(channel_status_t *out) {
  return channels(0, out);
}
bool hwmon_provide_usb_status(channel_status_t *out) {
  return channels(1, out);
}
bool hwmon_provide_i2c_status(channel_status_t *out) {
  return channels(2, out);
}

bool systemcore_diag_provide_team(char *out, size_t out_size) {
  fill(out, out_size, "1234");
  return true;
}

bool systemcore_diag_provide_wifi_ip(char *out, size_t out_size) {
  fill(out, out_size, "172.30.0.1");
  return true;
}

bool wifi_ap_provide_summary(char *out, size_t out_size) {
  fill(out, out_size, "IP 172.30.0.1\nSSID 9C306A2A\nPW 1c3a4103");
  return true;
}

bool systemcore_diag_provide_eth_ip(char *out, size_t out_size) {
  fill(out, out_size, "10.12.34.2");
  return true;
}

bool systemcore_diag_provide_canfd_active(char *out, size_t out_size) {
  fill(out, out_size, "No");
  return true;
}

bool systemcore_diag_provide_can_health(char *out, size_t out_size) {
  fill(out, out_size, "S0:OK S1:OK S2:OK S3:OK S4:OK");
  return true;
}

namespace {
bool g_can_synthetic = false;
}  // namespace

void fake_systemcore_diag_set_can_synthetic(bool synthetic) {
  g_can_synthetic = synthetic;
}

bool systemcore_diag_provide_can_status(can_status_t *out) {
  if (out == nullptr) {
    return false;
  }
  *out = {};
  if (g_can_synthetic) {
    // A different health on every bus, the same in every preview: healthy CAN 2.0, an
    // unhealthy bus, a healthy CAN-FD bus, a bus not heard from yet, and a nearly full FD bus.
    auto &b = out->buses;
    b[0] = {CAN_BUS_HEALTHY, true, 314, true, false};
    b[1] = {CAN_BUS_UNHEALTHY, false, 0, true, false};
    b[2] = {CAN_BUS_HEALTHY, true, 5678, true, true};
    b[3] = {CAN_BUS_HEALTH_UNKNOWN, false, 0, false, false};
    b[4] = {CAN_BUS_HEALTHY, true, 9999, true, true};
    return true;
  }
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    out->buses[i].health = CAN_BUS_HEALTHY;
    out->buses[i].utilization_known = true;
    out->buses[i].can_fd_known = true;
  }
  out->buses[2].can_fd = true;
  out->buses[2].utilization_hundredths_percent = 1200;
  return true;
}

namespace {
char g_cpu[16] = "8.5%";
char g_temp[16] =
    "59.0\xC2\xB0"
    "C";
}  // namespace

void fake_systemcore_diag_set_cpu_and_temp(const char *cpu, const char *temp) {
  fill(g_cpu, sizeof(g_cpu), cpu);
  fill(g_temp, sizeof(g_temp), temp);
}

bool systemcore_diag_provide_cpu_percent(char *out, size_t out_size) {
  fill(out, out_size, g_cpu);
  return true;
}

bool systemcore_diag_provide_temp_celsius(char *out, size_t out_size) {
  fill(out, out_size, g_temp);
  return true;
}

bool systemcore_diag_provide_storage_avail(char *out, size_t out_size) {
  fill(out, out_size, "4.8 GB");
  return true;
}

bool systemcore_diag_provide_ram_avail(char *out, size_t out_size) {
  fill(out, out_size, "3.4 GB");
  return true;
}

bool systemcore_diag_provide_emmc_status(char *out, size_t out_size) {
  fill(out, out_size, "good");
  return true;
}

namespace {
char g_faults[128] = "none";
}  // namespace

void fake_systemcore_diag_set_faults(const char *value) {
  fill(g_faults, sizeof(g_faults), value);
}

bool systemcore_diag_provide_faults(char *out, size_t out_size) {
  fill(out, out_size, g_faults);
  return true;
}

// The web page builder compiles this fake into the WebAssembly module it serves publicly, where the
// product name must not appear, so it overrides the default OS name (tools/pagebuilder/CMakeLists.txt).
#ifndef FAKE_SYSCORE_OSVER
#define FAKE_SYSCORE_OSVER "limelightosr-2027.0.0-alpha14"
#endif

namespace {
char g_osver[64] = FAKE_SYSCORE_OSVER;
}  // namespace

void fake_systemcore_diag_set_osver(const char *value) {
  fill(g_osver, sizeof(g_osver), value);
}

bool systemcore_diag_provide_osver(char *out, size_t out_size) {
  fill(out, out_size, g_osver);
  return true;
}

// --- Hub readouts (the custom-page presets that read more of the hub) -----------------------------------
// Absent by default, like the other hub values; a test or a golden scene sets what the widget shows.
// Hook indexes: see the FAKE_HUB_* enums in each section.

namespace {
enum { kFakeReadoutCount = 8 };
bool g_has_readout[kFakeReadoutCount] = {};
readout_t g_readouts[kFakeReadoutCount] = {};

enum { kFakeBoolCount = 4 };
bool g_has_hub_bool[kFakeBoolCount] = {};
bool g_hub_bool[kFakeBoolCount] = {};

enum { kFakeTextCount = 5 };
bool g_has_hub_text[kFakeTextCount] = {};
char g_hub_text[kFakeTextCount][96] = {};

bool provide_readout(int which, readout_t *out) {
  if (!g_has_readout[which]) {
    return false;
  }
  *out = g_readouts[which];
  return true;
}

bool provide_hub_bool(int which, bool *out) {
  if (!g_has_hub_bool[which]) {
    return false;
  }
  *out = g_hub_bool[which];
  return true;
}

bool provide_hub_text(int which, char *out, size_t out_size) {
  if (!g_has_hub_text[which]) {
    return false;
  }
  fill(out, out_size, g_hub_text[which]);
  return true;
}
}  // namespace

// Readouts: 0 fault_counts, 1 imu_attitude, 2 imu_motion, 3 net_wlan0, 4 net_eth0, 5 can_fps, 6 robot_info,
// 7 mc_banks.
void fake_systemcore_diag_set_readout(int which, bool has, const readout_t *readout) {
  if (which < 0 || which >= kFakeReadoutCount) {
    return;
  }
  g_has_readout[which] = has;
  g_readouts[which] = readout != nullptr ? *readout : readout_t{};
}

// Hub flags: 0 brownout_ok, 1 io_link_ok, 2 code_ready, 3 watchdog_active.
void fake_systemcore_diag_set_hub_bool(int which, bool has, bool value) {
  if (which < 0 || which >= kFakeBoolCount) {
    return;
  }
  g_has_hub_bool[which] = has;
  g_hub_bool[which] = value;
}

// Hub texts: 0 rail_3v3, 1 io_rate, 2 console_line, 3 console_error, 4 crash_info.
void fake_systemcore_diag_set_hub_text(int which, bool has, const char *text) {
  if (which < 0 || which >= kFakeTextCount) {
    return;
  }
  g_has_hub_text[which] = has;
  fill(g_hub_text[which], sizeof(g_hub_text[which]), text != nullptr ? text : "");
}

bool systemcore_diag_provide_brownout_ok(bool *ok) {
  return provide_hub_bool(0, ok);
}
bool systemcore_diag_provide_io_link_ok(bool *ok) {
  return provide_hub_bool(1, ok);
}
bool systemcore_diag_provide_code_ready(bool *ready) {
  return provide_hub_bool(2, ready);
}
bool systemcore_diag_provide_watchdog_active(bool *active) {
  return provide_hub_bool(3, active);
}
bool systemcore_diag_provide_rail_3v3(char *out, size_t out_size) {
  return provide_hub_text(0, out, out_size);
}
bool systemcore_diag_provide_io_rate(char *out, size_t out_size) {
  return provide_hub_text(1, out, out_size);
}
bool systemcore_diag_provide_console_line(char *out, size_t out_size) {
  return provide_hub_text(2, out, out_size);
}
bool systemcore_diag_provide_console_error(char *out, size_t out_size) {
  return provide_hub_text(3, out, out_size);
}
bool systemcore_diag_provide_crash_info(char *out, size_t out_size) {
  return provide_hub_text(4, out, out_size);
}
bool systemcore_diag_provide_fault_counts(readout_t *out) {
  return provide_readout(0, out);
}
bool systemcore_diag_provide_imu_attitude(readout_t *out) {
  return provide_readout(1, out);
}
bool systemcore_diag_provide_imu_motion(readout_t *out) {
  return provide_readout(2, out);
}
bool systemcore_diag_provide_net_wlan0(readout_t *out) {
  return provide_readout(3, out);
}
bool systemcore_diag_provide_net_eth0(readout_t *out) {
  return provide_readout(4, out);
}
bool systemcore_diag_provide_can_fps(readout_t *out) {
  return provide_readout(5, out);
}
bool systemcore_diag_provide_robot_info(readout_t *out) {
  return provide_readout(6, out);
}

namespace {
bool g_has_canivore = false;
canivore_status_t g_canivore{};
}  // namespace

// The CANivore the `canivore` widget reads: has = false is a hub that has sent nothing for it.
void fake_systemcore_diag_set_canivore(bool has, const canivore_status_t *status) {
  g_has_canivore = has;
  g_canivore = status != nullptr ? *status : canivore_status_t{};
}

bool systemcore_diag_provide_canivore_status(const char *name, canivore_status_t *out) {
  (void)name;
  if (out == nullptr || !g_has_canivore) {
    return false;
  }
  *out = g_canivore;
  return true;
}
bool systemcore_diag_provide_mc_banks(readout_t *out) {
  return provide_readout(7, out);
}

namespace {
void demo_row(readout_t *r, const char *label, const char *value, uint8_t level) {
  readout_row_t &row = r->row[r->count++];
  fill(row.label, sizeof(row.label), label);
  fill(row.value, sizeof(row.value), value);
  row.level = level;
}
}  // namespace

// Every hub preset showing a plausible healthy bench (the values measured on a real Systemcore, with one
// fault counter left over from earlier so a level other than "plain" shows). Used by the golden scenes and
// the page builder's preview; has = false takes it all away again.
void fake_systemcore_diag_set_hub_demo(bool has) {
  fake_systemcore_diag_set_hub_bool(0, has, true);
  fake_systemcore_diag_set_hub_bool(1, has, true);
  fake_systemcore_diag_set_hub_bool(2, has, true);
  fake_systemcore_diag_set_hub_bool(3, has, false);
  fake_systemcore_diag_set_hub_text(0, has, "0.00 A");
  fake_systemcore_diag_set_hub_text(1, has, "998 / 497 Hz");
  fake_systemcore_diag_set_hub_text(2, has, "Robot code started");
  fake_systemcore_diag_set_hub_text(3, has, "W: Loop time of 0.02s overrun");
  fake_systemcore_diag_set_hub_text(4, false, "");  // no crash on record: the pending look

  readout_t r{};
  demo_row(&r, "Brownout", "0", READOUT_NORMAL);
  demo_row(&r, "IO", "0", READOUT_NORMAL);
  demo_row(&r, "RSL", "0", READOUT_NORMAL);
  demo_row(&r, "USB", "0", READOUT_NORMAL);
  demo_row(&r, "Display", "123456", READOUT_WARN);
  demo_row(&r, "IMU", "0", READOUT_NORMAL);
  demo_row(&r, "CAN down", "0", READOUT_NORMAL);
  demo_row(&r, "CAN n/a", "0", READOUT_NORMAL);
  fake_systemcore_diag_set_readout(0, has, &r);

  r = {};
  demo_row(&r, "Pitch", "-0.7 deg", READOUT_NORMAL);
  demo_row(&r, "Roll", "0.5 deg", READOUT_NORMAL);
  demo_row(&r, "Yaw", "-1.1 deg", READOUT_NORMAL);
  fake_systemcore_diag_set_readout(1, has, &r);

  r = {};
  demo_row(&r, "Accel X", "0.01 g", READOUT_NORMAL);
  demo_row(&r, "Accel Y", "-0.02 g", READOUT_NORMAL);
  demo_row(&r, "Accel Z", "1.00 g", READOUT_NORMAL);
  demo_row(&r, "Gyro X", "-0.1 dps", READOUT_NORMAL);
  demo_row(&r, "Gyro Y", "0.1 dps", READOUT_NORMAL);
  demo_row(&r, "Gyro Z", "0.1 dps", READOUT_NORMAL);
  fake_systemcore_diag_set_readout(2, has, &r);

  r = {};
  demo_row(&r, "RX", "9 kbps", READOUT_NORMAL);
  demo_row(&r, "TX", "53 kbps", READOUT_NORMAL);
  demo_row(&r, "RX tot", "77332 B", READOUT_NORMAL);
  demo_row(&r, "TX tot", "7 MB", READOUT_NORMAL);
  fake_systemcore_diag_set_readout(3, has, &r);

  r = {};
  demo_row(&r, "RX", "1.27 Mbps", READOUT_NORMAL);
  demo_row(&r, "TX", "9 kbps", READOUT_NORMAL);
  demo_row(&r, "RX tot", "3 MB", READOUT_NORMAL);
  demo_row(&r, "TX tot", "592318 B", READOUT_NORMAL);
  fake_systemcore_diag_set_readout(4, has, &r);

  r = {};
  demo_row(&r, "S0", "0 fps", READOUT_PENDING);
  demo_row(&r, "S1", "0 fps", READOUT_PENDING);
  demo_row(&r, "S2", "357 fps", READOUT_GOOD);
  demo_row(&r, "S3", "0 fps", READOUT_PENDING);
  demo_row(&r, "S4", "0 fps", READOUT_PENDING);
  fake_systemcore_diag_set_readout(5, has, &r);

  r = {};
  demo_row(&r, "Code", "Running", READOUT_GOOD);
  demo_row(&r, "Watchdog", "Inactive", READOUT_NORMAL);
  demo_row(&r, "Language", "Java", READOUT_NORMAL);
  demo_row(&r, "Framework", "TimedRobot", READOUT_NORMAL);
  demo_row(&r, "WPILib", "2027.0.0-alpha-7", READOUT_NORMAL);
  fake_systemcore_diag_set_readout(6, has, &r);

  r = {};
  demo_row(&r, "Bank 0", "1.25 A 41 C", READOUT_NORMAL);
  demo_row(&r, "Bank 1", "OVER 9.80 A", READOUT_FAULT);
  demo_row(&r, "Bank 2", "--", READOUT_PENDING);
  demo_row(&r, "Bank 3", "--", READOUT_PENDING);
  demo_row(&r, "Bank 4", "--", READOUT_PENDING);
  fake_systemcore_diag_set_readout(7, has, &r);

  // The bench's CANivore: the reading measured on a real one (2.1 % estimated, 2 % on its own display).
  canivore_status_t canivore{};
  canivore.health = CAN_BUS_HEALTHY;
  canivore.utilization_known = true;
  canivore.utilization_hundredths_percent = 210;
  canivore.fps_known = true;
  canivore.frames_per_second = 288;
  fake_systemcore_diag_set_canivore(has, &canivore);
}
