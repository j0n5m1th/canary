#include "systemcore_diag_readout.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static readout_row_t *add_row(readout_t *out, const char *label, uint8_t level) {
  if (out->count >= READOUT_MAX_ROWS) {
    return NULL;
  }
  readout_row_t *row = &out->row[out->count++];
  snprintf(row->label, sizeof(row->label), "%s", label);
  row->value[0] = '\0';
  row->level = level;
  return row;
}

static void set_row(readout_t *out, const char *label, uint8_t level, const char *fmt, ...) {
  readout_row_t *row = add_row(out, label, level);
  if (row == NULL) {
    return;
  }
  va_list args;
  va_start(args, fmt);
  vsnprintf(row->value, sizeof(row->value), fmt, args);
  va_end(args);
}

// --- IO link ------------------------------------------------------------------------------------------

systemcore_diag_io_link_t systemcore_diag_io_link_state(int64_t tx_hz, int64_t rx_hz) {
  if (tx_hz * 10 < SYSDIAG_IO_NOMINAL_TX_HZ || rx_hz * 10 < SYSDIAG_IO_NOMINAL_RX_HZ) {
    return SYSDIAG_IO_LINK_DEAD;
  }
  if (tx_hz * 10 < SYSDIAG_IO_NOMINAL_TX_HZ * 9 || rx_hz * 10 < SYSDIAG_IO_NOMINAL_RX_HZ * 9) {
    return SYSDIAG_IO_LINK_DEGRADED;
  }
  return SYSDIAG_IO_LINK_OK;
}

void systemcore_diag_format_io_rate(int64_t tx_hz, int64_t rx_hz, char *out, size_t out_size) {
  if (out == NULL || out_size == 0) {
    return;
  }
  snprintf(out, out_size, "%d / %d Hz", (int)tx_hz, (int)rx_hz);
}

void systemcore_diag_format_rail_3v3(double amps, char *out, size_t out_size) {
  if (out == NULL || out_size == 0) {
    return;
  }
  snprintf(out, out_size, "%.2f A", amps);
}

// --- Fault counters -----------------------------------------------------------------------------------

static int32_t le_i32(const uint8_t *p) {
  return (int32_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
                   ((uint32_t)p[3] << 24));
}

bool systemcore_diag_readout_fault_counts(const uint8_t *faults_data, size_t faults_len,
                                          const int64_t *can_down, const int64_t *can_unavail,
                                          readout_t *out) {
  enum { kFlags = 6, kCounts = 6, kLen = kFlags + 4 * kCounts };
  static const char *const kNames[kFlags] = {"Brownout", "IO", "RSL", "USB", "Display", "IMU"};
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  if (faults_data == NULL || faults_len < kLen) {
    return false;
  }
  for (int i = 0; i < kFlags; ++i) {
    const int32_t count = le_i32(faults_data + kFlags + 4 * i);
    const uint8_t level =
        faults_data[i] != 0 ? READOUT_FAULT : (count > 0 ? READOUT_WARN : READOUT_NORMAL);
    set_row(out, kNames[i], level, "%ld", (long)count);
  }
  if (can_down != NULL) {
    set_row(out, "CAN down", *can_down > 0 ? READOUT_WARN : READOUT_NORMAL, "%ld", (long)*can_down);
  }
  if (can_unavail != NULL) {
    set_row(out, "CAN n/a", *can_unavail > 0 ? READOUT_WARN : READOUT_NORMAL, "%ld",
            (long)*can_unavail);
  }
  return true;
}

// --- IMU ----------------------------------------------------------------------------------------------

bool systemcore_diag_readout_imu_attitude(const systemcore_diag_imu_t *imu, readout_t *out) {
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  if (imu == NULL) {
    return false;
  }
  set_row(out, "Pitch", READOUT_NORMAL, "%.1f deg", (double)imu->pitch);
  set_row(out, "Roll", READOUT_NORMAL, "%.1f deg", (double)imu->roll);
  set_row(out, "Yaw", READOUT_NORMAL, "%.1f deg", (double)imu->yaw);
  return true;
}

bool systemcore_diag_readout_imu_motion(const systemcore_diag_imu_t *imu, readout_t *out) {
  static const char *const kAxis[3] = {"X", "Y", "Z"};
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  if (imu == NULL) {
    return false;
  }
  char label[READOUT_LABEL_MAX];
  for (int i = 0; i < 3; ++i) {
    snprintf(label, sizeof(label), "Accel %s", kAxis[i]);
    set_row(out, label, READOUT_NORMAL, "%.2f g", (double)imu->accel[i]);
  }
  for (int i = 0; i < 3; ++i) {
    snprintf(label, sizeof(label), "Gyro %s", kAxis[i]);
    set_row(out, label, READOUT_NORMAL, "%.1f dps", (double)imu->gyro[i]);
  }
  return true;
}

// --- Network ------------------------------------------------------------------------------------------

static void format_rate(float kbps, char *out, size_t out_size) {
  if (kbps >= 1000.0f) {
    snprintf(out, out_size, "%.2f Mbps", (double)kbps / 1000.0);
  } else {
    snprintf(out, out_size, "%.0f kbps", (double)kbps);
  }
}

bool systemcore_diag_readout_net(const systemcore_diag_net_t *net, readout_t *out) {
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  if (net == NULL) {
    return false;
  }
  char text[READOUT_VALUE_MAX];
  readout_row_t *row = add_row(out, "RX", READOUT_NORMAL);
  format_rate(net->rx_kbps, text, sizeof(text));
  snprintf(row->value, sizeof(row->value), "%s", text);
  row = add_row(out, "TX", READOUT_NORMAL);
  format_rate(net->tx_kbps, text, sizeof(text));
  snprintf(row->value, sizeof(row->value), "%s", text);
  row = add_row(out, "RX tot", READOUT_NORMAL);
  systemcore_diag_format_bytes((int64_t)net->rx_bytes, row->value, sizeof(row->value));
  row = add_row(out, "TX tot", READOUT_NORMAL);
  systemcore_diag_format_bytes((int64_t)net->tx_bytes, row->value, sizeof(row->value));
  return true;
}

// --- CAN frame rate -----------------------------------------------------------------------------------

bool systemcore_diag_readout_can_fps(const float *fps, size_t count, readout_t *out) {
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  if (fps == NULL || count == 0) {
    return false;
  }
  char label[READOUT_LABEL_MAX];
  for (size_t i = 0; i < count && i < READOUT_MAX_ROWS; ++i) {
    snprintf(label, sizeof(label), "S%u", (unsigned)i);
    set_row(out, label, fps[i] > 0.5f ? READOUT_GOOD : READOUT_PENDING, "%.0f fps", (double)fps[i]);
  }
  return true;
}

// --- Robot state --------------------------------------------------------------------------------------

static bool known(const char *s) {
  return s != NULL && s[0] != '\0';
}

bool systemcore_diag_readout_robot_info(const systemcore_diag_robot_info_t *info, readout_t *out) {
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  if (info == NULL) {
    return false;
  }
  bool any = false;
  if (info->has_code) {
    any = true;
    if (!info->code) {
      set_row(out, "Code", READOUT_WARN, "None");
    } else if (info->has_ready && !info->ready) {
      set_row(out, "Code", READOUT_WARN, "Starting");
    } else {
      set_row(out, "Code", READOUT_GOOD, "Running");
    }
  } else {
    set_row(out, "Code", READOUT_PENDING, "--");
  }
  if (info->has_watchdog) {
    any = true;
    set_row(out, "Watchdog", info->watchdog ? READOUT_GOOD : READOUT_NORMAL,
            info->watchdog ? "Active" : "Inactive");
  } else {
    set_row(out, "Watchdog", READOUT_PENDING, "--");
  }
  const char *const labels[3] = {"Language", "Framework", "WPILib"};
  const char *const values[3] = {info->language, info->framework, info->wpilib};
  for (int i = 0; i < 3; ++i) {
    if (known(values[i])) {
      any = true;
      set_row(out, labels[i], READOUT_NORMAL, "%s", values[i]);
    } else {
      set_row(out, labels[i], READOUT_PENDING, "--");
    }
  }
  return any;
}

// --- Motor-controller banks ---------------------------------------------------------------------------

bool systemcore_diag_readout_mc_banks(const systemcore_diag_mc_bank_t *banks, size_t count,
                                      readout_t *out) {
  if (out == NULL) {
    return false;
  }
  memset(out, 0, sizeof(*out));
  if (banks == NULL) {
    return false;
  }
  bool any = false;
  char label[READOUT_LABEL_MAX];
  for (size_t i = 0; i < count && i < READOUT_MAX_ROWS; ++i) {
    const systemcore_diag_mc_bank_t *b = &banks[i];
    snprintf(label, sizeof(label), "Bank %u", (unsigned)i);
    const bool seen = b->has_current || b->has_temp || b->has_fast || b->has_slow;
    if (!seen) {
      set_row(out, label, READOUT_PENDING, "--");
      continue;
    }
    any = true;
    const bool over = (b->has_fast && b->fast_fault) || (b->has_slow && b->slow_fault);
    readout_row_t *row = add_row(out, label, over ? READOUT_FAULT : READOUT_NORMAL);
    char current[8] = "";
    char temp[8] = "";
    if (b->has_current) {
      snprintf(current, sizeof(current), "%.2f A", (double)b->current_ma / 1000.0);
    }
    if (b->has_temp) {
      snprintf(temp, sizeof(temp), "%.0f C", b->temp_c);
    }
    // An overcurrent row spends its width on the word and the current; the temperature is shown again as
    // soon as the fault clears (and the longest text, "OVER 40.00 A", fits READOUT_VALUE_MAX).
    if (over) {
      snprintf(row->value, sizeof(row->value), "OVER %s", current);
    } else {
      snprintf(row->value, sizeof(row->value), "%s%s%s", current,
               (b->has_current && b->has_temp) ? " " : "", temp);
    }
  }
  return any;
}

// --- Robot console ------------------------------------------------------------------------------------

void systemcore_diag_format_error_text(const systemcore_diag_console_info_t *info, char *out,
                                       size_t out_size) {
  if (out == NULL || out_size == 0) {
    return;
  }
  out[0] = '\0';
  if (info == NULL || info->text[0] == '\0') {
    return;
  }
  snprintf(out, out_size, "%s%s", info->is_error ? "E: " : "W: ", info->text);
}

void systemcore_diag_format_crash_text(const systemcore_diag_console_info_t *info, char *out,
                                       size_t out_size) {
  if (out == NULL || out_size == 0) {
    return;
  }
  out[0] = '\0';
  if (info == NULL || info->text[0] == '\0') {
    return;
  }
  snprintf(out, out_size, "CRASH: %s", info->text);
}
