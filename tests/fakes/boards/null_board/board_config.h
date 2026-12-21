#pragma once

// The host-only null board: a panel with nothing on it. Not under src/boards/, so no build, release or
// script ever treats it as a board; tests/board/test_null_board_interface.cpp builds it.

#include "board/board_info_types.h"

inline constexpr BoardInfo kBoardInfo = {
    "null",
    "Null board (host tests)",
    320,
    240,
    320,
    240,
    DisplayShape::kRect,
    0,
    TouchKind::kNone,
    RotationKind::kFixed,
    false,
    false,
    false,
    4u * 1024u * 1024u,
};
