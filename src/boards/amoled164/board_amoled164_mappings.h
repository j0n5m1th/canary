#pragma once

#include "drivers/amoled164/waveshare_rp2350_amoled_164_rotation.h"
#include "drivers/common/board_gesture.h"
#include "drivers/common/imu_orientation.h"
#include "drivers/common/render_orientation.h"
#include "drivers/common/touch_gesture.h"

// These switches omit default cases so newly added enum values remain
// diagnosable; the trailing returns preserve the existing invalid-value
// fallbacks at runtime.

// Maps the IMU's orientation classification to the AMOLED164's software
// rotation. Unknown or unrecognized values preserve the board's landscape
// fallback.
constexpr WaveshareRP2350AMOLED164Rotation amoled164_display_rotation(ImuOrientation orientation) {
  switch (orientation) {
    case ImuOrientation::kUnknown:
      break;
    case ImuOrientation::kLandscape:
      return WaveshareRP2350AMOLED164Rotation::Landscape;
    case ImuOrientation::kLandscapeFlipped:
      return WaveshareRP2350AMOLED164Rotation::LandscapeFlipped;
    case ImuOrientation::kPortrait:
      return WaveshareRP2350AMOLED164Rotation::Portrait;
    case ImuOrientation::kPortraitFlipped:
      return WaveshareRP2350AMOLED164Rotation::PortraitFlipped;
  }
  return WaveshareRP2350AMOLED164Rotation::Landscape;
}

// Maps a /Canary/RenderOrientation override to the rotation it pins. Returns
// false for kDynamic (no override: the IMU decides) and leaves `out` untouched.
constexpr bool amoled164_override_rotation(RenderOrientation orientation,
                                           WaveshareRP2350AMOLED164Rotation &out) {
  switch (orientation) {
    case RenderOrientation::kDynamic:
      break;
    case RenderOrientation::kPortrait:
      out = WaveshareRP2350AMOLED164Rotation::Portrait;
      return true;
    case RenderOrientation::kLandscape:
      out = WaveshareRP2350AMOLED164Rotation::Landscape;
      return true;
    case RenderOrientation::kPortraitFlipped:
      out = WaveshareRP2350AMOLED164Rotation::PortraitFlipped;
      return true;
    case RenderOrientation::kLandscapeFlipped:
      out = WaveshareRP2350AMOLED164Rotation::LandscapeFlipped;
      return true;
  }
  return false;
}

// Human-readable rotation names for board status and log messages.
constexpr const char *amoled164_rotation_name(WaveshareRP2350AMOLED164Rotation rotation) {
  switch (rotation) {
    case WaveshareRP2350AMOLED164Rotation::Portrait:
      return "portrait";
    case WaveshareRP2350AMOLED164Rotation::Landscape:
      return "landscape";
    case WaveshareRP2350AMOLED164Rotation::PortraitFlipped:
      return "portrait-flipped";
    case WaveshareRP2350AMOLED164Rotation::LandscapeFlipped:
      return "landscape-flipped";
  }
  return "unknown";
}

// Converts the FT3168 driver's gesture classification to the board API's
// gesture type. Unrecognized values retain the board API's no-gesture
// fallback.
constexpr BoardGesture amoled164_board_gesture(TouchGesture gesture) {
  switch (gesture) {
    case TouchGesture::kNone:
      return BoardGesture::kNone;
    case TouchGesture::kTap:
      return BoardGesture::kTap;
    case TouchGesture::kLongPress:
      return BoardGesture::kLongPress;
    case TouchGesture::kSwipeLeft:
      return BoardGesture::kSwipeLeft;
    case TouchGesture::kSwipeRight:
      return BoardGesture::kSwipeRight;
    case TouchGesture::kSwipeUp:
      return BoardGesture::kSwipeUp;
    case TouchGesture::kSwipeDown:
      return BoardGesture::kSwipeDown;
  }
  return BoardGesture::kNone;
}
