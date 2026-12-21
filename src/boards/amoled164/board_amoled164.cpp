// Board implementation for the Waveshare RP2350-Touch-AMOLED-1.64 -- see
// src/board/board.h. Display, touch, and IMU-driven auto-rotation.

#include "uptime_ms.h"
#include "board/board.h"
#include "board/board_info.h"

#include "boot_trace.h"

// This file's number in a release image's boot-trace codes (see boot_trace.h).
#define BOOT_TRACE_FILE_ID 1
#include "board/board_display_power.h"
#include "board_touch_trace.h"
#include "board_amoled164_mappings.h"

#include <cstdio>

#include "hardware/gpio.h"
#include "hardware/i2c.h"
#include "pico/stdlib.h"

#include "debug_log.h"
#include "drivers/amoled164/ft3168_touch.h"
#include "drivers/amoled164/qmi8658_imu.h"
#include "drivers/amoled164/waveshare_rp2350_amoled_164.h"
#include "drivers/common/imu_orientation.h"
#include "drivers/common/touch_gesture.h"
#include "widgets/lv_click_guard.h"
#include "poll_rate_limiter.h"

// The descriptor other code reads must agree with how this image is built.
#ifdef CANARY_HAS_SD
static_assert(canary_board_info().has_sd == (CANARY_HAS_SD != 0), "BoardInfo.has_sd");
#else
static_assert(!canary_board_info().has_sd, "BoardInfo.has_sd");
#endif
static_assert(canary_board_info().flash_bytes == PICO_FLASH_SIZE_BYTES, "BoardInfo.flash_bytes");

namespace {

// I2C1, shared by the FT3168 touch controller and the QMI8658 IMU -- same
// bus/pins the vendor reference's DEV_Config.c uses.
constexpr uint kI2cSdaPin = 6;
constexpr uint kI2cSclPin = 7;
constexpr uint kI2cBaudHz = 100'000;

WaveshareRP2350AMOLED164 s_display;

// The panel as BoardDisplayPower sees it: a callback, so board_display_power.cpp
// stays free of the display driver (and host-testable). The work is in the
// flash-resident amoled164_apply_output().
bool apply_output(void *, uint8_t percent, bool panel_on) {
  return amoled164_apply_output(s_display, percent, panel_on);
}

void log_display_power(const char *line) {
  debug_log_trace_linef("%s", line);
}

BoardDisplayPower s_power(apply_output, nullptr, log_display_power);

// Tells tappable widgets (the selectable card, a command button) that the touch in progress only
// woke a dark screen, so LVGL's click for it is refused (widgets/lv_click_guard.h). Cheap and
// rare: a click, not a per-iteration call.
bool dark_touch_source() {
  return s_power.touch_began_dark();
}
FT3168Touch s_touch;
QMI8658Imu s_imu;

// Set from init()'s own return values -- surfaced on the diagnostics page
// (canary_board_diagnostics_touch_status() below) so "touch/rotation not
// working" is visible there instead of only in a UART/UDP log someone has
// to already be watching at boot.
bool s_touch_ok = false;
bool s_imu_ok = false;

// Sampled at the same throttled cadence most non-animated widgets use (see
// poll_rate_limiter.h) -- orientation changes slowly by nature, so there's
// nothing to gain from checking every main-loop iteration.
PollRateLimiter s_imu_poll_limiter(kDefaultPollRateLimitMs);

// Debounces the IMU's orientation before it is applied (see imu_orientation.h). A
// /Canary/RenderOrientation override other than kDynamic pins the rotation: the settler commits
// nothing (the accelerometer is still read, for motion/wake).
ImuOrientationSettler s_orientation_settler;

// Screen on / dim / off (see display_power/display_power_policy.h for WHEN,
// board/board_display_power.h for how). Re-evaluated every kPowerPollMs -- the
// ramp advances one step per tick -- and a command is sent only when something
// changed. The logic lives in flash-resident board_display_power.cpp; this file
// is linked to run from SRAM (ld/default_text_excludes.incl) and is kept small.
constexpr uint32_t kPowerPollMs = 50;
PollRateLimiter s_power_poll_limiter(kPowerPollMs);

// The one LVGL render buffer: the driver copies every strip out of it into its own two strip
// buffers (src/drivers/amoled164/), so LVGL never needs a second one. alignas(4) as LVGL expects.
alignas(4) uint8_t s_lcd_buffer[WaveshareRP2350AMOLED164::BUFFER_SIZE];

// A bus-scan diagnostic during this board's bring-up found every 7-bit
// I2C address "ACKing" a zero-byte write -- not 120 real devices, but the
// classic symptom of a slave left holding SDA low from an incomplete
// transaction at power-on (every subsequent transaction misreads as an
// ACK regardless of address). The FT3168 read back device id 0x00
// (a NACK-consistent default) until that same scan's incidental clock
// pulses happened to free the bus, after which it read back correctly.
// This is the deliberate fix instead of relying on that coincidence: the
// standard I2C bus-recovery procedure -- manually clock SCL (with SDA
// held as an input) until the stuck slave releases SDA, then generate a
// STOP condition -- run once, before the RP2350's I2C peripheral takes
// over the pins. A no-op (loop body never runs) when the bus is already
// idle, so this is safe to always run rather than only when a problem is
// detected.
void recover_i2c_bus() {
  gpio_init(kI2cSdaPin);
  gpio_init(kI2cSclPin);
  gpio_pull_up(kI2cSdaPin);
  gpio_pull_up(kI2cSclPin);
  gpio_set_dir(kI2cSdaPin, GPIO_IN);
  gpio_set_dir(kI2cSclPin, GPIO_OUT);

  int clocks_needed = 0;
  for (; clocks_needed < 9 && !gpio_get(kI2cSdaPin); ++clocks_needed) {
    gpio_put(kI2cSclPin, 0);
    sleep_us(5);
    gpio_put(kI2cSclPin, 1);
    sleep_us(5);
  }

  if (clocks_needed > 0) {
    debug_log_linef("[board] I2C bus recovery: freed a stuck slave after %d clock(s)",
                    clocks_needed);
  }

  // Manufacture a STOP condition (SDA rising while SCL is high) so any
  // slave watching the bus agrees it's idle afterward.
  gpio_set_dir(kI2cSdaPin, GPIO_OUT);
  gpio_put(kI2cSdaPin, 0);
  sleep_us(5);
  gpio_put(kI2cSclPin, 1);
  sleep_us(5);
  gpio_put(kI2cSdaPin, 1);
  sleep_us(5);
}

// Frees the bus (see recover_i2c_bus()) and (re)configures the RP2350's I2C
// peripheral on it. At boot, and again from canary_board_poll() whenever
// the touch or IMU driver reports a failed or timed-out transfer.
void init_i2c_bus() {
  recover_i2c_bus();
  i2c_init(i2c1, kI2cBaudHz);
  gpio_set_function(kI2cSdaPin, GPIO_FUNC_I2C);
  gpio_set_function(kI2cSclPin, GPIO_FUNC_I2C);
  gpio_pull_up(kI2cSdaPin);
  gpio_pull_up(kI2cSclPin);
}

// Runtime bus recovery is rate-limited: a device that stays wedged would
// otherwise be re-recovered on every poll.
constexpr uint32_t kI2cRecoveryIntervalMs = 1000;
uint32_t s_last_i2c_recovery_ms = 0;
uint32_t s_i2c_recovery_count = 0;

}  // namespace

void canary_board_init() {
  debug_log_linef("[board] canary_board_init() start");

  boot_trace_mark("board: display.init()");
  s_display.init();

  init_i2c_bus();
  boot_trace_mark("board: i2c init done");

  s_touch_ok = s_touch.init();
  // Outcome, not just "reached here": whether the touch controller answered
  // is otherwise only visible on the diagnostics page, which is no help when
  // the question is being asked remotely.
  if (s_touch_ok) {
    boot_trace_mark("board: FT3168 touch OK");
  } else {
    boot_trace_mark("board: FT3168 touch FAILED");
  }
  if (!s_touch_ok) {
    debug_log_linef("[board] FT3168 touch init: unexpected device id (continuing without touch)");
  }

  s_imu_ok = s_imu.init();
  if (s_imu_ok) {
    boot_trace_mark("board: QMI8658 IMU OK");
  } else {
    boot_trace_mark("board: QMI8658 IMU FAILED");
  }
  if (!s_imu_ok) {
    debug_log_linef("[board] QMI8658 IMU init: no response (continuing without auto-rotation)");
  }

  debug_log_linef("[board] canary_board_init() done");
}

lv_display_t *canary_board_init_lvgl() {
  debug_log_linef("[board] canary_board_init_lvgl() start");

  boot_trace_mark("board: init_lvgl()");
  lv_display_t *display = s_display.init_lvgl(s_lcd_buffer, sizeof(s_lcd_buffer));

  // Landscape default at boot -- matches the existing page grid's
  // wide-panel assumption (see pages/page_manager.h). canary_board_poll()
  // takes over from here once the IMU has a confident, debounced reading
  // (see ImuOrientationSettler); a brief fixed default before that
  // settles is imperceptible. Software rotation only, no hardware assist --
  // see the driver header's class comment.
  boot_trace_mark("board: set_rotation()");
  s_display.set_rotation(WaveshareRP2350AMOLED164::Rotation::Landscape);

  // Full brightness once LVGL has a display to drive -- the CO5300 comes
  // up at 0 (see WaveshareRP2350AMOLED164::init_co5300()) so nothing is
  // shown before there's an actual frame ready.
  boot_trace_mark("board: set_brightness()");
  s_display.set_brightness(100);
  s_power.begin(uptime_ms());

  boot_trace_mark("board: register_indev()");
  s_touch.register_indev();
  lv_click_guard_set_dark_touch_source(dark_touch_source);

  debug_log_linef("[board] canary_board_init_lvgl() done (display=%p)", (void *)display);

  return display;
}

BoardGesture canary_board_poll() {
  const uint32_t now_ms = uptime_ms();

  if (s_imu_poll_limiter.ready(now_ms)) {
    // One I2C read feeds both orientation and motion (which wakes the screen).
    ImuOrientation orientation = ImuOrientation::kUnknown;
    int32_t ax = 0;
    int32_t ay = 0;
    int32_t az = 0;
    if (s_imu.read_accel(&ax, &ay, &az)) {
      // X and Y swapped on purpose (confirmed on hardware): the chip's X axis tracks the panel's
      // PORTRAIT (short) axis and its Y axis the LANDSCAPE (long) one. See imu_orientation.h's
      // comment for why the vendor reference could not confirm this mapping ahead of time.
      orientation = classify_imu_orientation(ay, ax, az);
      s_power.note_accel(ax, ay, az, now_ms);
    } else {
      s_power.note_accel_failed();
    }
    const ImuOrientation settled = s_orientation_settler.feed(orientation, now_ms);
    if (settled != ImuOrientation::kUnknown) {
      const WaveshareRP2350AMOLED164::Rotation rotation = amoled164_display_rotation(settled);
      if (rotation != s_display.rotation()) {
        debug_log_linef("[board] IMU orientation settled: rotation -> %s",
                        amoled164_rotation_name(rotation));
        s_display.set_rotation(rotation);
      }
    }
  }

  // Both flags are taken every poll so a stale one never lingers into a
  // later, unrelated recovery.
  const bool touch_error = s_touch.take_bus_error();
  const bool imu_error = s_imu.take_bus_error();
  if ((touch_error || imu_error) && now_ms - s_last_i2c_recovery_ms >= kI2cRecoveryIntervalMs) {
    s_last_i2c_recovery_ms = now_ms;
    ++s_i2c_recovery_count;
    board_i2c_trace_recovery(s_touch, s_imu, touch_error, imu_error, s_i2c_recovery_count,
                             kI2cSdaPin, kI2cSclPin, s_power, now_ms);
    init_i2c_bus();
  }

  BoardGesture gesture = amoled164_board_gesture(s_touch.take_gesture());
  // The long press is reported by take_gesture() itself, exactly once, the
  // moment a press arms at the hold mark (its release reports nothing more).
  // Do NOT re-add a long_press_armed() gate here: that flag stays true for the
  // whole hold, so it would re-report the gesture on every main-loop pass,
  // stalling the loop in debug_log_linef().
  // One trace line per finger-lift (cold, flash-resident: see board_touch_trace.h).
  bool woke_screen = false;

  // A finger on the glass wakes the screen, as does a completed gesture.
  s_power.note_touch(s_touch.is_pressed(), now_ms);
  if (gesture != BoardGesture::kNone) {
    s_power.note_activity(now_ms);
    // A touch that began on a dark screen woke it; it must not also act on a
    // page nobody could see, so its gesture is dropped.
    if (s_power.take_dark_touch()) {
      gesture = BoardGesture::kNone;
      woke_screen = true;
    }
  }
  if (s_touch.release_ready()) {
    board_touch_trace(s_touch, woke_screen);
  }
  if (s_power_poll_limiter.ready(now_ms)) {
    s_power.tick(now_ms);
    board_i2c_trace_tick(s_touch, s_imu, s_i2c_recovery_count, s_power, now_ms);
  }

  return gesture;
}

BoardHold canary_board_hold() {
  BoardHold hold;
  if (s_touch.hold_in_progress()) {
    hold.active = true;
    hold.held_ms = s_touch.held_ms(uptime_ms());
    hold.x = s_touch.hold_x();
    hold.y = s_touch.hold_y();
  }
  return hold;
}

void canary_board_note_activity() {
  s_power.note_activity(uptime_ms());
}

void canary_board_set_display_held_on(bool held_on) {
  s_power.set_held_on(held_on);
}

void canary_board_set_robot_state(const robot_contact::RobotState &state) {
  s_power.set_robot_state(state);
}

void canary_board_set_render_orientation(RenderOrientation orientation) {
  WaveshareRP2350AMOLED164::Rotation rotation = s_display.rotation();
  const bool pinned = amoled164_override_rotation(orientation, rotation);
  s_orientation_settler.set_pinned(pinned);  // back to the IMU restarts its debounce
  if (!pinned) {
    return;
  }
  if (rotation != s_display.rotation()) {
    debug_log_linef("[board] render orientation override: rotation -> %s",
                    amoled164_rotation_name(rotation));
    s_display.set_rotation(rotation);
  }
}

bool canary_board_diagnostics_orientation(char *out, size_t out_size) {
  if (!s_imu_ok) {
    snprintf(out, out_size, "IMU init failed (%s)", amoled164_rotation_name(s_display.rotation()));
    return true;
  }
  snprintf(out, out_size, "%s", amoled164_rotation_name(s_display.rotation()));
  return true;
}

bool canary_board_diagnostics_touch_status(char *out, size_t out_size) {
  snprintf(out, out_size, "%s", s_touch_ok ? "ok" : "init failed");
  return true;
}

static_assert(kBoardBlitMaxPixels == WaveshareRP2350AMOLED164::BLIT_MAX_PIXELS,
              "board.h's blit limit is the driver's");
static_assert(canary_board_info().supports_blit, "this board implements canary_board_blit()");

bool canary_board_blit(const lv_area_t &area, const uint16_t *pixels, int32_t stride_px) {
  return s_display.blit(area, pixels, stride_px);
}
