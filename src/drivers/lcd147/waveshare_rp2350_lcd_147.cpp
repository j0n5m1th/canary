#include "waveshare_rp2350_lcd_147.h"

#include <cstdio>
#include <cstring>

#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/spi.h"
#include "pico/stdlib.h"

#include "st7789_pixel_ops.h"

namespace {

constexpr uint8_t CMD_SWRESET = 0x01;
constexpr uint8_t CMD_SLPOUT = 0x11;
constexpr uint8_t CMD_NORON = 0x13;

constexpr uint8_t CMD_INVON = 0x21;

constexpr uint8_t CMD_DISPON = 0x29;

constexpr uint8_t CMD_CASET = 0x2A;
constexpr uint8_t CMD_RASET = 0x2B;
constexpr uint8_t CMD_RAMWR = 0x2C;

constexpr uint8_t CMD_MADCTL = 0x36;
constexpr uint8_t CMD_COLMOD = 0x3A;

constexpr uint8_t CMD_PORCTRL = 0xB2;
constexpr uint8_t CMD_GCTRL = 0xB7;
constexpr uint8_t CMD_VCOMS = 0xBB;

constexpr uint8_t CMD_LCMCTRL = 0xC0;
constexpr uint8_t CMD_VDVVRHEN = 0xC2;
constexpr uint8_t CMD_VRHS = 0xC3;
constexpr uint8_t CMD_VDVS = 0xC4;
constexpr uint8_t CMD_FRCTRL2 = 0xC6;

constexpr uint8_t CMD_PWCTRL1 = 0xD0;

constexpr uint8_t CMD_PVGAMCTRL = 0xE0;
constexpr uint8_t CMD_NVGAMCTRL = 0xE1;

// ============================================================================
// ST7789 MADCTL.
//
// BGR is always set -- the Waveshare panel expects BGR color ordering,
// independent of rotation. MY/MX/MV select the rotation itself:
//
//   MY (0x80): row address order
//   MX (0x40): column address order
//   MV (0x20): row/column exchange -- this is what actually swaps which
//              physical dimension CASET vs RASET addresses; MY/MX only
//              affect scan *direction* within whichever assignment MV
//              picked. See madctl_for_rotation()/set_window() below for
//              the per-rotation table this implements.
//
// Landscape (MV|MX|BGR = 0x68) is the only rotation this app actually
// uses today. The specific MX vs MY choice for it depends on this
// specific panel's internal scan-direction wiring, not just the ST7789
// datasheet, so it needed on-hardware confirmation -- MV|MY|BGR (0xA8)
// was tried first and confirmed (on real hardware, via the Field widget's
// two-color, unmistakably-asymmetric field map -- see
// nt4_widgets/nt4_field.h) to come up horizontally mirrored (blue/red
// alliance sides swapped left-right, not torn/scrambled, and not upside-
// down), which is exactly the class of bug a genuinely wrong table row
// (as opposed to just a wrong direction bit) would NOT produce -- so this
// switched to the next candidate in the same MV=1 family, MV|MX|BGR,
// which corrected it.
//
// LandscapeFlipped's value moved too, only to keep it distinct from
// Landscape's new one (a MADCTL collision between two differently-named
// rotations would be its own silent bug) -- it's still unused/unconfirmed
// on real hardware either way ("the only rotation this app actually uses
// today" above), so this picked the value that's actually a rigorous
// 180-degree opposite of the new Landscape: with MV=1 already exchanging
// axes, toggling MX alone (as the old table did for both Landscape and
// LandscapeFlipped, just swapped) only mirrors one of the two post-
// exchange axes, not both -- MV|MX|MY does. If some *other* rotation is
// ever pressed into service (Portrait/PortraitFlipped/LandscapeFlipped),
// it likely needs the same kind of on-hardware check before being
// trusted -- nothing here confirms those beyond the ST7789 datasheet's
// own generic description.
// ============================================================================

constexpr uint8_t MADCTL_MY = 0x80;
constexpr uint8_t MADCTL_MX = 0x40;
constexpr uint8_t MADCTL_MV = 0x20;
constexpr uint8_t MADCTL_BGR = 0x08;

uint8_t madctl_for_rotation(WaveshareRP2350LCD147::Rotation rotation) {
  using Rotation = WaveshareRP2350LCD147::Rotation;

  switch (rotation) {
    case Rotation::Portrait:
      return MADCTL_BGR;

    case Rotation::Landscape:
      return MADCTL_MV | MADCTL_MX | MADCTL_BGR;

    case Rotation::PortraitFlipped:
      return MADCTL_MX | MADCTL_MY | MADCTL_BGR;

    case Rotation::LandscapeFlipped:
      return MADCTL_MV | MADCTL_MX | MADCTL_MY | MADCTL_BGR;
  }

  return MADCTL_BGR;
}

constexpr uint8_t COLMOD_RGB565 = 0x55;

// ============================================================================
// Panel geometry.
//
// The ST7789 controller provides a 240-pixel-wide column-address space
// while this particular panel exposes only a 172-pixel-wide visible
// region:
//
//     240 - 172 = 68
//     68 / 2    = 34
//
// CASET always carries the logical X range and RASET always carries the
// logical Y range (MADCTL's MV bit changes how the controller scans that
// window against its own physical GRAM, not which command carries which
// logical axis -- see set_window()'s comment). This offset applies to
// whichever of CASET/RASET currently carries whatever logical axis is the
// panel's physical 172-wide dimension for the configured rotation --
// logical X for Portrait/PortraitFlipped, logical Y for Landscape/
// LandscapeFlipped. See set_window().
// ============================================================================

constexpr uint16_t kColumnPaddingPx = 34;

}  // namespace

WaveshareRP2350LCD147 *WaveshareRP2350LCD147::s_active_instance = nullptr;

WaveshareRP2350LCD147::WaveshareRP2350LCD147(spi_inst_t *spi, uint32_t spi_baudrate)
    : spi_(spi),
      spi_baudrate_(spi_baudrate),
      display_(nullptr),
      rotation_(Rotation::Portrait),
      dma_channel_(-1) {}

// ============================================================================
// Brings the panel up in this order: CS/DC/RST/BL GPIO (backlight left off),
// SPI, the DMA channel + its completion interrupt, then reset() +
// init_st7789(), and only then set_backlight(true) -- the panel stays dark
// until the controller is initialized, see the gpio_put(LCD_BL, 0) below.
// ============================================================================

bool WaveshareRP2350LCD147::init(Rotation rotation) {
  rotation_ = rotation;

  // ------------------------------------------------------------------------
  // Chip select.
  //
  // CS is manually toggled around each transfer (see transfer() and
  // start_pixel_transfer()) rather than handed to the SPI peripheral's
  // own hardware CS, so it stays on its default SIO/GPIO function here --
  // it must NOT be switched to GPIO_FUNC_SPI below alongside SCLK/MOSI.
  // ------------------------------------------------------------------------

  gpio_init(LCD_CS);

  gpio_set_dir(LCD_CS, GPIO_OUT);

  gpio_put(LCD_CS, 1);

  gpio_init(LCD_DC);

  gpio_set_dir(LCD_DC, GPIO_OUT);

  gpio_put(LCD_DC, 1);

  gpio_init(LCD_RST);

  gpio_set_dir(LCD_RST, GPIO_OUT);

  gpio_put(LCD_RST, 1);

  // ------------------------------------------------------------------------
  // Backlight.
  // ------------------------------------------------------------------------

  gpio_init(LCD_BL);

  gpio_set_dir(LCD_BL, GPIO_OUT);

  // Keep the backlight off until the display controller is initialized.
  gpio_put(LCD_BL, 0);

  // ------------------------------------------------------------------------
  // SPI.
  //
  // 8-bit width by default -- every command/parameter write uses this.
  // start_pixel_transfer() switches to 16-bit width just for the pixel
  // DMA burst and restores 8-bit width afterward (see on_dma_complete()).
  // ------------------------------------------------------------------------

  spi_init(spi_, spi_baudrate_);

  spi_set_format(spi_, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);

  // SCLK.
  gpio_set_function(LCD_SCLK, GPIO_FUNC_SPI);

  // MOSI.
  gpio_set_function(LCD_MOSI, GPIO_FUNC_SPI);

  // ------------------------------------------------------------------------
  // DMA channel + completion interrupt.
  //
  // One channel, claimed once and reused for every flush -- see
  // start_pixel_transfer()/on_dma_complete().
  // ------------------------------------------------------------------------

  s_active_instance = this;

  dma_channel_ = dma_claim_unused_channel(true);

  dma_channel_set_irq0_enabled(dma_channel_, true);

  irq_set_exclusive_handler(DMA_IRQ_0, dma_irq_handler);

  irq_set_enabled(DMA_IRQ_0, true);

  reset();

  init_st7789();

  set_backlight(true);

  return true;
}

void WaveshareRP2350LCD147::set_backlight(bool enabled) {
  gpio_put(LCD_BL, enabled ? 1 : 0);
}

// ============================================================================
// Shared SPI transfer (command/parameter bytes only -- always 8-bit width).
//
// Every command/data write to the ST7789 is: drop CS, set DC for
// command-vs-data, clock the bytes out, raise CS. This is the one place
// that shape is implemented; write_command/write_data/write_data_byte
// below are all thin callers.
// ============================================================================

void WaveshareRP2350LCD147::transfer(bool is_data, const uint8_t *data, size_t length) {
  gpio_put(LCD_CS, 0);

  gpio_put(LCD_DC, is_data ? 1 : 0);

  spi_write_blocking(spi_, data, length);

  gpio_put(LCD_CS, 1);
}

void WaveshareRP2350LCD147::write_command(uint8_t command) {
  transfer(false, &command, 1);
}

void WaveshareRP2350LCD147::write_data_byte(uint8_t data) {
  transfer(true, &data, 1);
}

void WaveshareRP2350LCD147::write_data(const uint8_t *data, size_t length) {
  if (data == nullptr || length == 0) {
    return;
  }

  transfer(true, data, length);
}

void WaveshareRP2350LCD147::reset() {
  gpio_put(LCD_RST, 1);

  sleep_ms(10);

  gpio_put(LCD_RST, 0);

  sleep_ms(20);

  gpio_put(LCD_RST, 1);

  sleep_ms(120);
}

// ============================================================================
// ST7789V3 initialization.
//
// This follows the Waveshare-style initialization sequence while keeping
// MADCTL in the normal portrait orientation.
//
// LVGL handles user-visible rotation in software.
// ============================================================================

void WaveshareRP2350LCD147::init_st7789() {
  write_command(CMD_SWRESET);

  sleep_ms(150);

  write_command(CMD_SLPOUT);

  sleep_ms(120);

  write_command(CMD_COLMOD);

  write_data_byte(COLMOD_RGB565);

  sleep_ms(10);

  write_command(CMD_PORCTRL);

  {
    const uint8_t data[] = {0x0C, 0x0C, 0x00, 0x33, 0x33};

    write_data(data, sizeof(data));
  }

  write_command(CMD_GCTRL);

  write_data_byte(0x35);

  write_command(CMD_VCOMS);

  write_data_byte(0x19);

  write_command(CMD_LCMCTRL);

  write_data_byte(0x2C);

  write_command(CMD_VDVVRHEN);

  {
    const uint8_t data[] = {0x01, 0xFF};

    write_data(data, sizeof(data));
  }

  write_command(CMD_VRHS);

  write_data_byte(0x12);

  write_command(CMD_VDVS);

  write_data_byte(0x20);

  write_command(CMD_FRCTRL2);

  write_data_byte(0x0F);

  write_command(CMD_PWCTRL1);

  {
    const uint8_t data[] = {0xA4, 0xA1};

    write_data(data, sizeof(data));
  }

  write_command(CMD_PVGAMCTRL);

  {
    const uint8_t data[] = {0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F,
                            0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23};

    write_data(data, sizeof(data));
  }

  write_command(CMD_NVGAMCTRL);

  {
    const uint8_t data[] = {0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F,
                            0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23};

    write_data(data, sizeof(data));
  }

  // ------------------------------------------------------------------------
  // MADCTL.
  //
  // Set once here, for whichever Rotation this instance was constructed
  // with -- see madctl_for_rotation()'s comment (above, in this file)
  // for the per-rotation table and which value is still an unconfirmed
  // best guess. set_window() applies the matching CASET/RASET axis
  // assignment on every flush.
  // ------------------------------------------------------------------------

  write_command(CMD_MADCTL);

  write_data_byte(madctl_for_rotation(rotation_));

  write_command(CMD_NORON);

  sleep_ms(10);

  // ------------------------------------------------------------------------
  // Display inversion ON.
  //
  // This panel is an IPS ST7789V3, which (unlike TN variants) needs
  // inversion ON to show correct, non-inverted colors. With INVOFF the
  // theme (docs/internals/style-guide.md) comes out inverted: a near-black
  // background (#1b1b1d) renders as near-white, near-white text (#e3e3e3)
  // as near-black, and the accent green (#66bf0d) as a red/magenta shade
  // (per-channel bitwise inversion of #66bf0d lands on #9940f2). If colors
  // are wrong with INVON, look elsewhere (e.g. MADCTL_BGR above).
  // ------------------------------------------------------------------------

  write_command(CMD_INVON);

  sleep_ms(10);

  write_command(CMD_DISPON);

  sleep_ms(100);
}

// ============================================================================
// Set LCD address window.
//
// The area passed to this function is always in PHYSICAL display coordinates:
//
//     x = 0..171
//     y = 0..319
//
// LVGL's rotation machinery has already converted the logical coordinates.
// ============================================================================

void WaveshareRP2350LCD147::set_window(const lv_area_t &area) {
  // `area` is in LOGICAL coordinates (already rotated, per rotation_ --
  // e.g. up to 320x172 for Landscape). CASET ALWAYS carries the logical
  // X range and RASET ALWAYS carries the logical Y range -- MADCTL's MV
  // bit (set once in init_st7789() via madctl_for_rotation()) tells the
  // controller how to reinterpret/scan that (CASET, RASET) window
  // against its own physical GRAM; it does NOT swap which logical axis
  // is sent via which command (swapping which axis feeds CASET vs RASET
  // per rotation would send a transposed window shape for any non-square
  // redraw area). Only the 34px column-padding offset moves between the
  // two, since which of X/Y is currently the panel's physical 172-wide
  // dimension does change with rotation.
  const st7789::AddressWindow window = st7789::logical_to_address_window(
      static_cast<uint16_t>(area.x1), static_cast<uint16_t>(area.x2),
      static_cast<uint16_t>(area.y1), static_cast<uint16_t>(area.y2), rotation_, kColumnPaddingPx);

  uint8_t data[4];

  write_command(CMD_CASET);

  st7789::encode_address_window(window.caset_start, window.caset_end, data);

  write_data(data, sizeof(data));

  write_command(CMD_RASET);

  st7789::encode_address_window(window.raset_start, window.raset_end, data);

  write_data(data, sizeof(data));

  write_command(CMD_RAMWR);
}

// ============================================================================
// Rotation mapping.
//
// Only tells LVGL which logical/physical dimension swap to report to the
// rest of the app (page/grid layout, widget sizing) -- init_lvgl() is the
// only caller. The ST7789's own physical rotation is set independently,
// in init_st7789() via madctl_for_rotation(); see that function's comment
// for the per-rotation table.
// ============================================================================

lv_display_rotation_t WaveshareRP2350LCD147::to_lv_rotation(Rotation rotation) {
  switch (rotation) {
    case Rotation::Portrait:
      return LV_DISPLAY_ROTATION_0;

    case Rotation::Landscape:
      return LV_DISPLAY_ROTATION_90;

    case Rotation::PortraitFlipped:
      return LV_DISPLAY_ROTATION_180;

    case Rotation::LandscapeFlipped:
      return LV_DISPLAY_ROTATION_270;
  }

  return LV_DISPLAY_ROTATION_0;
}

// ============================================================================
// LVGL flush.
//
// Data flow:
//
//     LVGL RGB565 buffer (buffer1 or buffer2) -- already in the right
//     rotated orientation and scan order for the ST7789's own MADCTL
//     rotation (see madctl_for_rotation()/set_window()), so no software
//     rotation pass is needed here -- straight to:
//             |
//             v
//     DMA, 16-bit SPI width (hardware handles the RGB565 byte order --
//     see the header's class comment)
//             |
//             v
//     ST7789 SPI
//
// This function does NOT wait for the transfer to finish -- it configures
// the DMA transfer and returns. lv_display_flush_ready() is called later,
// from on_dma_complete() (the DMA completion interrupt), once the SPI
// peripheral has actually finished shifting the last byte out (DMA
// "complete" only means the FIFO write is done, not that the wire
// transfer is -- see on_dma_complete()).
// ============================================================================

void WaveshareRP2350LCD147::flush(const lv_area_t *area, const uint8_t *pixel_data) {
  if (area == nullptr || pixel_data == nullptr) {
    return;
  }

  // ------------------------------------------------------------------------
  // area is already in LOGICAL coordinates (matching rotation_), and
  // pixel_data is a tightly-packed buffer for exactly this rect --
  // LV_DRAW_BUF_STRIDE_ALIGN is 1 in lv_conf.h, so there's no stride
  // padding to account for.
  // ------------------------------------------------------------------------

  const int32_t width = lv_area_get_width(area);

  const int32_t height = lv_area_get_height(area);

  if (width <= 0 || height <= 0) {
    return;
  }

  const size_t byte_count =
      static_cast<size_t>(width) * static_cast<size_t>(height) * sizeof(uint16_t);

  // ------------------------------------------------------------------------
  // Program LCD destination window and start the pixel transfer,
  // straight from LVGL's own buffer -- no copy, no rotation. This
  // returns immediately -- see on_dma_complete() for the rest.
  // ------------------------------------------------------------------------

  set_window(*area);

  start_pixel_transfer(pixel_data, byte_count);
}

// ============================================================================
// Start a DMA pixel transfer. Switches SPI to 16-bit width, drops CS/DC,
// and starts the DMA -- does not wait for it to finish.
// ============================================================================

void WaveshareRP2350LCD147::start_pixel_transfer(const uint8_t *data, size_t byte_count) {
  gpio_put(LCD_CS, 0);

  gpio_put(LCD_DC, 1);

  spi_set_format(spi_, 16, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);

  dma_channel_config config = dma_channel_get_default_config(dma_channel_);

  channel_config_set_transfer_data_size(&config, DMA_SIZE_16);

  channel_config_set_read_increment(&config, true);

  channel_config_set_write_increment(&config, false);

  channel_config_set_dreq(&config, spi_get_dreq(spi_, true));

  dma_channel_configure(dma_channel_, &config, &spi_get_hw(spi_)->dr, data,
                        byte_count / sizeof(uint16_t), true);
}

void WaveshareRP2350LCD147::dma_irq_handler() {
  if (s_active_instance != nullptr) {
    s_active_instance->on_dma_complete();
  }
}

// ============================================================================
// DMA completion handling.
//
// DMA "transfer complete" means every value has been written into the SPI
// peripheral's TX FIFO, NOT that the last one has finished shifting out
// over the wire -- CS must stay low until the peripheral is actually
// idle, or the tail end of the transfer gets corrupted/truncated. The
// spi_is_busy() spin below is bounded to at most the shift time of
// whatever's still in the FIFO/shift register (a handful of bit periods),
// not the whole transfer.
// ============================================================================

void WaveshareRP2350LCD147::on_dma_complete() {
  dma_hw->ints0 = 1u << dma_channel_;

  while (spi_is_busy(spi_)) {
    tight_loop_contents();
  }

  gpio_put(LCD_CS, 1);

  spi_set_format(spi_, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);

  lv_display_flush_ready(display_);
}

// ============================================================================
// LVGL flush callback.
//
// LVGL 9 signature:
//
//     display
//     area
//     pixel_data
// ============================================================================

void WaveshareRP2350LCD147::flush_callback(lv_display_t *display, const lv_area_t *area,
                                           uint8_t *pixel_data) {
  auto *driver = static_cast<WaveshareRP2350LCD147 *>(lv_display_get_user_data(display));

  if (driver == nullptr) {
    lv_display_flush_ready(display);

    return;
  }

  driver->flush(area, pixel_data);

  // Deliberately no lv_display_flush_ready() call here -- flush() above
  // only started an asynchronous DMA transfer; on_dma_complete() calls
  // lv_display_flush_ready() once that transfer has actually finished.
}

lv_display_t *WaveshareRP2350LCD147::init_lvgl(void *buffer1, void *buffer2, size_t buffer_size) {
  if (buffer1 == nullptr || buffer2 == nullptr) {
    return nullptr;
  }

  if (buffer_size == 0) {
    return nullptr;
  }

  // ------------------------------------------------------------------------
  // Create the display using PHYSICAL dimensions.
  //
  // This is intentionally always:
  //
  //     172 x 320
  //
  // LVGL's rotation mechanism changes the logical dimensions after this.
  // ------------------------------------------------------------------------

  display_ = lv_display_create(WIDTH, HEIGHT);

  if (display_ == nullptr) {
    return nullptr;
  }

  lv_display_set_user_data(display_, this);

  lv_display_set_color_format(display_, LV_COLOR_FORMAT_RGB565);

  lv_display_set_buffers(display_, buffer1, buffer2, static_cast<uint32_t>(buffer_size),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);

  lv_display_set_rotation(display_, to_lv_rotation(rotation_));

  lv_display_set_flush_cb(display_, flush_callback);

  return display_;
}

lv_display_t *WaveshareRP2350LCD147::lvgl_display() const {
  return display_;
}

WaveshareRP2350LCD147::Rotation WaveshareRP2350LCD147::rotation() const {
  return rotation_;
}
