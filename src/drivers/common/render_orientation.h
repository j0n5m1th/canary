#pragma once

#include <cstddef>
#include <cstring>

// The value of NT4's /Canary/RenderOrientation topic: which way the screen
// is drawn. Dynamic (the default) follows the IMU; the others pin it. Pure
// parsing only, so it is host-tested; see orientation/render_orientation_feed.h
// for the NT4 plumbing and src/boards/amoled164/board_amoled164_mappings.h for the mapping to
// the panel's rotation.
//
// Kept independent of any board's rotation type so board/board.h stays
// board-neutral.
enum class RenderOrientation {
  kDynamic,
  kPortrait,
  kLandscape,
  kPortraitFlipped,
  kLandscapeFlipped,
};

namespace render_orientation {

// The accepted topic strings. They are the same strings
// amoled164_rotation_name() returns for the pinned values.
constexpr const char *kDynamicText = "dynamic";
constexpr const char *kPortraitText = "portrait";
constexpr const char *kLandscapeText = "landscape";
constexpr const char *kPortraitFlippedText = "portrait-flipped";
constexpr const char *kLandscapeFlippedText = "landscape-flipped";

// The longest accepted string plus its NUL ("landscape-flipped"), for the
// caller's read buffer. A longer value is not valid anyway.
constexpr size_t kMaxTextSize = 18;

// Matching is exact and case-sensitive. A missing, empty or unrecognized
// value is Dynamic, the same rule as the accent color.
inline RenderOrientation resolve(const char *text, bool have) {
  if (!have || text == nullptr) {
    return RenderOrientation::kDynamic;
  }
  if (std::strcmp(text, kPortraitText) == 0) {
    return RenderOrientation::kPortrait;
  }
  if (std::strcmp(text, kLandscapeText) == 0) {
    return RenderOrientation::kLandscape;
  }
  if (std::strcmp(text, kPortraitFlippedText) == 0) {
    return RenderOrientation::kPortraitFlipped;
  }
  if (std::strcmp(text, kLandscapeFlippedText) == 0) {
    return RenderOrientation::kLandscapeFlipped;
  }
  return RenderOrientation::kDynamic;
}

}  // namespace render_orientation
