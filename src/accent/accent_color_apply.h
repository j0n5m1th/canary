#pragma once

#include <cstdint>

// Applies an accent color to the live theme and refreshes all styled
// objects and pages. Intended to be called by the NT4 feed when the
// /Canary/AccentColor topic value changes (or becomes present/absent).
//
// SRAM-resident: called from the main loop via the feed.
void accent_color_apply(uint32_t rgb);  // 0xRRGGBB
