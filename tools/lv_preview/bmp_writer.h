#pragma once

// Writes an RGB565 pixel buffer out as an uncompressed 24-bit BMP file.
// Pure, host-only, no LVGL dependency -- just a way to look at whatever a
// headless LVGL render produced without needing a live display.

#include <cstdint>
#include <cstdio>
#include <vector>

namespace preview {

inline void rgb565_to_rgb888(uint16_t pixel, uint8_t &r, uint8_t &g, uint8_t &b) {
  const uint8_t r5 = static_cast<uint8_t>((pixel >> 11) & 0x1F);
  const uint8_t g6 = static_cast<uint8_t>((pixel >> 5) & 0x3F);
  const uint8_t b5 = static_cast<uint8_t>(pixel & 0x1F);

  // Replicate the top bits into the low bits so 0x1F/0x3F map to a full
  // 0xFF instead of leaving the 8-bit channel a little short of white.
  r = static_cast<uint8_t>((r5 << 3) | (r5 >> 2));
  g = static_cast<uint8_t>((g6 << 2) | (g6 >> 4));
  b = static_cast<uint8_t>((b5 << 3) | (b5 >> 2));
}

// pixels is width*height uint16_t RGB565 values, row-major, top-to-bottom
// (LVGL's usual buffer layout). Returns false if the file couldn't be
// opened for writing.
inline bool write_rgb565_bmp(const char *path, const uint16_t *pixels, int32_t width,
                             int32_t height) {
  const int32_t row_bytes = width * 3;
  const int32_t row_padding = (4 - (row_bytes % 4)) % 4;
  const int32_t padded_row_bytes = row_bytes + row_padding;
  const uint32_t pixel_data_size =
      static_cast<uint32_t>(padded_row_bytes) * static_cast<uint32_t>(height);
  const uint32_t pixel_data_offset = 14 + 40;
  const uint32_t file_size = pixel_data_offset + pixel_data_size;

  FILE *f = std::fopen(path, "wb");
  if (f == nullptr) {
    return false;
  }

  auto put_u16 = [](uint8_t *out, uint16_t v) {
    out[0] = static_cast<uint8_t>(v);
    out[1] = static_cast<uint8_t>(v >> 8);
  };
  auto put_u32 = [](uint8_t *out, uint32_t v) {
    out[0] = static_cast<uint8_t>(v);
    out[1] = static_cast<uint8_t>(v >> 8);
    out[2] = static_cast<uint8_t>(v >> 16);
    out[3] = static_cast<uint8_t>(v >> 24);
  };

  // BITMAPFILEHEADER (14 bytes).
  uint8_t file_header[14] = {'B', 'M'};
  put_u32(file_header + 2, file_size);
  put_u32(file_header + 6, 0);  // reserved
  put_u32(file_header + 10, pixel_data_offset);
  std::fwrite(file_header, 1, sizeof(file_header), f);

  // BITMAPINFOHEADER (40 bytes). A positive height means bottom-up row
  // order, which is what we write below.
  uint8_t info_header[40] = {0};
  put_u32(info_header + 0, 40);
  put_u32(info_header + 4, static_cast<uint32_t>(width));
  put_u32(info_header + 8, static_cast<uint32_t>(height));
  put_u16(info_header + 12, 1);   // color planes
  put_u16(info_header + 14, 24);  // bits per pixel
  put_u32(info_header + 16, 0);   // BI_RGB, uncompressed
  put_u32(info_header + 20, pixel_data_size);
  std::fwrite(info_header, 1, sizeof(info_header), f);

  // Pixel data, bottom-up, each row padded to a 4-byte boundary, BGR
  // byte order (BMP, not RGB).
  std::vector<uint8_t> row(static_cast<size_t>(padded_row_bytes), 0);
  for (int32_t y = height - 1; y >= 0; --y) {
    for (int32_t x = 0; x < width; ++x) {
      uint8_t r, g, b;
      rgb565_to_rgb888(
          pixels[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)], r,
          g, b);
      row[static_cast<size_t>(x) * 3 + 0] = b;
      row[static_cast<size_t>(x) * 3 + 1] = g;
      row[static_cast<size_t>(x) * 3 + 2] = r;
    }
    std::fwrite(row.data(), 1, row.size(), f);
  }

  std::fclose(f);
  return true;
}

}  // namespace preview
