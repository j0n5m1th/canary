#pragma once

// Skeleton of a board's BoardInfo (src/board/board_info_types.h): replace every TODO. constexpr
// data only, no Pico SDK or LVGL include, so host tests and tools read it too.

#include "board/board_info_types.h"

inline constexpr BoardInfo kBoardInfo = {
    // id: the directory name; lowercase letters and digits. It is the release board_target and
    // what the board's Status/Info topic reports.
    "TODO",
    // display_name: for people, e.g. the vendor's product name.
    "TODO vendor and product",
    // native_width, native_height: the panel as wired (portrait or landscape).
    0,
    0,
    // default_width, default_height: what pages see at boot; the native size, or turned a
    // quarter turn.
    0,
    0,
    // shape: kRect, kRoundedRect or kRound.
    DisplayShape::kRect,
    // bezel_clearance_px: how far content stays from the physical edge to clear rounded corners.
    // Measure it with the SafeAreaCalib page; say so here until you have. 8 changes nothing.
    8,
    // touch: kNone or kCapacitive.
    TouchKind::kNone,
    // rotation: kFixed, or kImu when canary_board_poll() turns the display at run time.
    RotationKind::kFixed,
    // supports_blit: canary_board_blit() draws to the panel (the camera view needs it).
    false,
    // manages_panel_power: burn-in shifting and dimming apply (an OLED).
    false,
    // has_sd: equals the CANARY_HAS_SD definition in board.cmake.
    false,
    // flash_bytes: equals CANARY_BOARD_FLASH_BYTES in board.cmake.
    4u * 1024u * 1024u,
};
