#include "qmi8658_imu.h"

#include "pico/stdlib.h"

#include "debug_log.h"

namespace {

// The QMI8658's I2C address depends on the SA0 pin strap; this board's
// exact strapping isn't documented anywhere in the vendor reference (its
// own QMI8658_init() probes both for the same reason -- see QMI8658.c),
// so this driver does the same rather than assuming one.
constexpr uint8_t kQmi8658AddrLow = 0x6A;
constexpr uint8_t kQmi8658AddrHigh = 0x6B;

constexpr uint8_t REG_WHO_AM_I = 0x00;
constexpr uint8_t REG_CTRL1 = 0x02;
constexpr uint8_t REG_CTRL2 = 0x03;
constexpr uint8_t REG_CTRL5 = 0x06;
constexpr uint8_t REG_CTRL7 = 0x08;
constexpr uint8_t REG_AX_L = 0x35;

constexpr uint8_t kExpectedWhoAmI = 0x05;

// CTRL1: matches the vendor reference's own QMI8658_init() write -- not
// individually decoded here since nothing in this driver depends on its
// bit-level meaning beyond "the same value the vendor's working init uses".
constexpr uint8_t kCtrl1Value = 0x60;

// CTRL2: accelerometer +/-8g range, 1000Hz output rate -- same defaults
// QMI8658_init() applies. Only relative magnitude/sign matter to
// imu_orientation.h's classification, so the exact range/rate isn't
// load-bearing; these just match a known-working configuration.
constexpr uint8_t kCtrl2Value = 0x23;

// CTRL5: low/high-pass filters disabled (matches the vendor reference,
// which computes filter bits but then unconditionally overwrites them with
// 0 immediately before writing -- see QMI8658_config_acc()).
constexpr uint8_t kCtrl5Value = 0x00;

// CTRL7: accelerometer enabled, gyroscope/magnetometer left off -- only
// "which way is up" is needed, not angular rate.
constexpr uint8_t kCtrl7AccelOnly = 0x01;

}  // namespace

QMI8658Imu::QMI8658Imu(i2c_inst_t *i2c)
    : i2c_(i2c), i2c_addr_(kQmi8658AddrLow), initialized_(false) {}

// ============================================================================
// I2C register access. Each returns false if the transfer failed or timed
// out. Timeout and failure policy: drivers/common/i2c_bus.h.
// ============================================================================

bool QMI8658Imu::read_registers(uint8_t reg, uint8_t *data, size_t length) {
  int result = i2c_write_timeout_us(i2c_, i2c_addr_, &reg, 1, true, kI2cTimeoutUs);
  if (result == 1) {
    result = i2c_read_timeout_us(i2c_, i2c_addr_, data, length, false, kI2cTimeoutUs);
  }
  return tracker_.note(result, static_cast<int>(length), result == PICO_ERROR_TIMEOUT);
}

bool QMI8658Imu::read_register(uint8_t reg, uint8_t *value) {
  return read_registers(reg, value, 1);
}

bool QMI8658Imu::write_register(uint8_t reg, uint8_t value) {
  const uint8_t payload[2] = {reg, value};

  const int result =
      i2c_write_timeout_us(i2c_, i2c_addr_, payload, sizeof(payload), false, kI2cTimeoutUs);
  return tracker_.note(result, static_cast<int>(sizeof(payload)), result == PICO_ERROR_TIMEOUT);
}

// ============================================================================
// Probe both candidate addresses for WHO_AM_I, then enable the
// accelerometer. Every access goes straight out on the i2c_inst_t the
// constructor was given, so the board layer must have configured that bus
// already -- nothing here sets up the I2C peripheral itself.
// ============================================================================

bool QMI8658Imu::init() {
  const uint8_t candidate_addrs[2] = {kQmi8658AddrLow, kQmi8658AddrHigh};

  uint8_t who_am_i = 0x00;

  for (uint8_t candidate : candidate_addrs) {
    i2c_addr_ = candidate;
    who_am_i = 0x00;
    read_register(REG_WHO_AM_I, &who_am_i);  // a failed read leaves 0x00

    if (who_am_i == kExpectedWhoAmI) {
      break;
    }
  }

  // The address probe expects a NACK at whichever address the chip isn't
  // strapped to -- not a bus fault. (The lifetime counters stay: they count
  // every failed transfer since boot for the trace.)
  tracker_.reset_failure_state();

  debug_log_linef("[qmi8658] who_am_i=0x%02x (expected 0x%02x) at addr=0x%02x", who_am_i,
                  kExpectedWhoAmI, i2c_addr_);

  if (who_am_i != kExpectedWhoAmI) {
    initialized_ = false;
    return false;
  }

  write_register(REG_CTRL1, kCtrl1Value);
  write_register(REG_CTRL2, kCtrl2Value);
  write_register(REG_CTRL5, kCtrl5Value);
  write_register(REG_CTRL7, kCtrl7AccelOnly);

  initialized_ = true;
  return true;
}

// ============================================================================
// Orientation read.
// ============================================================================

bool QMI8658Imu::read_accel(int32_t *ax, int32_t *ay, int32_t *az) {
  if (!initialized_) {
    return false;
  }

  uint8_t buf[6];
  if (!read_registers(REG_AX_L, buf, sizeof(buf))) {
    return false;  // see kI2cTimeoutUs
  }

  *ax = static_cast<int16_t>((static_cast<uint16_t>(buf[1]) << 8) | buf[0]);
  *ay = static_cast<int16_t>((static_cast<uint16_t>(buf[3]) << 8) | buf[2]);
  *az = static_cast<int16_t>((static_cast<uint16_t>(buf[5]) << 8) | buf[4]);
  return true;
}
