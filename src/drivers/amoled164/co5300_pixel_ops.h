#pragma once

// Pure, hardware-free helpers for the CO5300 AMOLED driver IC (used by
// WaveshareRP2350AMOLED164). No PIO/DMA/GPIO/LVGL dependency, so this is
// unit-testable on the host -- see tests/drivers/amoled164/test_co5300_pixel_ops.cpp,
// which also models the PIO program (amoled_qspi.pio) to check the wire
// format these produce.

#include <cstddef>
#include <cstdint>

#include "compiler_attrs.h"
#include "waveshare_rp2350_amoled_164_rotation.h"

namespace co5300 {

// An inclusive rectangle in the logical coordinates LVGL gives the
// AMOLED driver's invalidation callback.
struct InclusiveArea {
  int32_t x1;
  int32_t y1;
  int32_t x2;
  int32_t y2;
};

// The CO5300 requires both the starting coordinate and the span of each
// address window to be even. Match the driver's invalidate-area rounding:
// lower each start to an even coordinate, then round the resulting span up.
inline void round_area_even(InclusiveArea &area) {
  area.x1 &= ~1;
  area.y1 &= ~1;

  const int32_t width = (area.x2 - area.x1 + 2) & ~1;
  const int32_t height = (area.y2 - area.y1 + 2) & ~1;

  area.x2 = area.x1 + width - 1;
  area.y2 = area.y1 + height - 1;
}

// The qspi_4wire_data state machine's autopull threshold (amoled_qspi.pio's
// qspi_4wire_data_program_init() -- keep the two in sync). It shifts LEFT
// (MSB first), 4 bits per `out`, so each FIFO word contributes its top
// kAutopullBits bits to the wire and the rest are discarded.
//
// 16, not the vendor reference's 8, so the pixel burst can be a 16-bit DMA:
// a halfword write to the TX FIFO is replicated into both halves of the
// 32-bit word, so the top 16 bits are the RGB565 pixel itself and it goes
// out high byte first -- exactly the big-endian order the CO5300 expects.
// With the reference's 8-bit DMA, LVGL's little-endian pixels had to be
// byte-swapped in a separate CPU pass over every flushed pixel (~6.8 ms per
// full landscape frame on the board) -- the vendor SDK hid that by having
// LVGL 8 render pre-swapped (LV_COLOR_16_SWAP), which LVGL 9 removed. It
// also halves the number of DMA transfers.
constexpr unsigned kAutopullBits = 16;

// Number of FIFO words pack_command_byte() produces per byte.
constexpr size_t kWordsPerCommandByte = 2;

// Packs one command/address/parameter byte into the FIFO words that send it
// "1-wire-style" over the 4-wire state machine, MSB first on DIO0 alone:
// each pair of bits becomes one 8-bit unit of two nibbles (0b000h, 0b000l),
// the pair's higher bit clocked out first, and the byte's top pair goes out
// first (units[0] = bits 7/6, ..., units[3] = bits 1/0). This is
// the vendor reference's QSPI_CMD_Write()/QSPI_DATA_Write() encoding
// (reverse-engineered, no datasheet to check it against -- see
// amoled_qspi.pio's header comment), which put ONE unit per FIFO word at an
// 8-bit autopull threshold. At kAutopullBits = 16 two units share a word,
// top unit first, which produces the identical nibble sequence on the wire
// (the model test checks this).
inline void pack_command_byte(uint8_t value, uint32_t out[kWordsPerCommandByte]) {
  uint8_t units[4];
  for (int i = 0; i < 4; ++i) {
    const uint8_t bit_lo = (value & (1u << (2 * i))) ? 1 : 0;
    const uint8_t bit_hi = (value & (1u << (2 * i + 1))) ? 1 : 0;
    units[3 - i] = static_cast<uint8_t>(bit_lo | (bit_hi << 4));
  }
  out[0] = (static_cast<uint32_t>(units[0]) << 24) | (static_cast<uint32_t>(units[1]) << 16);
  out[1] = (static_cast<uint32_t>(units[2]) << 24) | (static_cast<uint32_t>(units[3]) << 16);
}

// The CO5300 drops the FIRST column of any RAM-write window whose column
// range crosses column address 256 (start below it, end at or above it --
// i.e. the column address's high byte changes inside the window). Found on
// the AMOLED board: a one-pixel line of stale content along the edge of
// such a window -- in landscape a full-width horizontal line at the top of
// whichever LVGL strip straddled it. Windows entirely on one
// side of it are written correctly, so the driver splits any window that
// straddles it into two.
constexpr int32_t kColumnAddressSplit = 256;

// Where to split a flush so that no part straddles kColumnAddressSplit.
// lo/hi are the flush's logical coordinates (inclusive) along whichever
// axis maps to panel columns (logical x in portrait, logical y in
// landscape); `reversed` is true when that mapping runs backwards
// (column = panel_width - 1 - coordinate: portrait-flipped and landscape-
// flipped). split_column is kColumnAddressSplit minus the panel's column
// padding, i.e. the physical column whose address is 256. Returns the first
// logical coordinate of the second part, or -1 when no split is needed.
inline int32_t column_split_coordinate(int32_t lo, int32_t hi, bool reversed, int32_t panel_width,
                                       int32_t split_column) {
  const int32_t split = reversed ? panel_width - split_column : split_column;
  return (split > lo && split <= hi) ? split : -1;
}

// One RAM-write window of a flush: the logical sub-rectangle it carries and the physical panel
// window those pixels land in (the panel is natively portrait).
struct WindowPart {
  InclusiveArea logical;
  InclusiveArea physical;
};

// The one or two windows a logical area is sent as. Both the LVGL flush and the camera blit
// build one with plan_windows(), so the rotation maths and the column-256 split live here.
struct WindowPlan {
  WindowPart parts[2];
  int count;
};

// Cuts `area` (logical, inclusive) at the column-256 split (column_split_coordinate()) and maps
// each part to its physical window for `rotation`, on a panel_width x panel_height (native
// portrait) panel. The physical window equals lv_display_rotate_area()'s: Landscape is LVGL's
// 90, PortraitFlipped its 180, LandscapeFlipped its 270 (tested against a real lv_display_t).
// Panel columns run along logical x in portrait and logical y in landscape, backwards in the
// flipped holds. Allocation-free; header-only but out of line, so the driver (the only includer)
// keeps one copy in SRAM.
CANARY_NOINLINE inline WindowPlan plan_windows(WaveshareRP2350AMOLED164Rotation rotation,
                                               const InclusiveArea &area, int32_t panel_width,
                                               int32_t panel_height, int32_t split_column) {
  using Rotation = WaveshareRP2350AMOLED164Rotation;
  const bool along_y = rotation == Rotation::Landscape || rotation == Rotation::LandscapeFlipped;
  const bool reversed =
      rotation == Rotation::PortraitFlipped || rotation == Rotation::LandscapeFlipped;
  const int32_t split =
      column_split_coordinate(along_y ? area.y1 : area.x1, along_y ? area.y2 : area.x2, reversed,
                              panel_width, split_column);

  WindowPlan plan;
  plan.count = split < 0 ? 1 : 2;
  plan.parts[0].logical = area;
  plan.parts[1].logical = area;
  if (split >= 0) {
    (along_y ? plan.parts[0].logical.y2 : plan.parts[0].logical.x2) = split - 1;
    (along_y ? plan.parts[1].logical.y1 : plan.parts[1].logical.x1) = split;
  }

  for (int i = 0; i < plan.count; ++i) {
    const InclusiveArea &l = plan.parts[i].logical;
    InclusiveArea &p = plan.parts[i].physical;
    switch (rotation) {
      case Rotation::Portrait:
        p = l;
        break;
      case Rotation::Landscape:
        p = {l.y1, panel_height - 1 - l.x2, l.y2, panel_height - 1 - l.x1};
        break;
      case Rotation::PortraitFlipped:
        p = {panel_width - 1 - l.x2, panel_height - 1 - l.y2, panel_width - 1 - l.x1,
             panel_height - 1 - l.y1};
        break;
      case Rotation::LandscapeFlipped:
        p = {panel_width - 1 - l.y2, l.x1, panel_width - 1 - l.y1, l.x2};
        break;
    }
  }
  return plan;
}

// Which of the driver's two strip buffers the next flush copies into. Every flush copies its
// strip out of LVGL's single render buffer into one of these, starts DMA from it and gives the
// render buffer back at once, so the buffer being copied into must never be the one a DMA
// transfer is still reading. started() flips to the other buffer, finished() runs when the
// whole flush (both windows of a split one) has left the panel, and the flush waits for the
// previous finished() before it starts the next transfer: at most one buffer is ever in flight.
class StripBufferPair {
public:
  static constexpr int kNone = -1;

  // The buffer the next flush may write: never the one in flight.
  int copy_target() const {
    return next_;
  }

  // The buffer a transfer is reading now, or kNone.
  int in_flight() const {
    return in_flight_;
  }

  // A transfer from copy_target() has been started.
  void started() {
    in_flight_ = next_;
    next_ ^= 1;
  }

  // The transfer in flight (and its second window, if any) has completed or been aborted.
  void finished() {
    in_flight_ = kNone;
  }

private:
  volatile int in_flight_ = kNone;
  int next_ = 0;
};

}  // namespace co5300
