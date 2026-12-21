#pragma once

#include <cstddef>
#include <cstdint>

#include "hardware/spi.h"
#include "lvgl.h"
#include "st7789_pixel_ops.h"

/*
 * Waveshare RP2350-LCD-1.47-A
 *
 * MCU:
 *     RP2350
 *
 * LCD controller:
 *     ST7789V3
 *
 * Physical LCD resolution:
 *     172 x 320
 *
 * SPI:
 *     SPI0
 *
 * GPIO:
 *     CS   = GPIO17
 *     DC   = GPIO16
 *     SCLK = GPIO18
 *     MOSI = GPIO19
 *     RST  = GPIO20
 *     BL   = GPIO21
 *
 *
 * LVGL:
 *     LVGL 9.x
 *
 * Pixel format:
 *     RGB565
 *
 *
 * Rotation:
 *
 *     Portrait
 *         172 x 320
 *
 *     Landscape
 *         320 x 172
 *
 *     PortraitFlipped
 *         172 x 320
 *
 *     LandscapeFlipped
 *         320 x 172
 *
 *
 * Rotation is performed by the ST7789's own MADCTL row/column-exchange
 * bits, not by LVGL in software -- see init_st7789()'s and set_window()'s
 * comments for the per-rotation MADCTL/address-window table this is built
 * from. LVGL is still told (via lv_display_set_rotation() in init_lvgl())
 * that it's rendering into a rotated logical screen, so page/grid layout
 * code keeps seeing the expected logical width/height -- only how the
 * driver gets pixels onto the physical panel changes.
 *
 *
 * Pixel transfer:
 *
 * The RP2350's PL022 SPI peripheral shifts each configured-width register
 * value out MSB-first. Configuring it for 16-bit transfers (rather than
 * the 8-bit width used for command/parameter bytes) means a native
 * little-endian RGB565 pixel goes out high-byte-first -- exactly the
 * big-endian wire order the ST7789 expects -- with no separate byte-swap
 * pass needed. Combined with DMA (see flush()'s comment), the CPU never
 * touches pixel bytes at all: it configures one DMA transfer per flushed
 * chunk and returns immediately, picking the transfer back up from a DMA
 * completion interrupt.
 *
 * st7789::swap_rgb565_bytes() (st7789_pixel_ops.h) is kept, tested, and
 * unused by this path -- a documented fallback (8-bit DMA + a software
 * swap pass) if the 16-bit-SPI-width trick doesn't hold up on real
 * hardware.
 */

class WaveshareRP2350LCD147 {
public:
  static constexpr uint16_t WIDTH = 172;
  static constexpr uint16_t HEIGHT = 320;

  // ========================================================================
  // Partial rendering configuration.
  //
  // 172 x 106 x 2 bytes = 36,464 bytes per buffer. Caller-owned: buffer1,
  // buffer2 (LVGL's render buffers, passed to init_lvgl()). With
  // hardware (MADCTL) rotation, flush() DMAs straight from whichever of
  // those LVGL hands it -- no driver-owned rotation buffer needed.
  // ========================================================================

  static constexpr uint16_t BUFFER_HEIGHT = 106;

  static constexpr size_t BUFFER_SIZE = WIDTH * BUFFER_HEIGHT * sizeof(uint16_t);

  static constexpr uint LCD_CS = 17;
  static constexpr uint LCD_DC = 16;
  static constexpr uint LCD_SCLK = 18;
  static constexpr uint LCD_MOSI = 19;
  static constexpr uint LCD_RST = 20;
  static constexpr uint LCD_BL = 21;

  using Rotation = st7789::Rotation;

  explicit WaveshareRP2350LCD147(spi_inst_t *spi = spi0, uint32_t spi_baudrate = 40'000'000);

  // ========================================================================
  // Initialize the physical LCD.
  //
  // This initializes:
  //
  //     GPIO
  //     SPI
  //     DMA channel + completion interrupt
  //     ST7789V3 (including its MADCTL rotation bits, from `rotation`)
  //     Backlight
  // ========================================================================

  bool init(Rotation rotation = Rotation::Portrait);

  void set_backlight(bool enabled);

  // ========================================================================
  // Initialize LVGL.
  //
  // buffer1:
  //     LVGL render buffer #1.
  //
  // buffer2:
  //     LVGL render buffer #2.
  //
  // buffer_size:
  //     Size of buffer1 and buffer2 in bytes. Recommended: BUFFER_SIZE.
  // ========================================================================

  lv_display_t *init_lvgl(void *buffer1, void *buffer2, size_t buffer_size);

  lv_display_t *lvgl_display() const;

  Rotation rotation() const;

private:
  spi_inst_t *spi_;

  uint32_t spi_baudrate_;

  lv_display_t *display_;

  Rotation rotation_;

  int dma_channel_;

  void reset();

  void init_st7789();

  // ========================================================================
  // SPI helpers.
  //
  // write_command/write_data/write_data_byte all share the same
  // CS-low / DC / transfer / CS-high shape -- transfer() is the one
  // place that pattern is implemented. All three stay 8-bit-wide SPI
  // transfers (command bytes and address-window parameters); only the
  // pixel-data DMA burst (start_pixel_transfer(), below) switches to
  // 16-bit width.
  // ========================================================================

  void transfer(bool is_data, const uint8_t *data, size_t length);

  void write_command(uint8_t command);

  void write_data(const uint8_t *data, size_t length);

  void write_data_byte(uint8_t data);

  // ========================================================================
  // LCD address window. `area` is in LOGICAL coordinates (i.e. already in
  // whatever rotation_ implies -- 320x172 for Landscape). CASET always
  // carries the logical X range and RASET always carries the logical Y
  // range -- MADCTL's row/column-exchange bit (set once in
  // init_st7789()) tells the controller how to scan that window against
  // its own physical GRAM, it does not change which command carries
  // which logical axis. Only the fixed 34px padding offset moves between
  // CASET/RASET, depending on which one currently carries whichever
  // logical axis is the panel's physical 172-wide dimension for the
  // configured rotation_. See init_st7789()'s comment for the
  // per-rotation table this implements.
  // ========================================================================

  void set_window(const lv_area_t &area);

  // ========================================================================
  // Rotation mapping (LVGL logical-rotation flag only -- see
  // init_lvgl()'s lv_display_set_rotation() call. Does NOT affect the
  // ST7789's own MADCTL, which init_st7789() sets directly from
  // rotation_).
  // ========================================================================

  static lv_display_rotation_t to_lv_rotation(Rotation rotation);

  void flush(const lv_area_t *area, const uint8_t *pixel_data);

  static void flush_callback(lv_display_t *display, const lv_area_t *area, uint8_t *pixel_data);

  // ========================================================================
  // Pixel transfer: switches SPI to 16-bit width, drops CS, and starts a
  // DMA transfer from `data` (byte_count bytes -- must be even) to the
  // SPI peripheral. Returns immediately; the DMA completion interrupt
  // (dma_irq_handler()) raises CS, restores 8-bit SPI width, and calls
  // lv_display_flush_ready().
  // ========================================================================

  void start_pixel_transfer(const uint8_t *data, size_t byte_count);

  void on_dma_complete();

  static void dma_irq_handler();

  // ========================================================================
  // Only one instance of this driver is ever created (one physical
  // display) -- used by dma_irq_handler(), which (unlike flush_callback,
  // routed through LVGL's own per-display user-data) has no built-in way
  // to recover a `this` pointer from a bare hardware interrupt.
  // ========================================================================

  static WaveshareRP2350LCD147 *s_active_instance;
};
