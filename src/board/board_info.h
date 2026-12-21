#pragma once

// What the shared code may know about the board it runs on, as constexpr data: ask
// canary_board_info() instead of testing a board macro or hardcoding a panel size. No SDK or LVGL
// include, so host tests and tools read the same numbers the firmware does. The data is the
// board's own board_config.h (src/boards/<id>/), found because every target that includes this header
// has that directory on its include path.

#include "board/board_info_types.h"
#include "board_config.h"

inline constexpr const BoardInfo &canary_board_info() {
  return kBoardInfo;
}
