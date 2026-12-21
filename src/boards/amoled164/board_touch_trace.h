#pragma once

#include <cstdint>

class FT3168Touch;
class QMI8658Imu;
class BoardDisplayPower;

// Prints one line on the UDP trace channel for a finger-lift (taking its record from the touch
// driver), for tuning the touch gestures by feel (format in drivers/common/touch_trace.h, procedure
// in docs/internals/gesture-tuning.md "Tuning the touch gestures"). Lives in its own flash-resident translation unit: it runs once per touch, so it must not take SRAM from
// the hot board object that calls it.
void board_touch_trace(FT3168Touch &touch, bool woke_screen);

// The I2C bus diagnostics, same reasons for living here (cold, trace channel only).
//
// board_i2c_trace_recovery(): one line each time the board layer re-runs bus recovery, BEFORE it
// does, so the pin levels are what the failure left: which device(s) flagged it, each device's
// lifetime failures / last SDK result (-1 NACK or abort, -3 timeout) / failures in a
// row, the SDA and SCL levels (SDA low with SCL high is a slave holding the bus), and what the
// screen was doing.
//
// board_i2c_trace_tick(): called from the 50 ms power tick; every kI2cTraceIntervalMs prints a
// summary of the same counters plus the touch samples that saw a finger, so isolated NACKs (which
// never reach a recovery) and a ghost touch are both visible over a long idle soak.
void board_i2c_trace_recovery(const FT3168Touch &touch, const QMI8658Imu &imu, bool touch_error,
                              bool imu_error, uint32_t recovery_count, uint32_t sda_pin,
                              uint32_t scl_pin, const BoardDisplayPower &power, uint32_t now_ms);
void board_i2c_trace_tick(const FT3168Touch &touch, const QMI8658Imu &imu, uint32_t recovery_count,
                          const BoardDisplayPower &power, uint32_t now_ms);
