// The cold diagnostics logging of the Systemcore hub client -- the one job of this file: the periodic
// one-line summary and the once-per-hub-session drift report, split out of systemcore_diag_client.cpp.
// It only reads: the hub client's own state arrives through hub_link.h, systemcore_diag_alerts.h and systemcore_diag_phonehome.h, the hub topic
// values through the by-name getters in systemcore_diag_protocol.h, and the hwmon readings through
// systemcore_status/hwmon_client.h. Debug-log text called from one poll, so nothing here is hot code:
// deliberately on no text_excludes list, it runs from flash.

#include <cstdint>

#include "pico/stdlib.h"

#include "alerts/alerts_table.h"
#include "debug_log.h"
#include "systemcore_status/hwmon_client.h"
#include "hub_link.h"
#include "systemcore_diag_alerts.h"
#include "systemcore_diag_logging.h"
#include "systemcore_diag_phonehome.h"
#include "systemcore_diag_protocol.h"
#include "systemcore_diag_schedule.h"

namespace {

using systemcore_diag_schedule::HubState;

const char *hub_state_name(HubState state) {
  switch (state) {
    case HubState::kIdle:
      return "IDLE";
    case HubState::kConnecting:
      return "CONNECTING";
    case HubState::kWaitHttp:
      return "WAIT_HTTP";
    case HubState::kOpen:
      return "OPEN";
    case HubState::kRetry:
      return "RETRY";
  }
  return "?";
}

// One-time-per-hub-session drift report (cold: called from the 4 s summary).
// The hub is undocumented and only validated on the OS images in
// kSystemcoreDiagValidatedOsVersions, so say loudly when it looks different:
// an unvalidated /sys/osver, and any expected topic that is missing, retyped
// or valueless once the (one-topic-per-request) subscriptions had time to land.
void report_hub_drift_once(HubState hub_state) {
  static uint8_t s_open_ticks;
  static bool s_osver_reported, s_compat_reported;
  if (hub_state != HubState::kOpen) {
    s_open_ticks = 0;
    s_osver_reported = s_compat_reported = false;
    return;
  }
  if (s_open_ticks < 255)
    ++s_open_ticks;

  char osver[48];
  if (!s_osver_reported && systemcore_diag_get_string(SYSDIAG_OSVER, osver, sizeof(osver))) {
    s_osver_reported = true;
    if (!systemcore_diag_osver_is_validated(osver)) {
      debug_log_linef("[SystemcoreDiag] untested OS version %s (validated: %s)\n", osver,
                      kSystemcoreDiagValidatedOsVersions[0]);
    }
  }

  constexpr uint8_t kCompatCheckAfterTicks = 4;  // x4 s, after the subscriptions have landed
  if (!s_compat_reported && s_open_ticks >= kCompatCheckAfterTicks) {
    s_compat_reported = true;
    uint32_t missing, retyped, no_value;
    if (!systemcore_diag_compat_check(&missing, &retyped, &no_value)) {
      char summary[192];
      systemcore_diag_format_compat(missing, retyped, no_value, summary, sizeof(summary));
      debug_log_linef("[SystemcoreDiag] hub layout differs from what was validated: %s\n", summary);
    }
  }
}

// Periodic one-line summary -- see this module's own diagnostics gap
// (unlike the main NT4/Alerts clients, this one had no ongoing visibility
// at all before this: a page showing no data on real hardware, with the
// hub TCP connection itself confirmed alive over SSH, had nothing else to
// go on). One char per known topic, in kSystemcoreDiagTopicNames order:
// '.' = no value yet, 'V' = has one.
void log_diagnostics_periodically() {
  static absolute_time_t s_next_log_at;
  if (!systemcore_diag_schedule::deadline_due(
          absolute_time_diff_us(get_absolute_time(), s_next_log_at))) {
    return;
  }
  s_next_log_at = make_timeout_time_ms(systemcore_diag_schedule::kDiagnosticsLogIntervalMs);

  // The hub client's own state for the lines below, read once per summary (it cannot change
  // mid-function: this runs inside systemcore_diag_client_poll(), above any hub I/O).
  const HubState hub_state = hub_link::state();
  const bool have_wlan0_ip = systemcore_diag_phonehome_have_wlan0_ip();
  const bool have_eth0_ip = systemcore_diag_phonehome_have_eth0_ip();
  const bool alerts_swept = hub_alerts::swept();

  char slots[SYSDIAG_CORE_TOPIC_COUNT + 1];
  for (size_t i = 0; i < SYSDIAG_CORE_TOPIC_COUNT; ++i) {
    // Buffers sized for the real values (osver is ~30 chars, faults_data is
    // 30 bytes): smaller ones would make get_string()/get_raw() fail their
    // out_size check and this diagnostic report those topics as missing.
    double d;
    int64_t iv;
    bool b;
    char s[48];
    uint8_t raw[48];
    size_t out_len;
    double arr[8];
    size_t out_count;
    int32_t io_val, io_rate;
    const auto topic = (systemcore_diag_topic_t)i;
    const bool has_value =
        systemcore_diag_get_double(topic, &d) || systemcore_diag_get_int(topic, &iv) ||
        systemcore_diag_get_bool(topic, &b) || systemcore_diag_get_string(topic, s, sizeof(s)) ||
        systemcore_diag_get_raw(topic, raw, sizeof(raw), &out_len) ||
        systemcore_diag_get_double_array(topic, arr, 8, &out_count) ||
        (i >= SYSDIAG_IO0 && systemcore_diag_get_io_channel(i - SYSDIAG_IO0, &io_val, &io_rate));
    slots[i] = has_value ? 'V' : (systemcore_diag_is_announced(topic) ? 'a' : '.');
  }
  slots[SYSDIAG_CORE_TOPIC_COUNT] = '\0';

  // The on-demand groups the widgets on screen have subscribed, as a digit per group: its number if
  // subscribed, '-' if not.
  char groups[SYSDIAG_GROUP_COUNT];
  for (size_t g = SYSDIAG_GROUP_CORE + 1; g < SYSDIAG_GROUP_COUNT; ++g) {
    groups[g - 1] = hub_link::demand_subscribed(static_cast<systemcore_diag_group_t>(g))
                        ? (char)('0' + g)
                        : '-';
  }
  groups[SYSDIAG_GROUP_COUNT - 1] = '\0';

  bool any_is_fd = false;
  for (size_t i = 0; i < SYSTEMCORE_DIAG_CAN_BUS_COUNT; ++i) {
    bool is_fd;
    if (systemcore_diag_get_canbus_is_fd(i, &is_fd))
      any_is_fd = true;
  }

  report_hub_drift_once(hub_state);

  // What the channel cards are being given (hwmon readings exist only while a card is on screen).
  uint8_t usb_ports = 0, usb_mask = 0, i2c_buses = 0, i2c_devices[4] = {};
  const bool have_usb = hwmon_usb_ports(&usb_ports, &usb_mask);
  const bool have_i2c = hwmon_i2c_buses(&i2c_buses, i2c_devices, 4);
  debug_log_linef("[SystemcoreDiag] usb=%s%u/0x%02x i2c=%s%u:%u,%u", have_usb ? "" : "-", usb_ports,
                  usb_mask, have_i2c ? "" : "-", i2c_buses, i2c_devices[0], i2c_devices[1]);

  debug_log_linef(
      "[SystemcoreDiag] hub=%s slots=%s groups=%s wifiIp=%d ethIp=%d canInfo=%d alerts=%u/%u%s\n",
      hub_state_name(hub_state), slots, groups, (int)have_wlan0_ip, (int)have_eth0_ip,
      (int)any_is_fd, (unsigned)alerts_table_active_count(), (unsigned)alerts_table_count(),
      alerts_swept ? "" : " (taking snapshot)");
}

}  // namespace

void systemcore_diag_log_diagnostics_periodically() {
  log_diagnostics_periodically();
}
