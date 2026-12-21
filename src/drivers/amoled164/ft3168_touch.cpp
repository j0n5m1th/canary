#include "ft3168_touch.h"

#include "pico/stdlib.h"

#include "debug_log.h"

namespace {

constexpr uint8_t kFt3168I2cAddr = 0x38;

constexpr uint8_t REG_FINGER_NUM = 0x02;
constexpr uint8_t REG_X1_H = 0x03;
constexpr uint8_t REG_Y1_H = 0x05;
constexpr uint8_t REG_POWER_MODE = 0xA5;
constexpr uint8_t REG_DEVICE_ID = 0xA0;

constexpr uint8_t kExpectedDeviceId = 0x03;

constexpr uint8_t kPowerModeActive = 0x01;

// A failed transfer while a finger is down is held through, as that finger staying put, for at most
// this many reads (30 ms at the 10 ms read period): the controller NACKs now and then in normal
// operation (about one read in 1,300), and reading that as "lifted" would cancel a hold (the long
// press, a row held to confirm) about one time in ten. A real lift is seen on the next good read.
constexpr uint32_t kMaxHeldDroppedReads = 3;

}  // namespace

FT3168Touch::FT3168Touch(i2c_inst_t *i2c) : i2c_(i2c) {}

// ============================================================================
// I2C register access. Each returns false if the transfer failed or timed
// out. Timeout and failure policy: drivers/common/i2c_bus.h.
// ============================================================================

bool FT3168Touch::read_registers(uint8_t reg, uint8_t *data, size_t length) {
  int result = i2c_write_timeout_us(i2c_, kFt3168I2cAddr, &reg, 1, true, kI2cTimeoutUs);
  if (result == 1) {
    result = i2c_read_timeout_us(i2c_, kFt3168I2cAddr, data, length, false, kI2cTimeoutUs);
  }
  return tracker_.note(result, static_cast<int>(length), result == PICO_ERROR_TIMEOUT);
}

bool FT3168Touch::read_register(uint8_t reg, uint8_t *value) {
  return read_registers(reg, value, 1);
}

bool FT3168Touch::write_register(uint8_t reg, uint8_t value) {
  const uint8_t payload[2] = {reg, value};

  const int result =
      i2c_write_timeout_us(i2c_, kFt3168I2cAddr, payload, sizeof(payload), false, kI2cTimeoutUs);
  return tracker_.note(result, static_cast<int>(sizeof(payload)), result == PICO_ERROR_TIMEOUT);
}

// ============================================================================
// Wake the controller and check its device ID. Every access below goes
// straight out on the i2c_inst_t the constructor was given, so the board
// layer must have configured that bus already -- nothing here sets up the
// I2C peripheral itself.
// ============================================================================

bool FT3168Touch::init() {
  write_register(REG_POWER_MODE, kPowerModeActive);

  sleep_ms(20);

  // The first transfer after waking the controller NACKs -- seen on the
  // board on nearly every boot (then 0x03 on every read after it), which
  // made this report "touch FAILED" while touch worked fine. So retry
  // briefly; a single NACK doesn't count as a bus fault (see
  // kFailuresBeforeBusError).
  uint8_t id = 0x00;
  for (int attempt = 0; attempt < 5 && id != kExpectedDeviceId; ++attempt) {
    if (attempt > 0) {
      sleep_ms(10);
    }
    id = 0x00;
    read_register(REG_DEVICE_ID, &id);  // a failed read leaves 0x00
  }

  debug_log_linef("[ft3168] device id=0x%02x (expected 0x%02x)", id, kExpectedDeviceId);

  return id == kExpectedDeviceId;
}

// ============================================================================
// Raw point read.
// ============================================================================

void FT3168Touch::read_point(int32_t *x, int32_t *y, bool *pressed) {
  // A failed transfer reads as "not pressed" -- see kI2cTimeoutUs -- except for a few reads while a
  // finger is down: see kMaxHeldDroppedReads.
  *pressed = false;

  uint8_t fingers = 0;
  bool ok = read_register(REG_FINGER_NUM, &fingers);
  if (ok && fingers == 0) {
    held_dropped_reads_ = 0;
    last_pressed_ = false;
    return;
  }

  int32_t px = 0;
  int32_t py = 0;
  if (ok) {
    uint8_t xy[2];
    ok = read_registers(REG_X1_H, xy, sizeof(xy));
    if (ok) {
      px = ((static_cast<int32_t>(xy[0]) & 0x0F) << 8) | xy[1];
      ok = read_registers(REG_Y1_H, xy, sizeof(xy));
      if (ok) {
        py = ((static_cast<int32_t>(xy[0]) & 0x0F) << 8) | xy[1];
      }
    }
  }

  if (!ok) {
    if (last_pressed_ && held_dropped_reads_ < kMaxHeldDroppedReads) {
      ++held_dropped_reads_;
      *x = last_x_;
      *y = last_y_;
      *pressed = true;
    } else {
      last_pressed_ = false;
    }
    return;
  }

  held_dropped_reads_ = 0;
  last_pressed_ = true;
  last_x_ = px;
  last_y_ = py;
  *x = px;
  *y = py;
  *pressed = true;
  ++pressed_samples_;
}

// ============================================================================
// Gesture state machine.
// ============================================================================

void FT3168Touch::update_gesture_state(int32_t x, int32_t y, bool pressed) {
  // The tracker (touch_gesture.h, host-tested) owns the press/move/release
  // state and the timing; this only supplies the clock.
  gesture_tracker_.update(x, y, pressed, lv_tick_get());
}

// ============================================================================
// LVGL indev read callback.
// ============================================================================

void FT3168Touch::indev_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
  auto *touch = static_cast<FT3168Touch *>(lv_indev_get_user_data(indev));

  if (touch == nullptr) {
    data->state = LV_INDEV_STATE_RELEASED;
    return;
  }

  int32_t x = 0;
  int32_t y = 0;
  bool pressed = false;

  touch->read_point(&x, &y, &pressed);

  // Gesture classification needs coordinates in the same LOGICAL
  // (rotated) space the user actually sees on screen, so "swipe right"
  // means right on the visible image, not on the panel's fixed
  // physical GRAM. LVGL's own indev core applies exactly this
  // transform to data->point right after this callback returns (see
  // lv_indev.c's indev_pointer_proc(), which calls
  // lv_display_rotate_point()) -- this mirrors that on a separate copy
  // rather than double-rotating data->point itself, which must stay in
  // raw physical coordinates for LVGL to rotate correctly.
  lv_point_t logical_point = {x, y};
  lv_display_rotate_point(lv_display_get_default(), &logical_point);
  touch->update_gesture_state(logical_point.x, logical_point.y, pressed);

  if (pressed) {
    data->point.x = x;
    data->point.y = y;
  }

  data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

// ============================================================================
// Register LVGL input device.
// ============================================================================

lv_indev_t *FT3168Touch::register_indev() {
  lv_indev_t *indev = lv_indev_create();

  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, indev_read_cb);
  lv_indev_set_user_data(indev, this);
  // Read often enough for a smooth hold feedback: see kTouchReadPeriodMs.
  lv_timer_set_period(lv_indev_get_read_timer(indev), kTouchReadPeriodMs);

  return indev;
}

TouchGesture FT3168Touch::take_gesture() {
  return gesture_tracker_.take();
}
