// Skeleton of a board's implementation of src/board/board.h: copy it to src/boards/<id>/board_<id>.cpp
// and fill in each stub (docs/internals/adding-a-board.md). Hardware is reached only here and in
// the drivers it calls; nothing else in the firmware includes a driver header.

#include "board/board.h"
#include "board/board_info.h"

#include "pico/stdlib.h"

// BoardInfo must agree with board.cmake; these fail the build when it does not.
#ifdef CANARY_HAS_SD
static_assert(canary_board_info().has_sd == (CANARY_HAS_SD != 0), "BoardInfo.has_sd");
#else
static_assert(!canary_board_info().has_sd, "BoardInfo.has_sd");
#endif
static_assert(canary_board_info().flash_bytes == PICO_FLASH_SIZE_BYTES, "BoardInfo.flash_bytes");

// Never name a function board_init(): TinyUSB declares an extern "C" one, and a C++ function of
// the same name silently becomes it.
void canary_board_init() {
  // TODO: GPIO, the display transport and DMA, and the touch and IMU I2C bus if there are any.
  // Never use i2c_*_blocking(); use the *_timeout_us() calls. Not USB: main() starts TinyUSB.
}

lv_display_t *canary_board_init_lvgl() {
  // TODO: create the lv_display_t and register the driver's flush callback. The format is
  // LV_COLOR_FORMAT_RGB565 on every board; swap bytes in the driver if the panel wants it.
  // A touchscreen also registers an LV_INDEV_TYPE_POINTER input device.
  return nullptr;
}

// Runs every main-loop iteration, so keep it cheap and never block in it. If the board's file
// runs from SRAM (text_excludes.incl) this is why.
BoardGesture canary_board_poll() {
  // TODO: sample touch and the IMU; return the gesture recognized since the last call.
  return BoardGesture::kNone;
}

BoardHold canary_board_hold() {
  // TODO: the finger resting on the glass on its way to a long press; one flag read when idle.
  return BoardHold();
}

// The next four are no-ops on a board that does not manage its screen
// (BoardInfo.manages_panel_power is false).
void canary_board_note_activity() {}

void canary_board_set_display_held_on(bool) {}

void canary_board_set_robot_state(const robot_contact::RobotState &) {}

// A no-op on a board whose rotation is fixed (BoardInfo.rotation is kFixed).
void canary_board_set_render_orientation(RenderOrientation) {}

// A line for the diagnostics page, or false when there is nothing to show.
bool canary_board_diagnostics_orientation(char *, size_t) {
  return false;
}

bool canary_board_diagnostics_touch_status(char *, size_t) {
  return false;
}

// Writes RGB565 pixels past LVGL, called from core1 while core0 renders: take the driver's
// cross-core bus lock, or leave supports_blit false and return false. At most kBoardBlitMaxPixels
// per call; static_assert the driver's limit against it.
static_assert(!canary_board_info().supports_blit, "canary_board_blit() below is a stub");

bool canary_board_blit(const lv_area_t &, const uint16_t *, int32_t) {
  return false;
}

// tud_network_recv_cb() and the other TinyUSB callbacks are not a board's: they live in
// src/network/usb_netif.cpp.
