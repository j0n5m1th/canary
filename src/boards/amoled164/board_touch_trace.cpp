#include "board_touch_trace.h"

#include "board/board_display_power.h"
#include "hardware/gpio.h"

#include "debug_log.h"
#include "release_build.h"
#include "drivers/amoled164/ft3168_touch.h"
#include "drivers/amoled164/qmi8658_imu.h"
#include "drivers/common/touch_trace.h"

void board_touch_trace(FT3168Touch &touch, bool woke_screen) {
  TouchRelease release;
  if (!touch.take_release(&release)) {
    return;
  }
  if (CANARY_RELEASE) {
    return;  // the release is consumed above; its trace line is never built (release_build.h)
  }
  char line[200];
  format_touch_release(line, sizeof(line), release, woke_screen);
  debug_log_trace_linef("%s", line);
}

namespace {

constexpr uint32_t kI2cTraceIntervalMs = 30 * 1000;

uint32_t s_next_trace_ms = 0;
bool s_trace_started = false;

}  // namespace

void board_i2c_trace_recovery(const FT3168Touch &touch, const QMI8658Imu &imu, bool touch_error,
                              bool imu_error, uint32_t recovery_count, uint32_t sda_pin,
                              uint32_t scl_pin, const BoardDisplayPower &power, uint32_t now_ms) {
  debug_log_trace_linef(
      "[board] I2C bus stuck (%s); recovering it (#%lu) t=%lus SDA=%d SCL=%d | touch fail=%lu "
      "last=%d run=%lu |"
      " imu fail=%lu last=%d run=%lu | screen %s %u%% (%s)",
      touch_error && imu_error ? "touch, imu"
      : touch_error            ? "touch"
                               : "imu",
      static_cast<unsigned long>(recovery_count), static_cast<unsigned long>(now_ms / 1000),
      gpio_get(sda_pin) ? 1 : 0, gpio_get(scl_pin) ? 1 : 0,
      static_cast<unsigned long>(touch.failures()), touch.last_failure(),
      static_cast<unsigned long>(touch.consecutive()), static_cast<unsigned long>(imu.failures()),
      imu.last_failure(), static_cast<unsigned long>(imu.consecutive()),
      display_power::level_name(power.level()), static_cast<unsigned>(power.applied_percent()),
      display_power::rule_for(power.situation()).name);
}

void board_i2c_trace_tick(const FT3168Touch &touch, const QMI8658Imu &imu, uint32_t recovery_count,
                          const BoardDisplayPower &power, uint32_t now_ms) {
  if (!s_trace_started) {
    s_trace_started = true;
    s_next_trace_ms = now_ms + kI2cTraceIntervalMs;
    return;
  }
  if (static_cast<int32_t>(now_ms - s_next_trace_ms) < 0) {
    return;
  }
  s_next_trace_ms = now_ms + kI2cTraceIntervalMs;
  debug_log_trace_linef(
      "[i2c] t=%lus touch fail=%lu pressed=%lu | imu fail=%lu | recoveries=%lu | screen %s %u%% "
      "(%s)",
      static_cast<unsigned long>(now_ms / 1000), static_cast<unsigned long>(touch.failures()),
      static_cast<unsigned long>(touch.pressed_samples()),
      static_cast<unsigned long>(imu.failures()), static_cast<unsigned long>(recovery_count),
      display_power::level_name(power.level()), static_cast<unsigned>(power.applied_percent()),
      display_power::rule_for(power.situation()).name);
}
