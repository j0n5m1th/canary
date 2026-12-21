// BEHAVIOR: DISP-004 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "drivers/common/imu_orientation.h"

extern "C" {
#include "unity.h"
}

void setUp() {}
void tearDown() {}

static void test_flat_face_up_is_unknown(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kUnknown),
                        static_cast<int>(classify_imu_orientation(10, -20, 4096)));
}

static void test_flat_face_down_is_unknown(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kUnknown),
                        static_cast<int>(classify_imu_orientation(-10, 20, -4096)));
}

static void test_positive_x_dominant_is_landscape(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kLandscape),
                        static_cast<int>(classify_imu_orientation(4096, 50, 30)));
}

static void test_negative_x_dominant_is_landscape_flipped(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kLandscapeFlipped),
                        static_cast<int>(classify_imu_orientation(-4096, -50, 30)));
}

static void test_positive_y_dominant_is_portrait(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kPortrait),
                        static_cast<int>(classify_imu_orientation(50, 4096, 30)));
}

static void test_negative_y_dominant_is_portrait_flipped(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kPortraitFlipped),
                        static_cast<int>(classify_imu_orientation(-50, -4096, -30)));
}

static void test_ambiguous_x_y_is_unknown(void) {
  // Equal-magnitude X/Y, neither dominant enough over the other.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kUnknown),
                        static_cast<int>(classify_imu_orientation(3000, 3000, 100)));
}

static void test_x_not_dominant_enough_over_y_is_unknown(void) {
  // ax=3000, ay=2500 -- ax > ay, but not by the required 3:2 margin.
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kUnknown),
                        static_cast<int>(classify_imu_orientation(3000, 2500, 100)));
}

static void test_all_axes_near_zero_is_unknown(void) {
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kUnknown),
                        static_cast<int>(classify_imu_orientation(0, 0, 0)));
}

// --- ImuOrientationSettler: the debounce between a reading and a commit ---

static int commit(ImuOrientationSettler &s, ImuOrientation o, uint32_t now_ms) {
  return static_cast<int>(s.feed(o, now_ms));
}
static const int kNothing = static_cast<int>(ImuOrientation::kUnknown);
static const int kLandscapeInt = static_cast<int>(ImuOrientation::kLandscape);

static void test_settler_commits_after_the_debounce(void) {
  ImuOrientationSettler s;
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kLandscape, 1000));
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kLandscape, 1499));
  TEST_ASSERT_EQUAL_INT(kLandscapeInt, commit(s, ImuOrientation::kLandscape, 1500));
}

static void test_settler_unknown_resets_the_wait(void) {
  ImuOrientationSettler s;
  commit(s, ImuOrientation::kLandscape, 1000);
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kUnknown, 1300));
  // The wait starts over from the next real reading.
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kLandscape, 1400));
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kLandscape, 1899));
  TEST_ASSERT_EQUAL_INT(kLandscapeInt, commit(s, ImuOrientation::kLandscape, 1900));
}

static void test_settler_changed_reading_restarts_the_wait(void) {
  ImuOrientationSettler s;
  commit(s, ImuOrientation::kLandscape, 1000);
  commit(s, ImuOrientation::kPortrait, 1400);
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kPortrait, 1899));
  TEST_ASSERT_EQUAL_INT(static_cast<int>(ImuOrientation::kPortrait),
                        commit(s, ImuOrientation::kPortrait, 1900));
}

static void test_settler_commits_nothing_while_pinned(void) {
  ImuOrientationSettler s;
  s.set_pinned(true);
  commit(s, ImuOrientation::kLandscape, 1000);
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kLandscape, 5000));
}

static void test_settler_returning_to_dynamic_restarts_the_wait(void) {
  ImuOrientationSettler s;
  s.set_pinned(true);
  commit(s, ImuOrientation::kLandscape, 1000);
  s.set_pinned(false);
  // A long-pending reading must not commit at once: it waits the full debounce again.
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kLandscape, 5000));
  TEST_ASSERT_EQUAL_INT(kNothing, commit(s, ImuOrientation::kLandscape, 5499));
  TEST_ASSERT_EQUAL_INT(kLandscapeInt, commit(s, ImuOrientation::kLandscape, 5500));
}

static void test_settler_keeps_committing_while_the_reading_holds(void) {
  ImuOrientationSettler s;
  commit(s, ImuOrientation::kLandscape, 0);
  TEST_ASSERT_EQUAL_INT(kLandscapeInt, commit(s, ImuOrientation::kLandscape, 600));
  TEST_ASSERT_EQUAL_INT(kLandscapeInt, commit(s, ImuOrientation::kLandscape, 800));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_settler_commits_after_the_debounce);
  RUN_TEST(test_settler_unknown_resets_the_wait);
  RUN_TEST(test_settler_changed_reading_restarts_the_wait);
  RUN_TEST(test_settler_commits_nothing_while_pinned);
  RUN_TEST(test_settler_returning_to_dynamic_restarts_the_wait);
  RUN_TEST(test_settler_keeps_committing_while_the_reading_holds);
  RUN_TEST(test_flat_face_up_is_unknown);
  RUN_TEST(test_flat_face_down_is_unknown);
  RUN_TEST(test_positive_x_dominant_is_landscape);
  RUN_TEST(test_negative_x_dominant_is_landscape_flipped);
  RUN_TEST(test_positive_y_dominant_is_portrait);
  RUN_TEST(test_negative_y_dominant_is_portrait_flipped);
  RUN_TEST(test_ambiguous_x_y_is_unknown);
  RUN_TEST(test_x_not_dominant_enough_over_y_is_unknown);
  RUN_TEST(test_all_axes_near_zero_is_unknown);
  return UNITY_END();
}
