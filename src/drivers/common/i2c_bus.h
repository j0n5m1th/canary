#pragma once

#include <cstdint>

// Pure, hardware-free I2C transfer-failure tracking for the drivers on this
// board's I2C bus (the touch controller and the IMU share one bus and the
// exact same failure policy, so it lives here once -- each driver keeps its
// own chip-specific register wrappers and feeds every transfer's SDK result
// to note(); see tests/drivers/common/test_i2c_bus.cpp for the host tests of
// this file). Deliberately includes no pico/SDK headers, so it is
// host-testable: the caller tells note() whether the result was a timeout
// instead of this header naming PICO_ERROR_TIMEOUT itself.

// Per-transfer I2C timeout. The SDK's plain i2c_*_blocking() calls spin
// forever if a device holds the bus (SCL stretched low, or stuck mid-
// transfer -- this board has a documented history of a slave holding SDA
// at power-on, see recover_i2c_bus() in board_amoled164.cpp), and with no
// RTOS that freezes the whole firmware until the watchdog reboots it. A
// boot hang reported as "HUNG:board: i2c init done" (the checkpoint just
// before the first touch-controller transfer) fits that. The longest
// normal transfer on this bus is ~0.7 ms at 100 kHz, so 5 ms is pure margin.
//
// The timeout value's type: i2c_*_timeout_us() takes a uint, spelled
// unsigned int here because this header includes no pico headers.
constexpr unsigned int kI2cTimeoutUs = 5000;

// A timeout, or this many failures in a row, latches the bus error (see
// take_bus_error()) and the board layer recovers the bus. An isolated NACK
// does not: the touch controller on this bus NACKs a read every ~13 s in
// normal operation (seen on the board), and a slave actually holding the
// bus fails every transfer, not one -- so one NACK must never latch.
constexpr uint32_t kFailuresBeforeBusError = 3;

// The failure-tracking state one I2C driver instance holds: the latched bus
// error the board layer drains, the failures in a row right now, and the
// lifetime counters the bus diagnostics trace prints
// (src/boards/amoled164/board_touch_trace.cpp). Members default-init, so a
// driver's constructor does not touch them.
class I2cFailureTracker {
public:
  // Records one transfer's SDK result (bytes transferred on success, or a
  // negative PICO_ERROR_* on failure) and returns whether it succeeded.
  // timed_out says the result was PICO_ERROR_TIMEOUT -- the caller supplies
  // it so this header stays free of pico includes. A success clears the
  // consecutive run; a failure extends it and may latch the bus error.
  bool note(int result, int expected, bool timed_out) {
    if (result == expected) {
      consecutive_failures_ = 0;
      return true;
    }
    ++consecutive_failures_;
    ++failures_total_;
    last_failure_ = static_cast<int8_t>(result);
    if (timed_out || consecutive_failures_ >= kFailuresBeforeBusError) {
      bus_error_ = true;
    }
    return false;
  }

  // True if the bus error is latched, clearing it (the board layer's one
  // drain per poll, see canary_board_poll()).
  bool take_bus_error() {
    const bool error = bus_error_;
    bus_error_ = false;
    return error;
  }

  // Drops the latch and the consecutive run without touching the lifetime
  // counters. A driver calls this after a probe phase whose failures are
  // expected (the IMU's two-address probe NACKs one address by design), so
  // they never look like a bus fault to the board layer.
  void reset_failure_state() {
    bus_error_ = false;
    consecutive_failures_ = 0;
  }

  // Lifetime diagnostics, read by the bus trace: failed transfers, the last
  // failure's SDK result (-1 NACK/abort, -2 timeout), the failures in a row
  // right now. failures_total_ and last_failure_ are lifetime counters:
  // reset_failure_state() keeps them.
  uint16_t failures() const {
    return failures_total_;
  }
  int last_failure() const {
    return last_failure_;
  }
  uint32_t consecutive() const {
    return consecutive_failures_;
  }

private:
  // Member order is deliberate: the small members pack into the uint32_t's
  // tail padding, so the tracker is 8 bytes. A bool-first order pads it to
  // 12 and costs the IMU driver's object 4 bytes of SRAM it did not spend
  // before (SRAM is nearly full -- see scripts/report-memory.py).
  uint32_t consecutive_failures_ = 0;
  uint16_t failures_total_ = 0;
  int8_t last_failure_ = 0;
  bool bus_error_ = false;
};
