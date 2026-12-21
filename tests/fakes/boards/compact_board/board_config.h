#pragma once

// A small, rectangular, touchless, blit-less panel: the geometry of a 1.47-inch board (172x320
// native, 320x172 for the pages) as a host-test profile, so the compact layouts stay under test
// whatever real boards exist. Not under src/boards/: it is never built as firmware.

#include "board/board_info_types.h"

inline constexpr BoardInfo kBoardInfo = {
    "compact",
    "Compact 320x172 test profile",
    172,
    320,
    320,
    172,
    DisplayShape::kRect,
    8,
    TouchKind::kNone,
    RotationKind::kFixed,
    false,
    false,
    false,
    4u * 1024u * 1024u,
};
