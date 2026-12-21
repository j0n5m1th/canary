#pragma once

// Pure, host-tested formatting for the Systemcore readout widgets (the custom-page presets that read the
// internal hub: brownout, the 3.3 V rail, the IO link, fault counters, the IMU, network throughput, CAN
// frame rates, robot state, the robot console, the motor-controller banks). Each function takes values
// already fetched from systemcore_diag_protocol.h's getters, so it is testable with synthetic input and
// knows nothing about the transport or the demand-driven subscriptions behind them.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "readout.h"
#include "systemcore_diag_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

// --- The IO link ----------------------------------------------------------------------------------------
// The Systemcore and its RT subsystem exchange updates at a fixed rate: about 1000 Hz sent (/sys/iofreq) and
// about 500 Hz received (/sys/iorxfreq) on the bench (998 / 497 measured). A live link sits within a few
// percent of those; a dead one shows as a rate that has dropped away.
#define SYSDIAG_IO_NOMINAL_TX_HZ 1000
#define SYSDIAG_IO_NOMINAL_RX_HZ 500

typedef enum {
  SYSDIAG_IO_LINK_OK = 0,        // both rates at least 90% of nominal
  SYSDIAG_IO_LINK_DEGRADED = 1,  // at least one rate under 90% but both over 10%
  SYSDIAG_IO_LINK_DEAD = 2,      // at least one rate under 10% of nominal
} systemcore_diag_io_link_t;

systemcore_diag_io_link_t systemcore_diag_io_link_state(int64_t tx_hz, int64_t rx_hz);

// "998 / 497 Hz"
void systemcore_diag_format_io_rate(int64_t tx_hz, int64_t rx_hz, char *out, size_t out_size);

// "0.00 A" (the 3.3 V rail's current in amps).
void systemcore_diag_format_rail_3v3(double amps, char *out, size_t out_size);

// --- Readout builders -----------------------------------------------------------------------------------
// Each fills *out and returns true, or returns false when there is nothing to show yet.

// IOFaults' six occurrence counters (the raw 30-byte struct:IOFaults: six flags, then six little-endian
// int32 counts) in the order brownout, IO, RSL, USB, display, IMU, then the two CAN fault counters when
// given (NULL = unknown). A counter keeps climbing while its fault is active, so the value is a measure
// of how long: red while the fault flag is set now, amber for a count left over from earlier, plain at 0.
bool systemcore_diag_readout_fault_counts(const uint8_t *faults_data, size_t faults_len,
                                          const int64_t *can_down, const int64_t *can_unavail,
                                          readout_t *out);

bool systemcore_diag_readout_imu_attitude(const systemcore_diag_imu_t *imu, readout_t *out);
bool systemcore_diag_readout_imu_motion(const systemcore_diag_imu_t *imu, readout_t *out);

// RX and TX rate (kbps, or Mbps from 1000), then RX tot and TX tot, the bytes since boot.
bool systemcore_diag_readout_net(const systemcore_diag_net_t *net, readout_t *out);

// One row per bus ("S0".."S4"): frames per second; gray while a bus is idle.
bool systemcore_diag_readout_can_fps(const float *fps, size_t count, readout_t *out);

typedef struct {
  bool has_code, code;          // /Netcomm/Status/HasUserCode
  bool has_ready, ready;        // /Netcomm/Status/HasUserCodeReady
  bool has_watchdog, watchdog;  // /Netcomm/Control/WatchdogActive
  const char *language;         // NULL or "" = not known
  const char *framework;
  const char *wpilib;
} systemcore_diag_robot_info_t;
bool systemcore_diag_readout_robot_info(const systemcore_diag_robot_info_t *info, readout_t *out);

typedef struct {
  bool has_current, has_temp, has_fast, has_slow;
  int64_t current_ma;
  double temp_c;
  bool fast_fault, slow_fault;
} systemcore_diag_mc_bank_t;
// One row per bank ("Bank 0"...): current and temperature; red with "OVER" while an overcurrent fault flag
// is set. False when no bank has reported anything.
bool systemcore_diag_readout_mc_banks(const systemcore_diag_mc_bank_t *banks, size_t count,
                                      readout_t *out);

// The robot console's text for the one-line widgets: the Details of the latest ErrorInfo with "E: " (an
// error) or "W: " (a warning) in front, or the crash's Details with "CRASH: ".
void systemcore_diag_format_error_text(const systemcore_diag_console_info_t *info, char *out,
                                       size_t out_size);
void systemcore_diag_format_crash_text(const systemcore_diag_console_info_t *info, char *out,
                                       size_t out_size);

#ifdef __cplusplus
}
#endif
