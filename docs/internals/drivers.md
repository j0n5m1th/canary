# Display drivers

Detail behind the Boards section of [architecture.md](../architecture.md#boards). Each chip has one
driver under `src/drivers/<board>/`. Chip-specific operations that need no hardware (byte-order
conversion, address-window encoding) are header-only files beside the driver, and portable helpers
live in `src/drivers/common/`. Host tests mirror this layout under `tests/drivers/`.

## CO5300 AMOLED (the `amoled164` board)

`WaveshareRP2350AMOLED164` (`src/drivers/amoled164/`) drives a 280 x 456 portrait panel. The
firmware runs it as 456 x 280 logical landscape and rotates to follow the motion sensor.

- **QSPI over PIO, not a hardware SPI peripheral.** No SPI peripheral is wired to this panel. One
  PIO state machine (`amoled_qspi.pio`) drives all four data lines. Pixel bursts go out by DMA into
  the state machine's transmit FIFO, so `flush()` returns without blocking the main loop.
  `deselect()` waits for the state machine's transmit-stall flag before raising chip select, so CS
  never cuts off the last bits of a command. The PIO divider follows `clk_sys`, which keeps the
  panel clock at or under 75 MHz when `CANARY_SYS_CLK_KHZ` changes.
- **The flush, step by step.** LVGL renders one strip into its single render buffer and calls
  `flush_callback()`, which calls `flush()`:
  1. `co5300::plan_windows()` returns the one or two panel windows. `flush()` copies the strip into
     the strip buffer that `StripBufferPair` names (two, alternating), turned by
     `lv_draw_sw_rotate()` when the display is rotated.
  2. `acquire_bus()` takes the bus. It waits for the previous strip's DMA (and a camera `blit()`).
  3. `flush()` sets the address window and starts the DMA from the strip buffer.

  `flush_callback()` then calls `lv_display_flush_ready()`, so LVGL renders the next strip while
  this one drains. `on_dma_complete()` raises CS, sends the second window of a split strip, and at
  the end marks the strip buffer free and releases the bus. A strip is never copied into a buffer
  that a transfer is still reading.
- **Software rotation.** The CO5300's `MADCTL` command has no row/column-exchange bit, so rotation
  is done by `lv_draw_sw_rotate()` in `flush()`, which turns the flushed area and its pixels into
  the panel's fixed portrait layout. `set_rotation()` can be called at runtime for auto-rotation.
- **No byte-swap pass.** A 16-bit DMA into a 16-bit autopull state machine sends each RGB565 pixel
  high byte first, which is the order the CO5300 wants (`co5300::kAutopullBits`).
- **Even-sized windows.** `CASET` and `RASET` need the start and the span of every address window to
  be even, on both axes. An odd width produces sheared, trapezoid-shaped tearing. A
  `LV_EVENT_INVALIDATE_AREA` callback (`rounder_callback()`) rounds every invalidated area outward
  to even numbers before rotation.
- **Column 256 split.** The CO5300 drops the first column of any window whose column range crosses
  column address 256. With the panel's 20-column padding that is physical column 236, and the
  dropped column keeps its old contents: a one-pixel stale line across an LVGL strip. `flush()`
  sends any window that straddles it as two windows.
  - `co5300::plan_windows()` (`co5300_pixel_ops.h`) is the one module that does this for both draw
    paths. It cuts the logical area at `column_split_coordinate()` and maps each part to its
    physical panel window for the rotation. The mapping equals `lv_display_rotate_area()`'s, checked
    against a real `lv_display_t` in `test_co5300_pixel_ops`. `pack_part()` copies a part's pixels.
  - `flush()` and `blit()` then differ only in how they take the bus and send.
  - The second window is sent from `on_dma_complete()` before the flush is reported done.

  Keep this split in any rework of `flush()` or `set_window()`.
- **A shared panel.** LVGL's `flush()` on core0 and the camera's `blit()` on core1 share the panel
  through a cross-core bus lock. `blit()` plans and packs the same way into its own scratch buffer and uses its own
  polled DMA channel. A runtime brightness or power command must take the bus with `acquire_bus()`
  (`waveshare_rp2350_amoled_164_power.cpp`).
- **Touch and motion.** FT3168 touch and the QMI8658 motion sensor share one I2C bus. Use the SDK's
  `i2c_*_timeout_us()` calls. The drivers report failures through `take_bus_error()`, and
  `canary_board_poll()` recovers the bus.

## ST7789 (the `lcd147` board)

A Reference board: built by CI, not by the release tooling. `WaveshareRP2350LCD147`
(`src/drivers/lcd147/`) uses hardware SPI, with one DMA channel moving each flushed chunk from
LVGL's render buffer to the SPI peripheral. `flush()` programs the address window, starts the transfer and returns. A DMA-completion
interrupt raises chip select and calls `lv_display_flush_ready()`.

- 16-bit SPI width makes the peripheral send each RGB565 pixel high byte first with no CPU
  byte-swap. `st7789::swap_rgb565_bytes()` stays, tested, as a fallback.
- Rotation uses the controller's own `MADCTL` bits (`madctl_for_rotation()`), so there is no
  software rotation pass. `set_window()` applies the fixed 34-pixel column offset (the panel exposes
  172 of the controller's 240 columns) to whichever of `CASET` or `RASET` carries the panel's
  physical 172-pixel dimension for the current rotation.
- Display inversion is on (`CMD_INVON`). This is an IPS panel and needs it for correct colors.
- `canary_board_blit()` returns false: the camera page is not implemented on this board.
