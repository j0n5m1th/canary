// A board that does nothing, for the host: every canary_board_* function of src/board/board.h with
// trivial behavior. tests/board/test_null_board_interface.cpp takes the address of each one, so a
// function added to board.h without a line here fails the host build, which is the cue that every
// real board needs it too.
//
// tests/behavior/sim_board.cpp builds on this file and supplies its own touch and orientation
// readouts: it defines CANARY_NULL_BOARD_SKIP_TOUCH and CANARY_NULL_BOARD_SKIP_ORIENTATION for the
// functions it replaces.

#include <cstdint>
#include <vector>

#include "board/board.h"
#include "board/board_info.h"

namespace {

std::vector<uint16_t> g_framebuffer;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

}  // namespace

void canary_board_init() {}

lv_display_t *canary_board_init_lvgl() {
  const int32_t width = canary_board_info().default_width;
  const int32_t height = canary_board_info().default_height;
  lv_display_t *display = lv_display_create(width, height);
  g_framebuffer.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);
  return display;
}

#if !defined(CANARY_NULL_BOARD_SKIP_TOUCH)
BoardGesture canary_board_poll() {
  return BoardGesture::kNone;
}

BoardHold canary_board_hold() {
  return BoardHold{};
}

bool canary_board_diagnostics_touch_status(char *, size_t) {
  return false;
}
#endif

void canary_board_note_activity() {}

void canary_board_set_display_held_on(bool) {}

void canary_board_set_robot_state(const robot_contact::RobotState &) {}

void canary_board_set_render_orientation(RenderOrientation) {}

#if !defined(CANARY_NULL_BOARD_SKIP_ORIENTATION)
bool canary_board_diagnostics_orientation(char *, size_t) {
  return false;
}
#endif

bool canary_board_blit(const lv_area_t &, const uint16_t *, int32_t) {
  return false;
}
