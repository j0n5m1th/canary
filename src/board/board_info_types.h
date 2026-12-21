#pragma once

// The shape of the per-board data in board_info.h; no SDK or LVGL include.

#include <cstdint>

enum class DisplayShape : uint8_t { kRect, kRoundedRect, kRound };
enum class TouchKind : uint8_t { kNone, kCapacitive };
// kImu: the render orientation changes at run time, driven from canary_board_poll().
enum class RotationKind : uint8_t { kFixed, kImu };

struct BoardInfo {
  const char *id;            // CMake / release id; the NT4 status topic reports it
  const char *display_name;  // for people
  int16_t native_width;      // the panel as wired
  int16_t native_height;
  int16_t default_width;  // what pages see at boot
  int16_t default_height;
  DisplayShape shape;
  uint8_t bezel_clearance_px;  // content distance from the physical edge that clears the corners
  TouchKind touch;
  RotationKind rotation;
  bool supports_blit;        // canary_board_blit() draws; the camera view needs it
  bool manages_panel_power;  // burn-in shifting and dimming apply
  bool has_sd;               // must equal the CANARY_HAS_SD build define
  uint32_t flash_bytes;      // must equal the flash size the image is linked for
};
