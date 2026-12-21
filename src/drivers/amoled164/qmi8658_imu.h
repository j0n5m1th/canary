#pragma once

#include <cstdint>

#include "hardware/i2c.h"

#include "drivers/common/i2c_bus.h"
#include "drivers/common/imu_orientation.h"

/*
 * QMI8658 6-axis IMU (Waveshare RP2350-Touch-AMOLED-1.64)
 *
 * Interface:
 *     I2C1 (shared with the FT3168 touch controller -- see
 *     board_amoled164.cpp for the bus init both share). Address is one of
 *     0x6B or 0x6A depending on the SA0 pin strap; the vendor reference
 *     probes both at init time rather than assuming one, and this driver
 *     does the same (see init()).
 *
 * Scope:
 *     Accelerometer only -- gyro/magnetometer aren't needed for "which way
 *     is up" and are left disabled. Register values are read raw (no g/
 *     m/s^2 conversion) since imu_orientation.h's classification only cares
 *     about relative magnitude and sign.
 */

class QMI8658Imu {
public:
  explicit QMI8658Imu(i2c_inst_t *i2c = i2c1);

  // ========================================================================
  // Initialize the QMI8658. I2C is expected to already be initialized
  // (see board_amoled164.cpp) -- this probes both possible I2C addresses,
  // verifies the WHO_AM_I register, and enables the accelerometer.
  // Returns false (logged, non-fatal) if neither address responds, e.g.
  // a wiring problem.
  // ========================================================================

  bool init();

  // ========================================================================
  // Reads the raw accelerometer sample (chip axes, raw counts). False if
  // init() never succeeded or the transfer failed. The board layer uses
  // it for both orientation and motion detection (imu_motion.h) from the
  // one I2C read.
  // ========================================================================

  bool read_accel(int32_t *ax, int32_t *ay, int32_t *az);

  // ========================================================================
  // True if any I2C transfer failed or timed out since the last call
  // (clearing it). The board layer uses this to recover the bus -- see
  // canary_board_poll(). Backed by the shared I2cFailureTracker; the
  // timeout and failure policy lives in drivers/common/i2c_bus.h.
  // ========================================================================

  bool take_bus_error() {
    return tracker_.take_bus_error();
  }

  // Lifetime counters for the bus diagnostics (src/boards/amoled164/board_touch_trace.h): failed
  // transfers, how many timed out, the last failure's SDK result, and the
  // failures in a row right now (all in the shared tracker).
  uint16_t failures() const {
    return tracker_.failures();
  }
  int last_failure() const {
    return tracker_.last_failure();
  }
  uint32_t consecutive() const {
    return tracker_.consecutive();
  }

private:
  // ========================================================================
  // I2C register access. Each transfer's SDK result goes to tracker_;
  // timeout and failure policy: drivers/common/i2c_bus.h.
  // ========================================================================

  bool read_register(uint8_t reg, uint8_t *value);

  bool read_registers(uint8_t reg, uint8_t *data, size_t length);

  bool write_register(uint8_t reg, uint8_t value);

  i2c_inst_t *i2c_;

  // The address the probe found the chip at (see init()).
  uint8_t i2c_addr_;

  bool initialized_;

  // I2C failure state (bus latch + lifetime counters), shared with the
  // touch driver through drivers/common/i2c_bus.h.
  I2cFailureTracker tracker_;
};
