// Parsing of the /Canary/RenderOrientation topic value. The NT4 plumbing around it is
// test_render_orientation_feed; the mapping to a panel rotation is test_amoled164_mappings.
// BEHAVIOR: DISP-016 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "drivers/common/render_orientation.h"

#include <cstring>

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static int parse(const char *text) {
  return static_cast<int>(render_orientation::resolve(text, true));
}

static int as_int(RenderOrientation orientation) {
  return static_cast<int>(orientation);
}

static void test_each_valid_string_maps_to_its_orientation(void) {
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kDynamic), parse("dynamic"));
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kPortrait), parse("portrait"));
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kLandscape), parse("landscape"));
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kPortraitFlipped), parse("portrait-flipped"));
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kLandscapeFlipped), parse("landscape-flipped"));
}

static void test_a_missing_empty_or_unrecognized_value_is_dynamic(void) {
  const int dynamic = as_int(RenderOrientation::kDynamic);
  TEST_ASSERT_EQUAL_INT(dynamic, as_int(render_orientation::resolve(nullptr, false)));
  TEST_ASSERT_EQUAL_INT(dynamic, as_int(render_orientation::resolve("portrait", false)));
  TEST_ASSERT_EQUAL_INT(dynamic, as_int(render_orientation::resolve(nullptr, true)));
  TEST_ASSERT_EQUAL_INT(dynamic, parse(""));
  TEST_ASSERT_EQUAL_INT(dynamic, parse("sideways"));
  TEST_ASSERT_EQUAL_INT(dynamic, parse("portrait "));
  TEST_ASSERT_EQUAL_INT(dynamic, parse("portrait-"));
}

static void test_matching_is_case_sensitive(void) {
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kDynamic), parse("Portrait"));
  TEST_ASSERT_EQUAL_INT(as_int(RenderOrientation::kDynamic), parse("LANDSCAPE"));
}

static void test_the_read_buffer_fits_the_longest_valid_string(void) {
  TEST_ASSERT_TRUE(std::strlen("landscape-flipped") + 1 <= render_orientation::kMaxTextSize);
  TEST_ASSERT_TRUE(std::strlen("portrait-flipped") + 1 <= render_orientation::kMaxTextSize);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_each_valid_string_maps_to_its_orientation);
  RUN_TEST(test_a_missing_empty_or_unrecognized_value_is_dynamic);
  RUN_TEST(test_matching_is_case_sensitive);
  RUN_TEST(test_the_read_buffer_fits_the_longest_valid_string);
  return UNITY_END();
}
