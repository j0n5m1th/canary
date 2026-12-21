#pragma once

// Waveshare RP2350-LCD-1.47-A: see board_info_types.h.

#include "board/board_info_types.h"

inline constexpr BoardInfo kBoardInfo = {
    "lcd147",
    "Waveshare RP2350-LCD-1.47-A",
    172,
    320,
    320,
    172,
    DisplayShape::kRect,
    // Never measured; the AMOLED value, so the layout is unchanged.
    8,
    TouchKind::kNone,
    RotationKind::kFixed,
    false,
    false,
    false,
    4u * 1024u * 1024u,
};
