#include "board_amoled164_mappings.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_each_orientation_maps_to_its_rotation(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(WaveshareRP2350AMOLED164Rotation::Landscape),
                        static_cast<int>(amoled164_display_rotation(ImuOrientation::kLandscape)));
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(WaveshareRP2350AMOLED164Rotation::LandscapeFlipped),
      static_cast<int>(amoled164_display_rotation(ImuOrientation::kLandscapeFlipped)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(WaveshareRP2350AMOLED164Rotation::Portrait),
                        static_cast<int>(amoled164_display_rotation(ImuOrientation::kPortrait)));
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(WaveshareRP2350AMOLED164Rotation::PortraitFlipped),
      static_cast<int>(amoled164_display_rotation(ImuOrientation::kPortraitFlipped)));
}

static void test_unknown_and_invalid_orientation_fall_back_to_landscape(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(WaveshareRP2350AMOLED164Rotation::Landscape),
                        static_cast<int>(amoled164_display_rotation(ImuOrientation::kUnknown)));
  TEST_ASSERT_EQUAL_INT(
      static_cast<int>(WaveshareRP2350AMOLED164Rotation::Landscape),
      static_cast<int>(amoled164_display_rotation(static_cast<ImuOrientation>(-1))));
}

// BEHAVIOR: DISP-017
static void test_each_override_pins_its_rotation_and_dynamic_pins_none(void) {
  using Rotation = WaveshareRP2350AMOLED164Rotation;
  Rotation rotation = Rotation::Landscape;

  TEST_ASSERT_TRUE(amoled164_override_rotation(RenderOrientation::kPortrait, rotation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Rotation::Portrait), static_cast<int>(rotation));
  TEST_ASSERT_TRUE(amoled164_override_rotation(RenderOrientation::kLandscape, rotation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Rotation::Landscape), static_cast<int>(rotation));
  TEST_ASSERT_TRUE(amoled164_override_rotation(RenderOrientation::kPortraitFlipped, rotation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Rotation::PortraitFlipped), static_cast<int>(rotation));
  TEST_ASSERT_TRUE(amoled164_override_rotation(RenderOrientation::kLandscapeFlipped, rotation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Rotation::LandscapeFlipped), static_cast<int>(rotation));

  // Dynamic (and anything unrecognized) is "no override" and leaves `rotation` alone.
  rotation = Rotation::PortraitFlipped;
  TEST_ASSERT_FALSE(amoled164_override_rotation(RenderOrientation::kDynamic, rotation));
  TEST_ASSERT_FALSE(amoled164_override_rotation(static_cast<RenderOrientation>(-1), rotation));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(Rotation::PortraitFlipped), static_cast<int>(rotation));
}

// BEHAVIOR: DISP-017
static void test_override_strings_are_the_rotation_names(void) {
  using Rotation = WaveshareRP2350AMOLED164Rotation;
  const char *const kStrings[] = {"portrait", "landscape", "portrait-flipped", "landscape-flipped"};
  for (const char *text : kStrings) {
    Rotation rotation = Rotation::Landscape;
    TEST_ASSERT_TRUE(
        amoled164_override_rotation(render_orientation::resolve(text, true), rotation));
    TEST_ASSERT_EQUAL_STRING(text, amoled164_rotation_name(rotation));
  }
}

static void test_rotation_names_and_invalid_rotation(void) {
  TEST_ASSERT_EQUAL_STRING("portrait",
                           amoled164_rotation_name(WaveshareRP2350AMOLED164Rotation::Portrait));
  TEST_ASSERT_EQUAL_STRING("landscape",
                           amoled164_rotation_name(WaveshareRP2350AMOLED164Rotation::Landscape));
  TEST_ASSERT_EQUAL_STRING(
      "portrait-flipped",
      amoled164_rotation_name(WaveshareRP2350AMOLED164Rotation::PortraitFlipped));
  TEST_ASSERT_EQUAL_STRING(
      "landscape-flipped",
      amoled164_rotation_name(WaveshareRP2350AMOLED164Rotation::LandscapeFlipped));
  TEST_ASSERT_EQUAL_STRING(
      "unknown", amoled164_rotation_name(static_cast<WaveshareRP2350AMOLED164Rotation>(-1)));
}

static void test_each_touch_gesture_maps_to_board_gesture(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardGesture::kNone),
                        static_cast<int>(amoled164_board_gesture(TouchGesture::kNone)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardGesture::kTap),
                        static_cast<int>(amoled164_board_gesture(TouchGesture::kTap)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardGesture::kSwipeLeft),
                        static_cast<int>(amoled164_board_gesture(TouchGesture::kSwipeLeft)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardGesture::kSwipeRight),
                        static_cast<int>(amoled164_board_gesture(TouchGesture::kSwipeRight)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardGesture::kSwipeUp),
                        static_cast<int>(amoled164_board_gesture(TouchGesture::kSwipeUp)));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardGesture::kSwipeDown),
                        static_cast<int>(amoled164_board_gesture(TouchGesture::kSwipeDown)));
}

static void test_invalid_touch_gesture_maps_to_none(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(BoardGesture::kNone),
                        static_cast<int>(amoled164_board_gesture(static_cast<TouchGesture>(-1))));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_each_orientation_maps_to_its_rotation);
  RUN_TEST(test_unknown_and_invalid_orientation_fall_back_to_landscape);
  RUN_TEST(test_each_override_pins_its_rotation_and_dynamic_pins_none);
  RUN_TEST(test_override_strings_are_the_rotation_names);
  RUN_TEST(test_rotation_names_and_invalid_rotation);
  RUN_TEST(test_each_touch_gesture_maps_to_board_gesture);
  RUN_TEST(test_invalid_touch_gesture_maps_to_none);
  return UNITY_END();
}
