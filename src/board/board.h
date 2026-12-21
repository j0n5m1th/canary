#pragma once

// Hardware-abstraction seam between src/main.cpp's shared main loop and
// whichever physical board this firmware is built for. Exactly one
// board_*.cpp (selected by which board directory the CMake configure picked --
// see CMakeLists.txt) implements this interface; src/main.cpp never includes a
// driver header directly, so it stays identical across every supported
// board. See src/boards/lcd147/board_lcd147.cpp (Waveshare RP2350-LCD-1.47-A) and
// src/boards/amoled164/board_amoled164.cpp (Waveshare RP2350-Touch-AMOLED-1.64).

#include <cstddef>

#include "robot_contact/robot_state.h"
#include "drivers/common/board_gesture.h"
#include "drivers/common/render_orientation.h"
#include "lvgl.h"

// Named with a "canary_" prefix -- deliberately NOT "board_init" -- to
// avoid colliding with TinyUSB's own extern "C" board_init() (declared in
// bsp/board_api.h, which src/main.cpp also includes for tusb_init()/
// board_init_after_tusb()). A same-named plain C++ declaration in the
// same translation unit as an extern "C" one is silently merged into that
// C-linkage symbol by the language (see [dcl.link]): a function named
// "board_init()" here would make every call silently resolve to TinyUSB's
// own board_init() (a real, different function with its own board-support
// bring-up), never this file's implementation, with no compiler warning or
// link error to catch it.

// Brings up GPIO, the display transport (hardware SPI or QSPI-over-PIO,
// depending on the board), DMA, and -- on a board that has them -- the
// touch/IMU chips' I2C bus. Call once, before lv_init()/canary_board_init_lvgl().
void canary_board_init();

// Registers the display driver's flush callback with LVGL and, on a board
// with a touchscreen, an LV_INDEV_TYPE_POINTER input device. Call once,
// after lv_init(). Owns its own LVGL render buffers internally (sized to
// whatever the underlying driver needs), so callers never see buffer
// sizing details that differ per board.
lv_display_t *canary_board_init_lvgl();

// Call once per main-loop iteration. Pumps touch/IMU sampling (including
// any IMU-driven display rotation, handled internally) and returns
// whichever gesture, if any, was recognized since the last call.
BoardGesture canary_board_poll();

// The finger now resting on the glass on its way to a long press, if any (see BoardHold). Cheap: one
// flag read when nothing is touching the screen.
BoardHold canary_board_hold();

// Screen on / dim / off. WHEN the screen darkens is decided by the policy table in
// display_power/display_power_policy.h; these are its inputs from outside the
// board. All are no-ops on a board that doesn't manage its screen.

// Marks "someone may be looking or acting": wakes a dimmed or dark screen at
// once and restarts every schedule. The board notices touch and motion itself;
// call this for activity it can't see, such as the page changing.
void canary_board_note_activity();

// While true the screen is kept on whatever else is going on -- for a page that is
// meant to be watched, not touched (a live camera view). Call every main-loop
// iteration.
void canary_board_set_display_held_on(bool held_on);

// What the robot is doing (enabled? attached to the FMS?), from NT4. Pass an
// unknown state (RobotState{}) when it can't be read; the policy treats that as
// disabled. See robot_contact/robot_contact.h; display_power/display_power_feed.h calls this.
void canary_board_set_robot_state(const robot_contact::RobotState &state);

// Overrides the IMU-chosen render orientation (NT4's /Canary/RenderOrientation,
// see orientation/render_orientation_feed.h). Anything but kDynamic turns the
// display to that orientation at once and stops the IMU from changing it;
// kDynamic hands control back to the IMU (which re-settles over its usual
// debounce). A no-op on a board with no runtime rotation.
void canary_board_set_render_orientation(RenderOrientation orientation);

// Writes a short, human-readable orientation/touch status line into out
// (NUL-terminated, bounded by out_size) for the "diagnostics" page's local
// (non-NT4) widgets -- see src/diagnostics/diagnostics.h, which wraps these for
// pages/page_registry.cpp. Matches LocalKeyValueProvider's signature
// (see pages/page.h) so src/main.cpp's wrappers are a direct passthrough.
// A board with no IMU/touchscreen (e.g. the 1.47" LCD board) always
// returns false -- there's nothing to show, not an error.
bool canary_board_diagnostics_orientation(char *out, size_t out_size);
bool canary_board_diagnostics_touch_status(char *out, size_t out_size);

// Writes RGB565 pixels straight to the panel, bypassing LVGL -- the camera
// stream's decoded frames (src/camera/camera_stream.cpp). `area` is in LVGL's
// logical (rotated) coordinates and must be even-aligned in both axes;
// `pixels` has a row pitch of `stride_px`. Safe to call from core1: the
// driver serializes it against LVGL's own flushes. At most
// kBoardBlitMaxPixels per call. A board that can't do this returns false,
// and says so up front through board_info.h's supports_blit.
constexpr size_t kBoardBlitMaxPixels = 2048;
bool canary_board_blit(const lv_area_t &area, const uint16_t *pixels, int32_t stride_px);
