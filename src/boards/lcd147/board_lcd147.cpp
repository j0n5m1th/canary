// Board implementation for the Waveshare RP2350-LCD-1.47-A -- see
// src/board/board.h. Thin wrapper around WaveshareRP2350LCD147; this board
// has no touch or IMU, so canary_board_poll() always reports kNone.

#include "board/board.h"
#include "board/board_info.h"

#include "hardware/spi.h"

#include "debug_log.h"
#include "drivers/lcd147/waveshare_rp2350_lcd_147.h"

#ifdef CANARY_HAS_SD
static_assert(canary_board_info().has_sd == (CANARY_HAS_SD != 0), "BoardInfo.has_sd");
#else
static_assert(!canary_board_info().has_sd, "BoardInfo.has_sd");
#endif
static_assert(canary_board_info().flash_bytes == PICO_FLASH_SIZE_BYTES, "BoardInfo.flash_bytes");

namespace {

// 62.5MHz, up from the previous 40MHz default -- the flush path is
// DMA-driven and non-blocking (see WaveshareRP2350LCD147::flush()'s
// comment), so per-chunk transfer time is now the dominant remaining
// cost and scales directly with SPI clock. Still comfortably under
// the PL022 peripheral's own ceiling (peri_clk/2, ~75MHz at this
// board's default 150MHz clk_peri) -- spi_set_baudrate() rounds down
// to the nearest achievable divisor, logged in canary_board_init() below so
// the actual configured rate is visible without guessing.
WaveshareRP2350LCD147 s_display(spi0, 62'500'000);

uint8_t s_lcd_buffer_1[WaveshareRP2350LCD147::BUFFER_SIZE];
uint8_t s_lcd_buffer_2[WaveshareRP2350LCD147::BUFFER_SIZE];

}  // namespace

void canary_board_init() {
  s_display.init(WaveshareRP2350LCD147::Rotation::Landscape);
  debug_log_linef("[board] LCD SPI baud: requested=62500000 actual=%u", spi_get_baudrate(spi0));
}

lv_display_t *canary_board_init_lvgl() {
  return s_display.init_lvgl(s_lcd_buffer_1, s_lcd_buffer_2, sizeof(s_lcd_buffer_1));
}

BoardGesture canary_board_poll() {
  return BoardGesture::kNone;
}

BoardHold canary_board_hold() {
  return BoardHold();
}

void canary_board_note_activity() {
  // No-op -- this board doesn't manage its screen.
}

void canary_board_set_display_held_on(bool) {
  // No-op -- this board doesn't manage its screen.
}

void canary_board_set_robot_state(const robot_contact::RobotState &) {
  // No-op -- this board doesn't manage its screen.
}

void canary_board_set_render_orientation(RenderOrientation) {
  // No-op -- this board has no IMU and its rotation is fixed at init.
}

bool canary_board_diagnostics_orientation(char *, size_t) {
  return false;
}

bool canary_board_diagnostics_touch_status(char *, size_t) {
  return false;
}

static_assert(!canary_board_info().supports_blit, "canary_board_blit() below is a stub");

bool canary_board_blit(const lv_area_t &, const uint16_t *, int32_t) {
  // Not implemented for the ST7789 board yet: its flush path would need the
  // same cross-core bus lock the AMOLED driver has.
  return false;
}
