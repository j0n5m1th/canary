#pragma once

#include <cstdint>

#include "board/board_info.h"
#include "drivers/common/display_pixel_shift.h"

// The panel safe-area margin shared by the page manager, the System menu, the
// diagnostics exit button and the picker overlay.

// The distance (px) content must keep from the panel's true physical edge to
// clear its rounded corners, per board (board_info.h's bezel_clearance_px). The AMOLED164's
// 8 is confirmed against real hardware via the "SafeAreaCalib" built-in page
// (pages/page_registry.cpp / widgets/lv_safe_area_calibration.h): at this value, each green
// bracket's corner point lands right where the bezel's rounded curve begins, so it is close to
// the tightest value that still clears the corner. Re-check with that page after any change,
// or on a different physical unit.
inline constexpr int32_t kPageBezelClearancePx = canary_board_info().bezel_clearance_px;

// Uniform margin (px) kept clear between the panel's true physical edges and
// every page's grid content -- see mounted_page.cpp's mount(), which applies
// this as the page container's own lv_obj_set_style_pad_all().
//
// It is the bezel clearance plus the burn-in pixel shift's amplitude
// (drivers/common/display_pixel_shift.h): the page is nudged that far in any
// direction over time, so at rest it sits that much further in, and at the
// extreme of the shift it is exactly BEZEL_CLEARANCE from the edge, never
// closer. (tests/pages/test_page_activation_memory.cpp checks this on every
// built-in page, in both orientations, at every step of the shift.) This is
// built from the board's own clearance -- see lv_theme_canary.h's card_style() comment on how
// little vertical slack a 172 px tall panel has to spend on top of this before its own
// single-line cards start crowding each other.
#define PAGE_MANAGER_SAFE_AREA_INSET_PX (kPageBezelClearancePx + kPixelShiftAmplitudePx)
