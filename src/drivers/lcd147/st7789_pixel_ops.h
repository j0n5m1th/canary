#pragma once

// Pure, hardware-free helpers for ST7789-family LCD controllers (used by
// WaveshareRP2350LCD147, and reusable by any future ST7789-based driver
// added under src/drivers/). No SPI/GPIO/LVGL dependency, so these are
// unit-testable on the host -- see tests/drivers/lcd147/test_st7789_pixel_ops.cpp.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace st7789 {

enum class Rotation {
  Portrait,
  Landscape,
  PortraitFlipped,
  LandscapeFlipped,
};

// CASET always receives logical X and RASET always receives logical Y.
// Only the column-padding offset moves to Y when MADCTL exchanges axes.
struct AddressWindow {
  uint16_t caset_start;
  uint16_t caset_end;
  uint16_t raset_start;
  uint16_t raset_end;
};

inline AddressWindow logical_to_address_window(uint16_t x_start, uint16_t x_end, uint16_t y_start,
                                               uint16_t y_end, Rotation rotation,
                                               uint16_t column_padding) {
  AddressWindow window{x_start, x_end, y_start, y_end};
  if (rotation == Rotation::Landscape || rotation == Rotation::LandscapeFlipped) {
    window.raset_start = static_cast<uint16_t>(window.raset_start + column_padding);
    window.raset_end = static_cast<uint16_t>(window.raset_end + column_padding);
  } else {
    window.caset_start = static_cast<uint16_t>(window.caset_start + column_padding);
    window.caset_end = static_cast<uint16_t>(window.caset_end + column_padding);
  }
  return window;
}

// Swaps the byte order of every RGB565 pixel in data, in place --
// converting between the RP2350's native little-endian in-memory
// representation and the big-endian byte order the ST7789 expects on
// SPI (the operation is its own inverse either direction). byte_count is
// rounded down to a whole number of pixels if odd.
//
// Each pixel is moved through a uint16_t via memcpy rather than a
// reinterpret_cast, so this doesn't assume data is 2-byte aligned and
// doesn't rely on strict-aliasing behavior -- memcpy of a fixed 2-byte
// size is recognized and inlined to a plain load/store by both GCC and
// Clang, so this compiles down to the same code a raw pointer cast would
// have produced.
inline void swap_rgb565_bytes(uint8_t *data, size_t byte_count) {
  if (data == nullptr) {
    return;
  }

  byte_count &= ~static_cast<size_t>(1);

  for (size_t i = 0; i < byte_count; i += 2) {
    uint16_t pixel;
    std::memcpy(&pixel, data + i, sizeof(pixel));
    pixel = static_cast<uint16_t>((pixel << 8) | (pixel >> 8));
    std::memcpy(data + i, &pixel, sizeof(pixel));
  }
}

// Encodes the 4-byte big-endian [start_hi, start_lo, end_hi, end_lo]
// payload shared by ST7789's CASET (column address set) and RASET (row
// address set) commands.
inline void encode_address_window(uint16_t start, uint16_t end, uint8_t out[4]) {
  out[0] = static_cast<uint8_t>(start >> 8);
  out[1] = static_cast<uint8_t>(start & 0xFF);
  out[2] = static_cast<uint8_t>(end >> 8);
  out[3] = static_cast<uint8_t>(end & 0xFF);
}

}  // namespace st7789
