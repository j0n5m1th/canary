// The read-only views the pages draw from the Systemcore's diagnostics hub: each
// systemcore_diag_provide_* turns the values the client has stored (through the by-name getters in
// systemcore_diag_protocol.h) into one widget's text, flag or readout card. Split out of
// systemcore_diag_client.cpp, which keeps the Hub link (hub_link.h: the transport and the demand
// scheduling); the alerts subscription is systemcore_diag_alerts.cpp, the UDP phone-home
// systemcore_diag_phonehome.cpp, the package-alert publisher systemcore_diag_pkg_alert.cpp and the cold
// periodic diagnostics logging systemcore_diag_logging.cpp.

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "canivore_hold.h"
#include "uptime_ms.h"
#include "systemcore_diag_client.h"
#include "hub_link.h"
#include "systemcore_diag_protocol.h"
#include "systemcore_diag_readout.h"

// --- Reading a topic is wanting it ------------------------------------------------------------------------

// A Provider reads an on-demand topic only while a widget on screen shows it, so the read is the claim: it
// asks for the topic's Demand group (systemcore_diag_topic_group(), the same mapping the subscriber uses, so
// a Provider cannot name the wrong group) before it looks at the stored value, even when nothing has been
// announced yet. Only on-demand topics are read through here: reading a core topic asks for nothing.
namespace {
void claim(systemcore_diag_topic_t topic) {
  hub_link::want(systemcore_diag_topic_group(topic));
}

// One of the by-topic getters of systemcore_diag_protocol.h (those whose first argument is the topic), for
// an on-demand topic.
template <typename Getter, typename... Args>
bool read_topic(systemcore_diag_topic_t topic, Getter getter, Args... args) {
  claim(topic);
  return getter(topic, args...);
}
}  // namespace

// --- LocalKeyValueProvider implementations ---------------------------------

bool systemcore_diag_provide_team(char *out, size_t out_size) {
  int64_t team;
  if (!systemcore_diag_get_int(SYSDIAG_TEAMNUM, &team)) {
    return false;
  }
  snprintf(out, out_size, "%lld", (long long)team);
  return true;
}

bool systemcore_diag_provide_battery_volts(double *volts) {
  return systemcore_diag_get_double(SYSDIAG_BATTERY, volts);
}

bool systemcore_diag_provide_code_running(bool *running) {
  return systemcore_diag_get_bool(SYSDIAG_HAS_USER_CODE, running);
}

namespace {
bool subsystem_ok(systemcore_diag_subsystem_t subsystem, bool *ok) {
  uint8_t data[64];
  size_t len;
  if (!systemcore_diag_get_raw(SYSDIAG_FAULTS_DATA, data, sizeof(data), &len)) {
    return false;
  }
  return systemcore_diag_faults_subsystem_ok(data, len, subsystem, ok);
}
}  // namespace

bool systemcore_diag_provide_usb_ok(bool *ok) {
  return subsystem_ok(SYSDIAG_SUBSYSTEM_USB, ok);
}

bool systemcore_diag_provide_rsl_ok(bool *ok) {
  return subsystem_ok(SYSDIAG_SUBSYSTEM_RSL, ok);
}

bool systemcore_diag_provide_io_ok(bool *ok) {
  return subsystem_ok(SYSDIAG_SUBSYSTEM_IO, ok);
}

bool systemcore_diag_provide_i2c_ok(bool *ok) {
  return subsystem_ok(SYSDIAG_SUBSYSTEM_I2C, ok);
}

// --- Channel status: the overall fault flag, and what each channel is doing ---------------------------

namespace {
uint8_t fault_of(systemcore_diag_subsystem_t subsystem) {
  bool ok;
  if (!subsystem_ok(subsystem, &ok)) {
    return CHANNEL_FAULT_UNKNOWN;
  }
  return ok ? CHANNEL_FAULT_NONE : CHANNEL_FAULT_PRESENT;
}
}  // namespace

// SmartIO: a fault flag from the hub's IOFaults and a channel each from /io/N/dataget.
bool systemcore_diag_provide_io_status(channel_status_t *out) {
  *out = {};
  out->fault = fault_of(SYSDIAG_SUBSYSTEM_IO);
  out->count = SYSTEMCORE_DIAG_IO_CHANNEL_COUNT;
  bool any = out->fault != CHANNEL_FAULT_UNKNOWN;
  for (size_t i = 0; i < SYSTEMCORE_DIAG_IO_CHANNEL_COUNT; ++i) {
    int32_t val, rate;
    if (systemcore_diag_get_io_channel(i, &val, &rate)) {
      out->state[i] = systemcore_diag_io_channel_state(val, rate);
      any = true;
    }
  }
  return any;
}

// --- Hub readouts (custom-page presets): each read of an on-demand topic asks for its group -------------

// Brownout: either the hub's /sys/brownout counter or the IOFaults brownout flag reads as a brownout. What a
// real brownout looks like is not known yet (both read 0 on the bench), so either one counts.
bool systemcore_diag_provide_brownout_ok(bool *ok) {
  bool known = false;
  bool healthy = true;
  int64_t count;
  if (read_topic(SYSDIAG_BROWNOUT, systemcore_diag_get_int, &count)) {
    known = true;
    healthy = healthy && count == 0;
  }
  uint8_t data[64];
  size_t len;
  bool flag_active;
  if (systemcore_diag_get_raw(SYSDIAG_FAULTS_DATA, data, sizeof(data), &len) &&
      systemcore_diag_faults_brownout(data, len, &flag_active)) {
    known = true;
    healthy = healthy && !flag_active;
  }
  *ok = healthy;
  return known;
}

bool systemcore_diag_provide_rail_3v3(char *out, size_t out_size) {
  double amps;
  if (!read_topic(SYSDIAG_CURRENT3V3, systemcore_diag_get_double, &amps)) {
    return false;
  }
  systemcore_diag_format_rail_3v3(amps, out, out_size);
  return true;
}

namespace {
bool io_rates(int64_t *tx, int64_t *rx) {
  return read_topic(SYSDIAG_IOFREQ, systemcore_diag_get_int, tx) &&
         read_topic(SYSDIAG_IORXFREQ, systemcore_diag_get_int, rx);
}
}  // namespace

bool systemcore_diag_provide_io_link_ok(bool *ok) {
  int64_t tx, rx;
  if (!io_rates(&tx, &rx)) {
    return false;
  }
  *ok = systemcore_diag_io_link_state(tx, rx) == SYSDIAG_IO_LINK_OK;
  return true;
}

bool systemcore_diag_provide_io_rate(char *out, size_t out_size) {
  int64_t tx, rx;
  if (!io_rates(&tx, &rx)) {
    return false;
  }
  systemcore_diag_format_io_rate(tx, rx, out, out_size);
  return true;
}

bool systemcore_diag_provide_fault_counts(readout_t *out) {
  int64_t down, unavail;
  const bool have_down = read_topic(SYSDIAG_FAULTCOUNT_CAN_DOWN, systemcore_diag_get_int, &down);
  const bool have_unavail =
      read_topic(SYSDIAG_FAULTCOUNT_CAN_UNAVAIL, systemcore_diag_get_int, &unavail);
  uint8_t data[64];
  size_t len;
  if (!systemcore_diag_get_raw(SYSDIAG_FAULTS_DATA, data, sizeof(data), &len)) {
    return false;
  }
  return systemcore_diag_readout_fault_counts(data, len, have_down ? &down : nullptr,
                                              have_unavail ? &unavail : nullptr, out);
}

bool systemcore_diag_provide_imu_attitude(readout_t *out) {
  claim(SYSDIAG_IMU_DATA);
  systemcore_diag_imu_t imu;
  return systemcore_diag_get_imu(&imu) && systemcore_diag_readout_imu_attitude(&imu, out);
}

bool systemcore_diag_provide_imu_motion(readout_t *out) {
  claim(SYSDIAG_IMU_DATA);
  systemcore_diag_imu_t imu;
  return systemcore_diag_get_imu(&imu) && systemcore_diag_readout_imu_motion(&imu, out);
}

namespace {
bool net_readout(size_t iface, readout_t *out) {
  claim(systemcore_diag_net_topic(iface));
  systemcore_diag_net_t net;
  return systemcore_diag_get_net(iface, &net) && systemcore_diag_readout_net(&net, out);
}
}  // namespace

bool systemcore_diag_provide_net_wlan0(readout_t *out) {
  return net_readout(SYSDIAG_IFACE_WLAN0, out);
}

bool systemcore_diag_provide_net_eth0(readout_t *out) {
  return net_readout(SYSDIAG_IFACE_ETH0, out);
}

bool systemcore_diag_provide_can_fps(readout_t *out) {
  claim(SYSDIAG_CANBUSFPS);
  float fps[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
  size_t count;
  return systemcore_diag_get_can_fps(fps, SYSTEMCORE_DIAG_CAN_BUS_COUNT, &count) &&
         systemcore_diag_readout_can_fps(fps, count, out);
}

bool systemcore_diag_provide_canivore_status(const char *name, canivore_status_t *out) {
  if (out == nullptr) {
    return false;
  }
  // Before the pick: nothing is announced until the group is subscribed.
  claim(SYSDIAG_CANIVORE_FIRST);
  const int iface = systemcore_diag_canivore_pick(name);
  systemcore_diag_canivore_t reading;
  if (iface < 0 || !systemcore_diag_get_canivore(static_cast<size_t>(iface), &reading)) {
    return false;
  }
  // One hold per interface: the page names one CANivore, but two widgets may name the same one.
  static canivore::Hold holds[SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT];
  *out = {};
  out->health =
      holds[iface].unhealthy(reading.error_seq, uptime_ms()) ? CAN_BUS_UNHEALTHY : CAN_BUS_HEALTHY;
  out->utilization_known = reading.util_known;
  out->utilization_hundredths_percent = reading.util_hundredths_percent;
  out->fps_known = reading.util_known;
  out->frames_per_second = reading.fps;
  return true;
}

bool systemcore_diag_provide_code_ready(bool *ready) {
  return read_topic(SYSDIAG_CODE_READY, systemcore_diag_get_bool, ready);
}

bool systemcore_diag_provide_watchdog_active(bool *active) {
  return read_topic(SYSDIAG_WATCHDOG, systemcore_diag_get_bool, active);
}

bool systemcore_diag_provide_robot_info(readout_t *out) {
  char language[16], framework[24], wpilib[24];  // the protocol's own string storage sizes
  systemcore_diag_robot_info_t info = {};
  info.has_code = systemcore_diag_get_bool(SYSDIAG_HAS_USER_CODE, &info.code);
  info.has_ready = read_topic(SYSDIAG_CODE_READY, systemcore_diag_get_bool, &info.ready);
  info.has_watchdog = read_topic(SYSDIAG_WATCHDOG, systemcore_diag_get_bool, &info.watchdog);
  info.language =
      read_topic(SYSDIAG_LANGUAGE, systemcore_diag_get_string, language, sizeof(language))
          ? language
          : nullptr;
  info.framework =
      read_topic(SYSDIAG_FRAMEWORK, systemcore_diag_get_string, framework, sizeof(framework))
          ? framework
          : nullptr;
  info.wpilib =
      read_topic(SYSDIAG_WPILIB_VERSION, systemcore_diag_get_string, wpilib, sizeof(wpilib))
          ? wpilib
          : nullptr;
  return systemcore_diag_readout_robot_info(&info, out);
}

bool systemcore_diag_provide_console_line(char *out, size_t out_size) {
  return read_topic(SYSDIAG_CONSOLE_LINE, systemcore_diag_get_string, out, out_size) &&
         out[0] != '\0';
}

bool systemcore_diag_provide_console_error(char *out, size_t out_size) {
  systemcore_diag_console_info_t info;
  if (!read_topic(SYSDIAG_ERROR_INFO, systemcore_diag_get_console_info, &info)) {
    return false;
  }
  systemcore_diag_format_error_text(&info, out, out_size);
  return out[0] != '\0';
}

bool systemcore_diag_provide_crash_info(char *out, size_t out_size) {
  systemcore_diag_console_info_t info;
  if (!read_topic(SYSDIAG_CRASH_INFO, systemcore_diag_get_console_info, &info)) {
    return false;
  }
  systemcore_diag_format_crash_text(&info, out, out_size);
  return out[0] != '\0';
}

bool systemcore_diag_provide_mc_banks(readout_t *out) {
  claim(SYSDIAG_MC_BANKS_FIRST);  // one claim for the whole group, then plain reads of its 20 slots
  systemcore_diag_mc_bank_t banks[SYSTEMCORE_DIAG_MC_BANK_COUNT] = {};
  for (int b = 0; b < SYSTEMCORE_DIAG_MC_BANK_COUNT; ++b) {
    systemcore_diag_mc_bank_t &bank = banks[b];
    bank.has_current =
        systemcore_diag_get_int(SYSDIAG_MC_BANK_SLOT(b, SYSDIAG_MC_CURRENT_MA), &bank.current_ma);
    bank.has_temp =
        systemcore_diag_get_double(SYSDIAG_MC_BANK_SLOT(b, SYSDIAG_MC_TEMP), &bank.temp_c);
    bank.has_fast =
        systemcore_diag_get_bool(SYSDIAG_MC_BANK_SLOT(b, SYSDIAG_MC_FAST_FAULT), &bank.fast_fault);
    bank.has_slow =
        systemcore_diag_get_bool(SYSDIAG_MC_BANK_SLOT(b, SYSDIAG_MC_SLOW_FAULT), &bank.slow_fault);
  }
  return systemcore_diag_readout_mc_banks(banks, SYSTEMCORE_DIAG_MC_BANK_COUNT, out);
}

bool systemcore_diag_provide_display_ok(bool *ok) {
  return subsystem_ok(SYSDIAG_SUBSYSTEM_DISPLAY, ok);
}

bool systemcore_diag_provide_imu_ok(bool *ok) {
  return subsystem_ok(SYSDIAG_SUBSYSTEM_IMU, ok);
}

bool systemcore_diag_provide_canfd_active(char *out, size_t out_size) {
  bool active;
  if (!systemcore_diag_get_bool(SYSDIAG_CANFD_ACTIVE, &active)) {
    return false;
  }
  snprintf(out, out_size, "%s", active ? "Yes" : "No");
  return true;
}

bool systemcore_diag_provide_can_health(char *out, size_t out_size) {
  double health[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
  size_t count;
  if (!systemcore_diag_get_double_array(SYSDIAG_CANBUSHEALTH, health, SYSTEMCORE_DIAG_CAN_BUS_COUNT,
                                        &count)) {
    return false;
  }
  return systemcore_diag_format_can_health(health, count, out, out_size);
}

bool systemcore_diag_provide_can_status(can_status_t *out) {
  if (out == nullptr) {
    return false;
  }

  double utilization[SYSTEMCORE_DIAG_CAN_BUS_COUNT * SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS] = {};
  size_t utilization_count = 0;
  const bool has_utilization = systemcore_diag_get_double_array(
      SYSDIAG_CANBUSUTIL, utilization,
      SYSTEMCORE_DIAG_CAN_BUS_COUNT * SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS, &utilization_count);

  double health[SYSTEMCORE_DIAG_CAN_BUS_COUNT] = {};
  size_t health_count = 0;
  const bool has_health = systemcore_diag_get_double_array(
      SYSDIAG_CANBUSHEALTH, health, SYSTEMCORE_DIAG_CAN_BUS_COUNT, &health_count);

  // One bit per bus: an unknown flag leaves only its own bit clear.
  uint32_t is_fd_known_mask = 0;
  uint32_t is_fd_mask = 0;
  for (size_t bus = 0; bus < SYSTEMCORE_DIAG_CAN_BUS_COUNT; ++bus) {
    bool is_fd = false;
    if (systemcore_diag_get_canbus_is_fd(bus, &is_fd)) {
      is_fd_known_mask |= 1u << bus;
      if (is_fd)
        is_fd_mask |= 1u << bus;
    }
  }

  return systemcore_diag_build_can_status(
      has_utilization ? utilization : nullptr, has_utilization ? utilization_count : 0,
      has_health ? health : nullptr, has_health ? health_count : 0, is_fd_known_mask, is_fd_mask,
      out);
}

bool systemcore_diag_provide_cpu_percent(char *out, size_t out_size) {
  double cpu;
  if (!systemcore_diag_get_double(SYSDIAG_CPU, &cpu)) {
    return false;
  }
  snprintf(out, out_size, "%.1f%%", cpu);
  return true;
}

bool systemcore_diag_provide_temp_celsius(char *out, size_t out_size) {
  double temp;
  if (!systemcore_diag_get_double(SYSDIAG_TEMP, &temp)) {
    return false;
  }
  snprintf(out, out_size,
           "%.1f\xC2\xB0"
           "C",
           temp);  // U+00B0 DEGREE SIGN, UTF-8
  return true;
}

bool systemcore_diag_provide_storage_avail(char *out, size_t out_size) {
  int64_t bytes;
  if (!systemcore_diag_get_int(SYSDIAG_STORAGEAVAIL, &bytes)) {
    return false;
  }
  systemcore_diag_format_bytes(bytes, out, out_size);
  return true;
}

bool systemcore_diag_provide_ram_avail(char *out, size_t out_size) {
  int64_t bytes;
  if (!systemcore_diag_get_int(SYSDIAG_RAMAVAIL, &bytes)) {
    return false;
  }
  systemcore_diag_format_bytes(bytes, out, out_size);
  return true;
}

bool systemcore_diag_provide_emmc_status(char *out, size_t out_size) {
  return systemcore_diag_get_string(SYSDIAG_EMMC_STATUS, out, out_size);
}

bool systemcore_diag_provide_faults(char *out, size_t out_size) {
  uint8_t data[64];
  size_t len;
  if (!systemcore_diag_get_raw(SYSDIAG_FAULTS_DATA, data, sizeof(data), &len)) {
    return false;
  }
  return systemcore_diag_format_faults(data, len, out, out_size);
}

bool systemcore_diag_provide_osver(char *out, size_t out_size) {
  return systemcore_diag_get_string(SYSDIAG_OSVER, out, out_size);
}
