#pragma once

#include <cstdint>

#include "hardware/i2c.h"
#include "lvgl.h"

#include "drivers/common/i2c_bus.h"
#include "drivers/common/touch_gesture.h"

/*
 * FT3168 capacitive touch controller (Waveshare RP2350-Touch-AMOLED-1.64)
 *
 * Interface:
 *     I2C1 (shared with the QMI8658 IMU -- see board_amoled164.cpp for
 *     the bus init both share), address 0x38.
 *
 * Mode:
 *     Plain point/finger-count mode (FT3168_Point_Mode in the vendor
 *     reference), not the controller's own hardware gesture-ID register --
 *     see touch_gesture.h's comment for why swipe direction is derived
 *     from point samples in software instead.
 */

class FT3168Touch {
public:
  explicit FT3168Touch(i2c_inst_t *i2c = i2c1);

  // ========================================================================
  // Initialize the FT3168. I2C is expected to already be initialized
  // (see board_amoled164.cpp) -- this only wakes the controller and
  // verifies its device ID. Returns false (logged, non-fatal) if the ID
  // doesn't match, e.g. a wiring problem.
  // ========================================================================

  bool init();

  // ========================================================================
  // Registers an LV_INDEV_TYPE_POINTER input device backed by this
  // touch controller. Call after lv_init().
  // ========================================================================

  lv_indev_t *register_indev();

  // ========================================================================
  // Drains and returns the most recently completed tap/swipe gesture
  // (see touch_gesture.h), clearing it. Call once per main-loop
  // iteration -- independent of LVGL's own indev read cadence, which
  // drives indev_read_cb() separately.
  // ========================================================================

  TouchGesture take_gesture();

  // ========================================================================
  // True while a finger is on the glass (as of the last sample). Lets the
  // screen wake on touch-down rather than waiting for the release that
  // completes a gesture.
  // ========================================================================

  bool is_pressed() const {
    return gesture_tracker_.pressed();
  }

  // True once a press has been held long enough to arm a long press (the
  // finger is still down). take_gesture() reports the long press at that
  // moment, before the finger lifts.
  bool long_press_armed() const {
    return gesture_tracker_.long_press_armed();
  }

  // ========================================================================
  // A finger resting still on its way to a long press (see
  // TouchGestureTracker::hold_in_progress()): where it came down and for how
  // long, for the feedback ring.
  // ========================================================================

  bool hold_in_progress() const {
    return gesture_tracker_.hold_in_progress();
  }
  uint32_t held_ms(uint32_t now_ms) const {
    return gesture_tracker_.held_ms(now_ms);
  }
  int32_t hold_x() const {
    return gesture_tracker_.press_x();
  }
  int32_t hold_y() const {
    return gesture_tracker_.press_y();
  }

  // ========================================================================
  // The details of the last finger-lift, once, for the touch tuning trace
  // (touch_trace.h).
  // ========================================================================

  bool release_ready() const {
    return gesture_tracker_.release_ready();
  }
  bool take_release(TouchRelease *out) {
    return gesture_tracker_.take_release(out);
  }

  // ========================================================================
  // True if any I2C transfer failed or timed out since the last call
  // (clearing it). The board layer uses this to recover the bus -- see
  // canary_board_poll(). Backed by the shared I2cFailureTracker; the
  // timeout and failure policy lives in drivers/common/i2c_bus.h.
  // ========================================================================

  bool take_bus_error() {
    return tracker_.take_bus_error();
  }

  // ========================================================================
  // Lifetime counters for the bus diagnostics (src/boards/amoled164/board_touch_trace.h): failed
  // transfers, how many of those timed out, the last failed transfer's SDK
  // result (-1 NACK/abort, -2 timeout), the failures in a row right now, and
  // how many samples saw a finger. (The first three live in the shared
  // tracker; pressed_samples_ is touch-specific.)
  // ========================================================================

  uint16_t failures() const {
    return tracker_.failures();
  }
  int last_failure() const {
    return tracker_.last_failure();
  }
  uint32_t consecutive() const {
    return tracker_.consecutive();
  }
  uint32_t pressed_samples() const {
    return pressed_samples_;
  }

private:
  // ========================================================================
  // I2C register access. Each transfer's SDK result goes to tracker_;
  // timeout and failure policy: drivers/common/i2c_bus.h.
  // ========================================================================

  bool read_register(uint8_t reg, uint8_t *value);

  bool read_registers(uint8_t reg, uint8_t *data, size_t length);

  bool write_register(uint8_t reg, uint8_t value);

  void read_point(int32_t *x, int32_t *y, bool *pressed);

  // ========================================================================
  // Gesture state machine, fed one sample at a time from indev_read_cb().
  // ========================================================================

  void update_gesture_state(int32_t x, int32_t y, bool pressed);

  static void indev_read_cb(lv_indev_t *indev, lv_indev_data_t *data);

  // ========================================================================
  // Hardware.
  // ========================================================================

  i2c_inst_t *i2c_;

  // I2C failure state (bus latch + lifetime counters), shared with the IMU
  // driver through drivers/common/i2c_bus.h.
  I2cFailureTracker tracker_;

  uint32_t pressed_samples_ = 0;

  // The last good finger sample, and how many failed reads in a row it has stood in for (see
  // kMaxHeldDroppedReads in the .cpp).
  bool last_pressed_ = false;
  int32_t last_x_ = 0;
  int32_t last_y_ = 0;
  uint32_t held_dropped_reads_ = 0;

  TouchGestureTracker gesture_tracker_;
};
