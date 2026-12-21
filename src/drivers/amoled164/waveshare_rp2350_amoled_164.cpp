#include "waveshare_rp2350_amoled_164.h"

#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "pico/stdlib.h"
#include "tusb.h"

#include <cstring>

#include "amoled_qspi.pio.h"
#include "boot_trace.h"

// This file's number in a release image's boot-trace codes (see boot_trace.h).
#define BOOT_TRACE_FILE_ID 2
#include "co5300_pixel_ops.h"
#include "debug_log.h"

namespace {

// Display bring-up deliberately does NOT service USB.
//
// Bring-up does not starve USB: the whole boot reaches the main loop in
// ~760ms, and the longest stretch with the device stack unserviced is
// ~75ms -- nowhere near Linux's 5s control transfer timeout.
//
// Calling tud_task() during these waits would run USB work from thread
// context concurrently with the USB interrupt. TinyUSB's RP2040/RP2350
// driver does no locking between the two at all (hw_endpoint_lock_update()
// is an empty stub carrying a "todo add critsec as necessary to prevent
// issues between worker and IRQ" comment), so that is unsound by
// construction. Plain sleeps keep the rule that nothing touches the USB
// stack from thread context until the main loop owns it.
//
// Early-boot visibility comes from src/boot_trace.h instead, which buffers
// the timeline in RAM rather than transmitting it while the display is
// still coming up.

// ============================================================================
// CO5300 commands.
//
// Named where the value matches a standard MIPI DCS command this panel's
// init sequence is consistent with; the two marked "vendor-specific" are
// ported verbatim from the reference init sequence
// (reference/RP2350-Touch-AMOLED-1.64-LVGL/lib/AMOLED/AMOLED_1in64.c's
// AMOLED_1IN64_InitReg()) with no confirmed meaning beyond "the vendor's
// own working panel brings up correctly with these values sent".
// That demo code is Waveshare's, under the MIT license: see THIRD_PARTY_NOTICES.md.
// ============================================================================

constexpr uint8_t CMD_SLPOUT = 0x11;   // Sleep Out.
constexpr uint8_t CMD_TEON = 0x35;     // Tearing Effect Line On.
constexpr uint8_t CMD_COLMOD = 0x3A;   // Interface Pixel Format.
constexpr uint8_t CMD_WRDISBV = 0x51;  // Write Display Brightness.
constexpr uint8_t CMD_WRCTRLD = 0x53;  // Write Control Display.
constexpr uint8_t CMD_DISPON = 0x29;   // Display On.
constexpr uint8_t CMD_CASET = 0x2A;    // Column Address Set.
constexpr uint8_t CMD_RASET = 0x2B;    // Row Address Set.
constexpr uint8_t CMD_RAMWR = 0x2C;    // Memory Write.

constexpr uint8_t CMD_VENDOR_0x44 = 0x44;  // Vendor-specific -- meaning unconfirmed.
constexpr uint8_t CMD_VENDOR_0xC4 = 0xC4;  // Vendor-specific -- meaning unconfirmed.
constexpr uint8_t CMD_VENDOR_0x63 = 0x63;  // Vendor-specific -- meaning unconfirmed.

// ============================================================================
// The two "interface" trigger bytes the CO5300 expects before an
// address/RAM-write sequence -- see send_command_address()'s comment.
// ============================================================================

constexpr uint8_t INTERFACE_REGISTER = 0x02;  // Generic register interface.
constexpr uint8_t INTERFACE_PIXEL = 0x32;     // RGB pixel (RAM-write) interface.

constexpr uint8_t COLMOD_RGB565 = 0x55;

// ============================================================================
// Panel geometry.
//
// This panel's controller exposes a wider column-address space than the
// panel's own visible 280px -- ported from the reference's
// AMOLED_1IN64_SetWindows(), which applies this offset to X only, on
// every window it sets.
// ============================================================================

constexpr uint32_t kColumnPaddingPx = 20;

// Physical column (before padding) whose column address is
// co5300::kColumnAddressSplit -- see flush().
constexpr int32_t kSplitPhysicalColumn =
    co5300::kColumnAddressSplit - static_cast<int32_t>(kColumnPaddingPx);

}  // namespace

// ============================================================================
// Static member.
// ============================================================================

WaveshareRP2350AMOLED164 *WaveshareRP2350AMOLED164::s_active_instance = nullptr;

// Counts entries into the DMA completion interrupt. Reported by
// put_word_diagnosed()'s post-mortem: a non-zero count before the first
// pixel transfer has ever been started would mean the handler is running
// spuriously -- and it dereferences display_, which is still null that
// early.
static volatile uint32_t s_dma_irq_count = 0;

WaveshareRP2350AMOLED164::WaveshareRP2350AMOLED164(PIO pio, uint state_machine)
    : pio_(pio),
      state_machine_(state_machine),
      pio_program_offset_(0),
      dma_channel_(-1),
      display_(nullptr),
      rotation_(Rotation::Portrait) {}

// ============================================================================
// Brings the panel up in this order: CS/reset GPIO, the PIO state machine,
// the DMA channel + its completion interrupt, then reset() + init_co5300().
// The panel commands go out over that PIO/DMA path, so it has to be in
// place before the CO5300 is woken -- see the "amoled: pio/dma ready"
// checkpoint just before reset() below.
// ============================================================================

bool WaveshareRP2350AMOLED164::init() {
  debug_log_linef("[amoled] init() start (pio=%d sm=%u)", pio_get_index(pio_), state_machine_);

  // ------------------------------------------------------------------------
  // Chip select. Manually toggled around each transfer (see select()/
  // deselect()), not PIO/DMA-driven, so it stays on its default SIO/GPIO
  // function.
  // ------------------------------------------------------------------------

  gpio_init(PIN_CS);

  gpio_set_dir(PIN_CS, GPIO_OUT);

  gpio_put(PIN_CS, 1);

  gpio_init(PIN_RST);

  gpio_set_dir(PIN_RST, GPIO_OUT);

  gpio_put(PIN_RST, 1);

  debug_log_linef("[amoled] GPIO configured");
  boot_trace_mark("amoled: gpio");

  // ------------------------------------------------------------------------
  // PIO state machine -- SCLK + DIO0-3, running continuously. Both
  // command/address/data writes and pixel-burst DMA go through this same
  // state machine; see the header's class comment.
  // ------------------------------------------------------------------------

  boot_trace_mark("amoled: pio_add_program");
  pio_program_offset_ = pio_add_program(pio_, &qspi_4wire_data_program);

  boot_trace_mark("amoled: pio sm init");
  qspi_4wire_data_program_init(pio_, state_machine_, pio_program_offset_, PIN_SCLK, PIN_DIO0, 4);

  debug_log_linef("[amoled] PIO program added at offset=%u", pio_program_offset_);

  // ------------------------------------------------------------------------
  // DMA channel + completion interrupt.
  //
  // One channel, claimed once and reused for every flush -- see
  // start_pixel_transfer()/on_dma_complete().
  // ------------------------------------------------------------------------

  s_active_instance = this;

  boot_trace_mark("amoled: dma claim");
  dma_channel_ = dma_claim_unused_channel(true);

  dma_channel_set_irq0_enabled(dma_channel_, true);

  irq_set_exclusive_handler(DMA_IRQ_0, dma_irq_handler);

  // Below USB's priority, deliberately. on_dma_complete() below spins
  // (in deselect()) waiting for the PIO to finish shifting, bounded at
  // 1000us; at the SDK's default priority every interrupt shares one
  // level, so nothing can preempt that spin -- including USBCTRL_IRQ,
  // whose handler is what keeps the host's transfers moving. Dropping
  // this one a level means a slow drain can no longer add up to a
  // millisecond of latency to USB servicing.
  irq_set_priority(DMA_IRQ_0, PICO_DEFAULT_IRQ_PRIORITY + 0x40);
  irq_set_priority(USBCTRL_IRQ, PICO_DEFAULT_IRQ_PRIORITY);

  irq_set_enabled(DMA_IRQ_0, true);

  debug_log_linef("[amoled] DMA channel %d claimed", dma_channel_);

  // blit()'s own channel and the cross-core bus lock -- see the header.
  // No interrupt on this channel: blit() polls it, from whichever core
  // calls it.
  blit_dma_channel_ = dma_claim_unused_channel(true);
  bus_lock_ = spin_lock_instance(spin_lock_claim_unused(true));

  boot_trace_mark("amoled: pio/dma ready");

  reset();

  debug_log_linef("[amoled] reset() done");
  boot_trace_mark("amoled: reset() done");

  boot_trace_mark("amoled: init_co5300 enter");
  init_co5300();

  debug_log_linef("[amoled] init_co5300() done -- init() complete");
  boot_trace_mark("amoled: init_co5300() done");

  return true;
}

// ============================================================================
// Chip select.
// ============================================================================

void WaveshareRP2350AMOLED164::select() {
  gpio_put(PIN_CS, 0);
}

// Raises CS only once the state machine has clocked out everything queued
// to it. An empty TX FIFO isn't enough: the last word can still be in the
// output shift register. FDEBUG.TXSTALL (sticky, write-1-to-clear) sets when
// the state machine stalls on its next autopull, i.e. after the last bit's
// clock edge -- the pico-extras ST7789 example's wait_idle().
//
// Defensive, not a fix for anything seen: measured on the board (2026-09-
// 24), across ~15k CS rises under load the state machine had always already
// finished, because at clkdiv 1.0 it outruns the CPU packing command bytes.
// But nothing enforced that. A slower PIO clock or a faster command path
// would start cutting off the tail of CASET/RASET silently. Costs one
// register write and read when already idle. Bounded because this also runs
// from the DMA interrupt (on_dma_complete()).
void WaveshareRP2350AMOLED164::deselect() {
  constexpr uint32_t kIdleTimeoutUs = 1000;
  const uint32_t stall_mask = 1u << (PIO_FDEBUG_TXSTALL_LSB + state_machine_);
  pio_->fdebug = stall_mask;
  const uint64_t deadline_us = time_us_64() + kIdleTimeoutUs;
  while ((pio_->fdebug & stall_mask) == 0 && time_us_64() < deadline_us) {
    tight_loop_contents();
  }

  gpio_put(PIN_CS, 1);
}

// ============================================================================
// Bit-bang one byte, 1-wire-style, over the same 4-wire PIO state machine
// pixel bursts use -- the vendor reference's QSPI_DATA_Write()/
// QSPI_CMD_Write() encoding (a working, reverse-engineered encoding with no
// datasheet to check it against -- see amoled_qspi.pio's header comment),
// packed two units per FIFO word for this driver's 16-bit autopull
// threshold: see co5300::pack_command_byte(), and
// tests/drivers/amoled164/test_co5300_pixel_ops.cpp for the check that the waveform
// is identical to the reference's.
// ============================================================================

void WaveshareRP2350AMOLED164::send_byte_1wire(uint32_t value) {
  uint32_t words[co5300::kWordsPerCommandByte];

  co5300::pack_command_byte(static_cast<uint8_t>(value), words);

  for (uint32_t word : words) {
    put_word_diagnosed(word);
  }
}

// ============================================================================
// pio_sm_put_blocking() with a deadline and a post-mortem.
//
// The plain SDK call spins forever when the state machine stops draining
// its TX FIFO, with nothing serviced meanwhile -- no USB, no watchdog, no
// display. That is exactly how this board was found to die on a real
// Systemcore: enumeration succeeded, then the board went completely
// silent, which read from the host side as an RNDIS control-transfer
// timeout. Captures enough state machine state to say WHY it stalled,
// then leaves the watchdog to reboot us so the next boot can report it.
// ============================================================================

void WaveshareRP2350AMOLED164::put_word_diagnosed(uint32_t value) {
  // Four FIFO words at this program's 1.0 clock divider drain in well
  // under a microsecond; a millisecond is a pure safety margin.
  constexpr uint32_t kPutTimeoutUs = 1000;

  const uint64_t deadline_us = time_us_64() + kPutTimeoutUs;

  while (pio_sm_is_tx_fifo_full(pio_, state_machine_)) {
    if (time_us_64() >= deadline_us) {
      boot_trace_detailf("PIOSTALL ctrl=%lx fstat=%lx fdebug=%lx pc=%u irq=%lu dma_ints=%lx",
                         (unsigned long)pio_->ctrl, (unsigned long)pio_->fstat,
                         (unsigned long)pio_->fdebug, (unsigned)pio_sm_get_pc(pio_, state_machine_),
                         (unsigned long)s_dma_irq_count, (unsigned long)dma_hw->ints0);

      // Deliberately not returning: the whole point is to be still
      // stuck here when the watchdog fires, so the report above is
      // what the next boot finds.
      for (;;) {
      }
    }
  }

  pio_sm_put(pio_, state_machine_, value);
}

// ============================================================================
// Command/address sequence shared by every register write (interface_cmd
// == INTERFACE_REGISTER) and the RAM-write trigger (interface_cmd ==
// INTERFACE_PIXEL, see begin_ram_write()) -- ported from the reference's
// QSPI_REGISTER_Write()/QSPI_Pixel_Write(), which are identical except for
// this leading byte.
// ============================================================================

void WaveshareRP2350AMOLED164::send_command_address(uint8_t interface_cmd, uint8_t addr) {
  send_byte_1wire(interface_cmd);
  send_byte_1wire(0x00);
  send_byte_1wire(addr);
  send_byte_1wire(0x00);
}

void WaveshareRP2350AMOLED164::write_command(uint8_t reg) {
  select();

  send_command_address(INTERFACE_REGISTER, reg);

  deselect();
}

void WaveshareRP2350AMOLED164::write_command(uint8_t reg, uint8_t data) {
  select();

  send_command_address(INTERFACE_REGISTER, reg);

  send_byte_1wire(data);

  deselect();
}

void WaveshareRP2350AMOLED164::write_command(uint8_t reg, const uint8_t *data, size_t length) {
  select();

  send_command_address(INTERFACE_REGISTER, reg);

  for (size_t i = 0; i < length; ++i) {
    send_byte_1wire(data[i]);
  }

  deselect();
}

void WaveshareRP2350AMOLED164::reset() {
  gpio_put(PIN_RST, 1);

  sleep_ms(50);

  gpio_put(PIN_RST, 0);

  sleep_ms(50);

  gpio_put(PIN_RST, 1);

  sleep_ms(300);
}

// ============================================================================
// CO5300 initialization.
//
// Ported unchanged (same registers, same values, same order) from the
// reference's AMOLED_1IN64_InitReg().
// ============================================================================

void WaveshareRP2350AMOLED164::init_co5300() {
  debug_log_linef("[amoled] init_co5300(): SLPOUT");
  boot_trace_mark("amoled: co5300 SLPOUT");

  write_command(CMD_SLPOUT);

  sleep_ms(120);

  debug_log_linef("[amoled] init_co5300(): 0x44");
  boot_trace_mark("amoled: co5300 0x44");

  {
    const uint8_t data[] = {0x01, 0xC5};

    write_command(CMD_VENDOR_0x44, data, sizeof(data));
  }

  debug_log_linef("[amoled] init_co5300(): TEON");
  boot_trace_mark("amoled: co5300 TEON");

  write_command(CMD_TEON, static_cast<uint8_t>(0x00));

  debug_log_linef("[amoled] init_co5300(): COLMOD");
  boot_trace_mark("amoled: co5300 COLMOD");

  write_command(CMD_COLMOD, COLMOD_RGB565);

  debug_log_linef("[amoled] init_co5300(): 0xC4");
  boot_trace_mark("amoled: co5300 0xC4");

  write_command(CMD_VENDOR_0xC4, static_cast<uint8_t>(0x80));

  debug_log_linef("[amoled] init_co5300(): WRCTRLD");
  boot_trace_mark("amoled: co5300 WRCTRLD");

  write_command(CMD_WRCTRLD, static_cast<uint8_t>(0x20));

  debug_log_linef("[amoled] init_co5300(): 0x63");
  boot_trace_mark("amoled: co5300 0x63");

  write_command(CMD_VENDOR_0x63, static_cast<uint8_t>(0xFF));

  debug_log_linef("[amoled] init_co5300(): WRDISBV=0");
  boot_trace_mark("amoled: co5300 WRDISBV=0");

  // Brightness starts at 0 here, same as the reference -- board_amoled164.cpp
  // raises it once init_lvgl() has a frame ready to show.
  write_command(CMD_WRDISBV, static_cast<uint8_t>(0x00));

  debug_log_linef("[amoled] init_co5300(): DISPON");
  boot_trace_mark("amoled: co5300 DISPON");

  write_command(CMD_DISPON);

  sleep_ms(10);

  debug_log_linef("[amoled] init_co5300(): done");
}

// ============================================================================
// Set LCD address window. x_start/y_start/x_end/y_end are PHYSICAL panel
// coordinates, end-exclusive (matching the reference's
// AMOLED_1IN64_SetWindows()).
// ============================================================================

void WaveshareRP2350AMOLED164::set_window(uint32_t x_start, uint32_t y_start, uint32_t x_end,
                                          uint32_t y_end) {
  x_start += kColumnPaddingPx;
  x_end += kColumnPaddingPx;

  {
    const uint8_t data[4] = {
        static_cast<uint8_t>(x_start >> 8),
        static_cast<uint8_t>(x_start & 0xFF),
        static_cast<uint8_t>((x_end - 1) >> 8),
        static_cast<uint8_t>((x_end - 1) & 0xFF),
    };

    write_command(CMD_CASET, data, sizeof(data));
  }

  {
    const uint8_t data[4] = {
        static_cast<uint8_t>(y_start >> 8),
        static_cast<uint8_t>(y_start & 0xFF),
        static_cast<uint8_t>((y_end - 1) >> 8),
        static_cast<uint8_t>((y_end - 1) & 0xFF),
    };

    write_command(CMD_RASET, data, sizeof(data));
  }
}

// ============================================================================
// Begin a RAM write. Deliberately leaves CS low -- start_pixel_transfer()'s
// DMA burst continues in this same CS-low window; on_dma_complete() raises
// CS once the burst has actually finished.
// ============================================================================

void WaveshareRP2350AMOLED164::begin_ram_write() {
  select();

  send_command_address(INTERFACE_PIXEL, CMD_RAMWR);
}

// ============================================================================
// One window part's pixels into a contiguous physical window -- the copy both draw paths
// share. The physical window itself comes from co5300::plan_windows().
// ============================================================================

size_t WaveshareRP2350AMOLED164::pack_part(Rotation rotation, const co5300::WindowPart &part,
                                           const co5300::InclusiveArea &area, const uint8_t *pixels,
                                           int32_t stride_bytes, uint8_t *dst) {
  const co5300::InclusiveArea &l = part.logical;
  const int32_t part_width = l.x2 - l.x1 + 1;
  const int32_t part_height = l.y2 - l.y1 + 1;
  const uint8_t *src = pixels + static_cast<size_t>(l.y1 - area.y1) * stride_bytes +
                       static_cast<size_t>(l.x1 - area.x1) * sizeof(uint16_t);
  const size_t row_bytes = static_cast<size_t>(part_width) * sizeof(uint16_t);

  if (rotation != Rotation::Portrait) {
    lv_draw_sw_rotate(
        src, dst, part_width, part_height, stride_bytes,
        (part.physical.x2 - part.physical.x1 + 1) * static_cast<int32_t>(sizeof(uint16_t)),
        to_lv_rotation(rotation), LV_COLOR_FORMAT_RGB565);
  } else if (static_cast<size_t>(stride_bytes) == row_bytes) {
    std::memcpy(dst, src, row_bytes * static_cast<size_t>(part_height));
  } else {
    for (int32_t row = 0; row < part_height; ++row) {
      std::memcpy(dst + static_cast<size_t>(row) * row_bytes,
                  src + static_cast<size_t>(row) * stride_bytes, row_bytes);
    }
  }
  return row_bytes * static_cast<size_t>(part_height);
}

// ============================================================================
// LVGL flush.
//
// area/pixel_data arrive in LVGL's LOGICAL coordinate space (already
// rotated, per rotation_ -- e.g. up to 456x280 for Landscape). When
// rotation_ != Portrait, both the area and the actual pixel content are
// transformed into the panel's fixed PHYSICAL (280x456 portrait) space
// before set_window()/start_pixel_transfer() ever see them -- see the
// header's class comment for why this can't be done in hardware here.
// ============================================================================

void WaveshareRP2350AMOLED164::flush(const lv_area_t *area, const uint8_t *pixel_data) {
  if (area == nullptr || pixel_data == nullptr) {
    return;
  }

  const int32_t width = lv_area_get_width(area);

  const int32_t height = lv_area_get_height(area);

  if (width <= 0 || height <= 0) {
    return;
  }

  const size_t byte_count =
      static_cast<size_t>(width) * static_cast<size_t>(height) * sizeof(uint16_t);

  // A strip never exceeds what LVGL was given (init_lvgl() caps it at BUFFER_SIZE); never
  // overrun a strip buffer if that ever changed.
  if (byte_count > BUFFER_SIZE) {
    return;
  }

  // No byte-swap pass: the CO5300 wants each RGB565 pixel big-endian and
  // LVGL's buffer holds them little-endian, but start_pixel_transfer()'s
  // 16-bit DMA into the 16-bit-autopull state machine sends each pixel
  // high byte first by construction -- see co5300::kAutopullBits
  // (co5300_pixel_ops.h). The CPU pass this replaced cost ~6.8 ms per
  // full landscape frame.

  // The CO5300 drops the first column of any window that crosses column
  // address 256 (co5300::kColumnAddressSplit), so plan_windows() cuts such a flush into two
  // windows, one on each side, and maps each to its physical panel window.
  const co5300::InclusiveArea logical = {area->x1, area->y1, area->x2, area->y2};
  const co5300::WindowPlan plan =
      co5300::plan_windows(rotation_, logical, WIDTH, HEIGHT, kSplitPhysicalColumn);

  const int32_t src_stride = lv_draw_buf_width_to_stride(width, LV_COLOR_FORMAT_RGB565);

  // Every strip is copied into one of two buffers so LVGL's is free on return. The target is
  // never the one a transfer is reading: they start one at a time, after the bus wait below.
  uint8_t *scratch = strip_buffers_[strips_.copy_target()];

  size_t byte_counts[2] = {0, 0};
  size_t offset = 0;
  for (int i = 0; i < plan.count; ++i) {
    byte_counts[i] =
        pack_part(rotation_, plan.parts[i], logical, pixel_data, src_stride, scratch + offset);
    offset += byte_counts[i];
  }
  const size_t first_byte_count = byte_counts[0];
  const size_t second_byte_count = byte_counts[1];

  // Waits for the previous strip's DMA (holds the bus until on_dma_complete()) and any core1
  // blit(). On a timeout a running transfer is aborted, so none outlives its strip buffer;
  // drawing over a stuck blit beats freezing LVGL.
  if (!acquire_bus(BusOwner::kLvgl, 5000)) {
    static bool logged_bus_timeout = false;
    if (!logged_bus_timeout) {
      debug_log_linef("[amoled] flush: bus lock timed out, drawing anyway");
      logged_bus_timeout = true;
    }
    if (dma_channel_is_busy(dma_channel_)) {
      dma_channel_abort(dma_channel_);
    }
    has_pending_transfer_ = false;
    strips_.finished();
    bus_owner_ = BusOwner::kLvgl;
  }

  if (second_byte_count != 0) {
    // Sent by on_dma_complete() once the first window is done, before the bus is released.
    pending_data_ = scratch + first_byte_count;
    pending_byte_count_ = second_byte_count;
    pending_area_ = plan.parts[1].physical;
    has_pending_transfer_ = true;
  }

  const co5300::InclusiveArea &first = plan.parts[0].physical;
  set_window(static_cast<uint32_t>(first.x1), static_cast<uint32_t>(first.y1),
             static_cast<uint32_t>(first.x2) + 1, static_cast<uint32_t>(first.y2) + 1);

  strips_.started();
  start_pixel_transfer(scratch, first_byte_count);
}

// ============================================================================
// Start a DMA pixel transfer straight into the PIO state machine's TX
// FIFO, 16-bit-wide (the vendor reference used 8-bit; see the transfer-size
// comment below for why 16 also removes the byte swap). The state machine
// itself is what turns this into the panel's 4-wire-parallel wire format.
// Does not wait for it to finish.
// ============================================================================

void WaveshareRP2350AMOLED164::start_pixel_transfer(const uint8_t *data, size_t byte_count) {
  begin_ram_write();

  dma_channel_config config = dma_channel_get_default_config(dma_channel_);

  // Halfwords, not bytes: the bus replicates a 16-bit write into both
  // halves of the TX FIFO word, and the state machine's 16-bit autopull
  // sends the top half MSB first -- each pixel high byte first, which is
  // the CO5300's order (see co5300::kAutopullBits). Needs a 2-byte-
  // aligned source (every render/rotate buffer is alignas(4)).
  channel_config_set_transfer_data_size(&config, DMA_SIZE_16);

  channel_config_set_read_increment(&config, true);

  channel_config_set_write_increment(&config, false);

  channel_config_set_dreq(&config, pio_get_dreq(pio_, state_machine_, true));

  dma_channel_configure(dma_channel_, &config, &pio_->txf[state_machine_], data,
                        byte_count / sizeof(uint16_t),  // transfer count is in halfwords
                        true);
}

void WaveshareRP2350AMOLED164::dma_irq_handler() {
  ++s_dma_irq_count;
  boot_trace_note_dma_irq();

  if (s_active_instance != nullptr) {
    s_active_instance->on_dma_complete();
  }
}

// ============================================================================
// DMA completion handling.
//
// DMA "transfer complete" means every byte has been written into the
// state machine's TX FIFO, NOT that the PIO program has actually finished
// clocking the last few out over the wire -- the same class of gap
// WaveshareRP2350LCD147::on_dma_complete() guards against with its own
// spi_is_busy() spin. deselect() waits for that, bounded: this runs INSIDE
// the DMA IRQ handler, and an unbounded spin here (the original version,
// before the bound) halted the whole system when it never finished -- a
// real-hardware report showed a frozen display and USB enumeration failing
// on the Systemcore, consistent with exactly this. On a real timeout the
// flush still completes, at worst with one glitched frame.
// ============================================================================

void WaveshareRP2350AMOLED164::on_dma_complete() {
  dma_hw->ints0 = 1u << dma_channel_;

  deselect();

  if (has_pending_transfer_) {
    has_pending_transfer_ = false;
    set_window(static_cast<uint32_t>(pending_area_.x1), static_cast<uint32_t>(pending_area_.y1),
               static_cast<uint32_t>(pending_area_.x2) + 1,
               static_cast<uint32_t>(pending_area_.y2) + 1);
    start_pixel_transfer(pending_data_, pending_byte_count_);
    return;
  }

  strips_.finished();
  release_bus();
}

// ============================================================================
// Cross-core panel ownership -- see the header's bus_owner_ comment. The
// spin lock only guards the owner field's read-modify-write (a few
// instructions with interrupts off); waiting happens outside it.
// ============================================================================

bool WaveshareRP2350AMOLED164::acquire_bus(BusOwner owner, uint32_t timeout_us) {
  const uint64_t deadline_us = time_us_64() + timeout_us;
  for (;;) {
    const uint32_t saved = spin_lock_blocking(bus_lock_);
    const bool free = bus_owner_ == BusOwner::kNone;
    if (free) {
      bus_owner_ = owner;
    }
    spin_unlock(bus_lock_, saved);
    if (free) {
      return true;
    }
    if (time_us_64() >= deadline_us) {
      return false;
    }
    tight_loop_contents();
  }
}

void WaveshareRP2350AMOLED164::release_bus() {
  const uint32_t saved = spin_lock_blocking(bus_lock_);
  bus_owner_ = BusOwner::kNone;
  spin_unlock(bus_lock_, saved);
}

// ============================================================================
// Direct blit -- see the header. Plans and packs its windows like flush() (plan_windows(),
// pack_part()),
// with a polled DMA channel instead of the IRQ-driven one.
// ============================================================================

void WaveshareRP2350AMOLED164::send_blit_window(const co5300::InclusiveArea &physical,
                                                const uint16_t *data, size_t pixel_count) {
  set_window(static_cast<uint32_t>(physical.x1), static_cast<uint32_t>(physical.y1),
             static_cast<uint32_t>(physical.x2) + 1, static_cast<uint32_t>(physical.y2) + 1);

  begin_ram_write();

  dma_channel_config config = dma_channel_get_default_config(blit_dma_channel_);
  channel_config_set_transfer_data_size(&config, DMA_SIZE_16);
  channel_config_set_read_increment(&config, true);
  channel_config_set_write_increment(&config, false);
  channel_config_set_dreq(&config, pio_get_dreq(pio_, state_machine_, true));
  dma_channel_configure(blit_dma_channel_, &config, &pio_->txf[state_machine_], data, pixel_count,
                        true);

  // About 130 us for a full BLIT_MAX_PIXELS burst at a 62.5-75 MHz SCLK;
  // the bound only matters if the state machine stops draining at all.
  const uint64_t deadline_us = time_us_64() + 20000;
  while (dma_channel_is_busy(blit_dma_channel_) && time_us_64() < deadline_us) {
    tight_loop_contents();
  }
  if (dma_channel_is_busy(blit_dma_channel_)) {
    dma_channel_abort(blit_dma_channel_);
  }

  deselect();
}

bool WaveshareRP2350AMOLED164::blit(const lv_area_t &area, const uint16_t *pixels,
                                    int32_t stride_px) {
  const int32_t width = lv_area_get_width(&area);
  const int32_t height = lv_area_get_height(&area);
  if (display_ == nullptr || pixels == nullptr || width <= 0 || height <= 0 ||
      static_cast<size_t>(width) * static_cast<size_t>(height) > BLIT_MAX_PIXELS) {
    return false;
  }
  // Inside the display as it is NOW. A frame core1 was drawing for the old
  // orientation can land outside the new one right after the board is turned
  // (a 436 px wide landscape page is wider than the 280 px portrait one), and an
  // off-panel window must never reach the controller.
  if (area.x1 < 0 || area.y1 < 0 || area.x2 >= lv_display_get_horizontal_resolution(display_) ||
      area.y2 >= lv_display_get_vertical_resolution(display_)) {
    return false;
  }

  // Read once: set_rotation() runs on core0 and may change it under us,
  // which at worst misplaces this one strip.
  const Rotation rotation = rotation_;
  const co5300::InclusiveArea logical = {area.x1, area.y1, area.x2, area.y2};
  const co5300::WindowPlan plan =
      co5300::plan_windows(rotation, logical, WIDTH, HEIGHT, kSplitPhysicalColumn);

  // Rotate (or copy) every part into the scratch buffer, back to back.
  const uint8_t *src = reinterpret_cast<const uint8_t *>(pixels);
  const int32_t stride_bytes = stride_px * static_cast<int32_t>(sizeof(uint16_t));
  uint16_t *dst = blit_scratch_;
  size_t pixel_counts[2] = {0, 0};
  for (int i = 0; i < plan.count; ++i) {
    pixel_counts[i] = pack_part(rotation, plan.parts[i], logical, src, stride_bytes,
                                reinterpret_cast<uint8_t *>(dst)) /
                      sizeof(uint16_t);
    dst += pixel_counts[i];
  }

  if (!acquire_bus(BusOwner::kBlit, 20000)) {
    return false;
  }
  send_blit_window(plan.parts[0].physical, blit_scratch_, pixel_counts[0]);
  if (plan.count == 2) {
    send_blit_window(plan.parts[1].physical, blit_scratch_ + pixel_counts[0], pixel_counts[1]);
  }
  release_bus();
  return true;
}

// ============================================================================
// LVGL flush callback.
// ============================================================================

void WaveshareRP2350AMOLED164::flush_callback(lv_display_t *display, const lv_area_t *area,
                                              uint8_t *pixel_data) {
  auto *driver = static_cast<WaveshareRP2350AMOLED164 *>(lv_display_get_user_data(display));

  if (driver == nullptr) {
    lv_display_flush_ready(display);

    return;
  }

  driver->flush(area, pixel_data);

  // flush() has copied the whole strip out of LVGL's buffer (the DMA transfer it started reads
  // a driver strip buffer), so LVGL may render the next strip into it while that drains.
  lv_display_flush_ready(display);
}

// ============================================================================
// Invalidated-area rounding -- see the header's comment.
// ============================================================================

void WaveshareRP2350AMOLED164::rounder_callback(lv_event_t *event) {
  auto *lv_area = static_cast<lv_area_t *>(lv_event_get_param(event));

  if (lv_area == nullptr) {
    return;
  }

  co5300::InclusiveArea area{
      lv_area->x1,
      lv_area->y1,
      lv_area->x2,
      lv_area->y2,
  };
  co5300::round_area_even(area);
  lv_area->x1 = area.x1;
  lv_area->y1 = area.y1;
  lv_area->x2 = area.x2;
  lv_area->y2 = area.y2;
}

lv_display_t *WaveshareRP2350AMOLED164::init_lvgl(void *buffer, size_t buffer_size) {
  if (buffer == nullptr || buffer_size == 0 || buffer_size > BUFFER_SIZE) {
    return nullptr;
  }

  display_ = lv_display_create(WIDTH, HEIGHT);

  if (display_ == nullptr) {
    return nullptr;
  }

  lv_display_set_user_data(display_, this);

  lv_display_set_color_format(display_, LV_COLOR_FORMAT_RGB565);

  lv_display_set_buffers(display_, buffer, nullptr, static_cast<uint32_t>(buffer_size),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);

  lv_display_set_flush_cb(display_, flush_callback);

  lv_display_add_event_cb(display_, rounder_callback, LV_EVENT_INVALIDATE_AREA, nullptr);

  return display_;
}

lv_display_t *WaveshareRP2350AMOLED164::lvgl_display() const {
  return display_;
}

WaveshareRP2350AMOLED164::Rotation WaveshareRP2350AMOLED164::rotation() const {
  return rotation_;
}

// ============================================================================
// Set rotation. See the header's doc comment -- callable any time after
// init_lvgl(). lv_display_set_rotation() resizes every screen/layer to
// the new logical resolution and fully invalidates, so the next
// lv_timer_handler() call redraws everything in the new orientation; no
// extra invalidation needed here.
// ============================================================================

void WaveshareRP2350AMOLED164::set_rotation(Rotation rotation) {
  rotation_ = rotation;

  if (display_ != nullptr) {
    lv_display_set_rotation(display_, to_lv_rotation(rotation_));
  }
}

lv_display_rotation_t WaveshareRP2350AMOLED164::to_lv_rotation(Rotation rotation) {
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
