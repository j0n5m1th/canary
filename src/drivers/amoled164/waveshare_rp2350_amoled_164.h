#pragma once

#include <cstddef>
#include <cstdint>

#include "hardware/pio.h"
#include "hardware/sync.h"
#include "co5300_pixel_ops.h"
#include "lvgl.h"
#include "waveshare_rp2350_amoled_164_rotation.h"

/*
 * Waveshare RP2350-Touch-AMOLED-1.64
 *
 * MCU:
 *     RP2350
 *
 * Display controller:
 *     CO5300
 *
 * Physical panel resolution:
 *     280 x 456 (native portrait)
 *
 * Interface:
 *     QSPI, bit-banged via one PIO state machine + DMA -- this panel has
 *     no hardware SPI peripheral wired to it at all (unlike
 *     WaveshareRP2350LCD147's ST7789, which uses spi0 directly). See
 *     src/drivers/amoled164/amoled_qspi.pio.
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
 *     Software, via LVGL's own lv_draw_sw_rotate() -- NOT hardware/free
 *     the way WaveshareRP2350LCD147's ST7789 does it via MADCTL's MV bit.
 *     Confirmed from the CO5300's own datasheet (CHIPONE, "Datasheet
 *     V0.01 2023", command 36h "Scan direction control"): its MADCTL only
 *     has MY (row direction) and MX (column direction) bits -- no MV
 *     (row/column exchange) bit at all, unlike the ST77xx family. That
 *     means MADCTL alone can mirror the image but can never actually
 *     rotate it 90/270 degrees; there is no zero-cost option here.
 *
 *     set_rotation() is callable at runtime (not just at construction),
 *     since the eventual IMU-driven "always render up" feature needs to
 *     change it while running. flush() uses co5300::plan_windows() (equal to
 *     lv_display_rotate_area()) + lv_draw_sw_rotate() to transform both the flushed area and the
 *     actual pixel content from LVGL's logical (rotated) coordinate space
 *     into the panel's fixed physical (280x456 portrait) GRAM layout
 *     before it ever reaches set_window()/the DMA burst -- both of those
 *     stay written purely in terms of physical coordinates, unaware
 *     rotation exists.
 *
 *     This has a real per-flush CPU cost (an actual pixel transpose, not
 *     just a coordinate remap) that the ST7789 driver's hardware rotation
 *     never had to pay. A 50 Hz telemetry profile measured
 *     lv_draw_sw_rotate() at 0.2% of sampled core0 time, so a custom
 *     transpose is not currently justified. Re-profile before optimizing
 *     if a representative workload shows redraw or camera performance
 *     trouble (see docs/architecture.md, Camera limits).
 *
 *
 * Pixel transfer:
 *
 * A single PIO state machine (see amoled_qspi.pio) drives DIO0-3 in
 * parallel; the CO5300's own command interface additionally reuses that
 * same state machine, one byte at a time via pio_sm_put_blocking(), to
 * bit-bang 1-wire-style command/address/data sequences (see
 * send_byte_1wire()'s comment) -- ported from the vendor reference's
 * QSPI_DATA_Write()/QSPI_CMD_Write(), which are byte-for-byte identical to
 * each other. Only the actual pixel burst uses DMA, writing RGB565 pixels
 * straight from LVGL's buffer into the state machine's TX FIFO at 16-bit
 * DMA transfer width (the reference used 8-bit). With the state machine's
 * 16-bit autopull that sends every pixel high byte first -- the CO5300's
 * big-endian order -- so, like the ST7789 driver's 16-bit SPI trick, no
 * CPU byte-swap pass is needed. See co5300::kAutopullBits
 * (co5300_pixel_ops.h) for the details and tests/drivers/
 * test_co5300_pixel_ops.cpp for a model-based check of the waveform.
 */

class WaveshareRP2350AMOLED164 {
public:
  // ========================================================================
  // Physical panel dimensions (native portrait -- see the rotation note
  // above).
  // ========================================================================

  static constexpr uint16_t WIDTH = 280;
  static constexpr uint16_t HEIGHT = 456;

  // ========================================================================
  // Partial rendering configuration.
  //
  // 280 x 48 x 2 bytes = 26,880 bytes per buffer -- in the same ballpark
  // as WaveshareRP2350LCD147's ~36KB/buffer budget, on a panel with over
  // 3x the total pixel count, so a fixed buffer height (rather than
  // matching the same fraction of the panel) is what keeps SRAM usage
  // (also shared with lwIP/NT4 buffers -- see src/main.cpp) from growing
  // with it.
  //
  // Was 64 (35,840 bytes/buffer). Going to 48 was a mitigation for a
  // hairline seam in landscape that only hid it. The real cause, found
  // later: the CO5300 drops the first column of any window crossing
  // column address 256, and at 64 the straddling strip's lost row happened
  // to land on visible content (y=228 on the FMS page). flush() now splits
  // such windows (see co5300::kColumnAddressSplit), so this constant no
  // longer matters for correctness -- only for SRAM and flush granularity.
  // ========================================================================

  static constexpr uint16_t BUFFER_HEIGHT = 48;

  static constexpr size_t BUFFER_SIZE = WIDTH * BUFFER_HEIGHT * sizeof(uint16_t);

  // ========================================================================
  // GPIO. QSPI-over-PIO, not a hardware SPI peripheral -- see the class
  // comment above and amoled_qspi.pio.
  // ========================================================================

  static constexpr uint PIN_CS = 9;
  static constexpr uint PIN_SCLK = 10;
  static constexpr uint PIN_DIO0 = 11;
  static constexpr uint PIN_DIO1 = 12;
  static constexpr uint PIN_DIO2 = 13;
  static constexpr uint PIN_DIO3 = 14;
  static constexpr uint PIN_RST = 15;

  // ========================================================================
  // Rotation -- software (see the class comment above). Landscape/
  // LandscapeFlipped's exact LVGL rotation value (90 vs 270) is a best
  // guess pending on-hardware confirmation of which way looks right for
  // this panel's physical mounting -- see to_lv_rotation()'s comment.
  // ========================================================================

  using Rotation = WaveshareRP2350AMOLED164Rotation;

  explicit WaveshareRP2350AMOLED164(PIO pio = pio0, uint state_machine = 0);

  // ========================================================================
  // Initialize the physical display.
  //
  // This initializes:
  //
  //     GPIO
  //     PIO state machine
  //     DMA channel + completion interrupt
  //     CO5300 (sleep-out, pixel format, brightness, display-on)
  // ========================================================================

  bool init();

  // ========================================================================
  // Brightness. 0-100. Safe to call at runtime: it takes the same panel
  // ownership an LVGL flush or a camera blit holds, so the command never
  // lands in the middle of a pixel transfer. Returns false (and changes
  // nothing) if the bus stays busy past a short timeout; the caller just
  // tries again later.
  // ========================================================================

  bool set_brightness(uint8_t percent);

  // ========================================================================
  // Panel display on / off (DISPON / DISPOFF). Off stops the panel emitting
  // light at all, which brightness 0 does not quite do on an AMOLED; frame
  // memory is kept, so on again shows the same image at once. Same bus rule
  // and return value as set_brightness().
  // ========================================================================

  bool set_display_on(bool on);

  // ========================================================================
  // Initialize LVGL.
  //
  // buffer:
  //     The one LVGL render buffer (alignas(4)).
  //
  // buffer_size:
  //     Its size in bytes, at most BUFFER_SIZE (the driver's own strip
  //     buffers hold one whole strip). Recommended: BUFFER_SIZE. nullptr if
  //     larger.
  // ========================================================================

  lv_display_t *init_lvgl(void *buffer, size_t buffer_size);

  // ========================================================================
  // Set rotation. Callable at any time after init_lvgl() (not just
  // once, unlike WaveshareRP2350LCD147) -- updates LVGL's logical
  // resolution/layout (lv_display_set_rotation(), which also triggers a
  // full-screen invalidation) and, from then on, flush() rotates each
  // flushed area's actual pixel content to match. Software rotation
  // only -- see the class comment.
  // ========================================================================

  void set_rotation(Rotation rotation);

  lv_display_t *lvgl_display() const;

  Rotation rotation() const;

  // ========================================================================
  // Direct blits that bypass LVGL -- the camera stream's decoded pixels,
  // written straight to the panel from core1 (see src/camera/
  // camera_stream.cpp). The one method here that's safe to call from
  // core1: it shares the panel with LVGL's flush() through a cross-core
  // bus lock (acquire_bus()) and uses its own DMA channel with no
  // interrupt, so it never touches core0's DMA IRQ or LVGL state.
  //
  // `area` is in LOGICAL coordinates (the space LVGL draws in, rotated
  // per rotation()), must be even-aligned in both axes (see
  // rounder_callback()) and at most BLIT_MAX_PIXELS; `pixels` is native
  // RGB565 with a row pitch of `stride_px`. Synchronous: rotates into a
  // scratch buffer, takes the bus, sends, waits for the transfer to
  // finish and releases it -- so LVGL never waits longer than one blit
  // (~130 us for a full 4 KB one). False if the area is invalid or the
  // bus never came free.
  // ========================================================================

  static constexpr size_t BLIT_MAX_PIXELS = 2048;

  bool blit(const lv_area_t &area, const uint16_t *pixels, int32_t stride_px);

private:
  // ========================================================================
  // Hardware.
  // ========================================================================

  PIO pio_;

  uint state_machine_;

  uint pio_program_offset_;

  int dma_channel_;

  lv_display_t *display_;

  Rotation rotation_;

  // The two buffers flush() copies each strip into (rotated, or straight in
  // portrait) before DMA, alternating per strip -- see co5300::
  // StripBufferPair. LVGL has one render buffer, free again as soon as the
  // copy is made, so the next strip renders while DMA drains the other of
  // these. Each holds a whole strip in any orientation (the same pixel
  // count as LVGL's buffer). Fixed-size members, not heap allocations.
  alignas(4) uint8_t strip_buffers_[2][BUFFER_SIZE];  // aligned: 16-bit pixel DMA

  co5300::StripBufferPair strips_;

  // ========================================================================
  // Rotation mapping (LVGL logical-rotation flag only). Landscape here
  // is a best guess (LV_DISPLAY_ROTATION_90) for which physical mounting
  // direction reads correctly on this panel -- unconfirmed on hardware,
  // same class of uncertainty WaveshareRP2350LCD147's own
  // madctl_for_rotation() describes for its less-common rotations. If
  // the panel comes up rotated the wrong way, swap the 90/270 values
  // here.
  // ========================================================================

  static lv_display_rotation_t to_lv_rotation(Rotation rotation);

  // Rotates (a plain copy in portrait) the pixels of one planned window part into `dst` as
  // one contiguous physical window, and returns its byte count. `pixels` is the whole logical
  // `area`'s RGB565 buffer, `stride_bytes` its row pitch. Shared by flush() and blit().
  static size_t pack_part(Rotation rotation, const co5300::WindowPart &part,
                          const co5300::InclusiveArea &area, const uint8_t *pixels,
                          int32_t stride_bytes, uint8_t *dst);

  void reset();

  void init_co5300();

  void select();

  void deselect();

  // ========================================================================
  // QSPI-over-PIO command/parameter writes -- all bit-banged one byte at
  // a time via the same state machine the pixel-burst DMA uses (see the
  // class comment). Ported from the vendor reference's QSPI_DATA_Write()/
  // QSPI_CMD_Write()/QSPI_REGISTER_Write()/QSPI_Pixel_Write() -- kept as
  // separate calls (rather than collapsed into one) to mirror those call
  // sites and keep this port easy to cross-check against the reference.
  // ========================================================================

  void send_byte_1wire(uint32_t value);

  // pio_sm_put_blocking() with a deadline plus a post-mortem capture --
  // see the .cpp. The SDK's own version spins forever if the state
  // machine stops draining, taking USB, the watchdog and the display
  // down with it.
  void put_word_diagnosed(uint32_t value);

  // Sends `interface_cmd` (0x02 for the CO5300's generic register
  // interface, 0x32 for its RGB pixel interface -- see
  // begin_ram_write()) followed by the 3-byte 0x00/`addr`/0x00 address
  // sequence the CO5300 expects after either one. Does not raise CS --
  // every caller wraps this in its own select()/deselect() (or, for
  // begin_ram_write(), leaves CS low for the DMA burst that follows).
  void send_command_address(uint8_t interface_cmd, uint8_t addr);

  // noinline: init_co5300() makes dozens of these calls, and left to itself the
  // compiler pastes a copy of the body into it (about +400 bytes of SRAM, since
  // this file runs from SRAM). Measured; keep them out of line.

  // select() + send_command_address(0x02, reg) + deselect(). No data
  // bytes -- e.g. sleep-out (0x11), display-on (0x29).
  __attribute__((noinline)) void write_command(uint8_t reg);

  // select() + send_command_address(0x02, reg) + one data byte +
  // deselect().
  __attribute__((noinline)) void write_command(uint8_t reg, uint8_t data);

  // select() + send_command_address(0x02, reg) + `length` data bytes +
  // deselect() -- e.g. CASET/RASET (4 bytes each).
  __attribute__((noinline)) void write_command(uint8_t reg, const uint8_t *data, size_t length);

  // ========================================================================
  // LCD address window (CASET/RASET, 0x2A/0x2B) -- `x_start`/`y_start`/
  // `x_end`/`y_end` are PHYSICAL panel coordinates (0..279 / 0..455).
  // Applies the fixed 20px column-padding offset the reference's
  // AMOLED_1IN64_SetWindows() applies to X only, on this panel's own
  // controller.
  // ========================================================================

  void set_window(uint32_t x_start, uint32_t y_start, uint32_t x_end, uint32_t y_end);

  // select() + send_command_address(0x32, 0x2C) ("write to display RAM
  // via the RGB pixel interface"). Deliberately does NOT deselect --
  // start_pixel_transfer()'s DMA burst continues in the same CS-low
  // window; on_dma_complete() raises CS once the burst has actually
  // finished shifting out.
  void begin_ram_write();

  // ========================================================================
  // LVGL flush.
  // ========================================================================

  // pixel_data is only read, and fully copied out (rotated or straight)
  // into a strip buffer before this returns, so the caller may give the
  // LVGL buffer back at once.
  void flush(const lv_area_t *area, const uint8_t *pixel_data);

  static void flush_callback(lv_display_t *display, const lv_area_t *area, uint8_t *pixel_data);

  // ========================================================================
  // Invalidated-area rounding.
  //
  // The CO5300's own datasheet (CASET/RASET command descriptions, 0x2A/
  // 0x2B) states both the start coordinate AND the span of every
  // address window "must can be divisible by 2" -- both axes, always,
  // not just under rotation. Portrait-orientation flushes never
  // violated this by coincidence (this driver's buffer height and the
  // panel's own 280px width are both already even), which is exactly
  // why this wasn't caught until Landscape's rotated chunk widths (39px
  // -- odd) exposed it as visible tearing during this feature's
  // bring-up. Rounds on LOGICAL coordinates, before rotation, and on
  // both axes unconditionally (not just whichever axis rotation will
  // later map to physical X) so it stays correct across every
  // rotation, not just the one active when this was written -- see
  // LVGL's own lv_nuttx_lcd.c driver for the reference pattern this
  // follows (registered against LV_EVENT_INVALIDATE_AREA).
  // ========================================================================

  static void rounder_callback(lv_event_t *event);

  // ========================================================================
  // Pixel transfer: begins the RAM-write command sequence, then starts a
  // DMA transfer from `data` (byte_count bytes) straight into the PIO
  // state machine's TX FIFO. Returns immediately; the DMA completion
  // interrupt (dma_irq_handler()) waits for the state machine to finish
  // shifting out (see deselect()), raises CS, sends the second window of a split flush if there is one,
  // and otherwise releases the bus.
  // ========================================================================

  void start_pixel_transfer(const uint8_t *data, size_t byte_count);

  void on_dma_complete();

  static void dma_irq_handler();

  // The second window of a flush that flush() split at column address
  // 256 (see co5300::kColumnAddressSplit). on_dma_complete() sends it
  // before the bus is released; written by flush() before the
  // first transfer starts, read only by the DMA interrupt after that.
  volatile bool has_pending_transfer_ = false;
  co5300::InclusiveArea pending_area_{};
  const uint8_t *pending_data_ = nullptr;
  size_t pending_byte_count_ = 0;

  // ========================================================================
  // Cross-core panel ownership -- see blit(). LVGL's flush() takes the
  // bus before its first command and on_dma_complete() releases it once
  // the whole flush (both halves of a split one) has gone out; blit()
  // holds it for one blit at a time, so LVGL never waits longer than one
  // ~4 KB transfer.
  // ========================================================================

  enum class BusOwner : uint8_t { kNone, kLvgl, kBlit, kCommand };

  volatile BusOwner bus_owner_ = BusOwner::kNone;

  spin_lock_t *bus_lock_ = nullptr;

  // Spins until the bus is free and claims it for `owner`; false (without
  // claiming it) after `timeout_us`.
  bool acquire_bus(BusOwner owner, uint32_t timeout_us);

  void release_bus();

  // Blit state -- only ever touched by the core calling blit().
  int blit_dma_channel_ = -1;
  alignas(4) uint16_t blit_scratch_[BLIT_MAX_PIXELS];

  // Sets the window, sends one burst on blit_dma_channel_ and waits for
  // it (and the state machine) to drain, then raises CS. Bus held.
  void send_blit_window(const co5300::InclusiveArea &physical, const uint16_t *data,
                        size_t pixel_count);

  // ========================================================================
  // Only one instance of this driver is ever created (one physical
  // display) -- used by dma_irq_handler(), which (unlike flush_callback,
  // routed through LVGL's own per-display user-data) has no built-in way
  // to recover a `this` pointer from a bare hardware interrupt.
  // ========================================================================

  static WaveshareRP2350AMOLED164 *s_active_instance;
};

// Puts `display` in the state BoardDisplayPower asks for (brightness and display
// on/off, in the order that avoids a flash). Defined with set_brightness() in
// waveshare_rp2350_amoled_164_power.cpp. False if the panel bus was busy; retry.
bool amoled164_apply_output(WaveshareRP2350AMOLED164 &display, uint8_t percent, bool panel_on);
