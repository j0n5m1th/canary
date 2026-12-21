#pragma once

// Waveshare RP2350-Touch-AMOLED-1.64: see board_info_types.h.

#include "board/board_info_types.h"

inline constexpr BoardInfo kBoardInfo = {
    "amoled164",
    "Waveshare RP2350-Touch-AMOLED-1.64",
    280,
    456,
    456,
    280,
    DisplayShape::kRoundedRect,
    // Measured on hardware with the SafeAreaCalib page.
    8,
    TouchKind::kCapacitive,
    RotationKind::kImu,
    true,
    true,
    true,
    16u * 1024u * 1024u,
};
