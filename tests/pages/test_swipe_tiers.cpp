// BEHAVIOR: PAGE-008, PAGE-056 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "pages/swipe_tiers.h"

#include <cstring>
#include <initializer_list>

extern "C" {
#include "unity.h"
}

// Spelled out for the hidden pages of these fixtures (PageDescriptor::hidden).
constexpr bool kHidden = true;

namespace {

const PageDescriptor kPages[] = {
    {"diagnostics", 8, 4, nullptr, 0, 0, 0, nullptr, kHidden},
    {"FMS", 8, 4, nullptr, 0},
    {"Swerve", 8, 4, nullptr, 0},
    {"Extra", 8, 4, nullptr, 0},
};
const PageDescriptor kOnlyDiagnostics[] = {
    {"diagnostics", 8, 4, nullptr, 0, 0, 0, nullptr, kHidden}};

// The one page every tier is left remembering by setUp(): it is in no fixture, so a tier is entered
// at its first page until a test remembers something else.
const PageDescriptor kNeutral[] = {{"~", 8, 4, nullptr, 0}};

bool key_eq(const char *a, const char *b) {
  return a != nullptr && b != nullptr && std::strcmp(a, b) == 0;
}

template <size_t N>
void set_tier(size_t tier, const PageDescriptor (&pages)[N]) {
  swipe_tiers_set(tier, pages, N);
}

void clear_tier(size_t tier) {
  swipe_tiers_set(tier, nullptr, 0);
}

}  // namespace

void setUp() {
  swipe_tiers_set_excluded(0);
  for (size_t tier = 0; tier < kSwipeTierCount; ++tier) {
    set_tier(tier, kNeutral);
    swipe_tiers_remember("~");
    clear_tier(tier);
  }
}

void tearDown() {}

// --- Left/right: cycling within the tier that holds the page ----------------------------

// --- Excluded built-in pages -----------------------------------------------------------

static void test_an_excluded_page_is_not_found_counted_located_or_stepped_to(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  swipe_tiers_set_excluded(swipe_tiers_exclusion_bit("Swerve"));
  TEST_ASSERT_NULL(swipe_tiers_find("Swerve"));
  TEST_ASSERT_EQUAL_size_t(2, swipe_tiers_target_count(kSwipeTierBuiltin));
  SwipeLocation where = {};
  TEST_ASSERT_FALSE(swipe_tiers_locate("Swerve", &where));
  TEST_ASSERT_TRUE(swipe_tiers_locate("Extra", &where));
  TEST_ASSERT_EQUAL_size_t(1, where.index);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("FMS", 1), "Extra"));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("Extra", -1), "FMS"));
}

static void test_only_visible_built_in_pages_have_an_exclusion_bit(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCustom, kNeutral);
  TEST_ASSERT_NOT_EQUAL_UINT32(0, swipe_tiers_exclusion_bit("FMS"));
  TEST_ASSERT_EQUAL_UINT32(0, swipe_tiers_exclusion_bit("diagnostics"));
  TEST_ASSERT_EQUAL_UINT32(0, swipe_tiers_exclusion_bit("~"));  // a custom page
  TEST_ASSERT_EQUAL_UINT32(0, swipe_tiers_exclusion_bit("fms"));
  TEST_ASSERT_EQUAL_UINT32(0, swipe_tiers_exclusion_bit(nullptr));
}

static void test_the_mask_leaves_other_tiers_alone(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCustom, kNeutral);
  swipe_tiers_set_excluded(0xFFFFFFFFu);
  TEST_ASSERT_EQUAL_size_t(1, swipe_tiers_target_count(kSwipeTierCustom));
  TEST_ASSERT_NOT_NULL(swipe_tiers_find("~"));
  TEST_ASSERT_NOT_NULL(swipe_tiers_find("diagnostics"));                // hidden, so not excludable
  TEST_ASSERT_TRUE(swipe_tiers_key_collides(kSwipeTierCustom, "FMS"));  // still a taken name
}

static void test_an_emptied_built_in_tier_is_skipped_by_vertical_swipes(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCustom, kNeutral);
  swipe_tiers_set_excluded(0xFFFFFFFFu);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step_vertical("~", 1), "~"));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_default_key(), "~"));
}

static void test_the_default_page_stays_while_nothing_else_can_be_shown(void) {
  static const PageDescriptor kWithDefault[] = {{"Pre-Match", 8, 4, nullptr, 0},
                                                {"FMS", 8, 4, nullptr, 0}};
  set_tier(kSwipeTierBuiltin, kWithDefault);
  swipe_tiers_set_excluded(swipe_tiers_exclusion_bit("Pre-Match") |
                           swipe_tiers_exclusion_bit("FMS"));
  TEST_ASSERT_EQUAL_size_t(1, swipe_tiers_target_count(kSwipeTierBuiltin));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_default_key(), "Pre-Match"));
  set_tier(kSwipeTierCameras, kNeutral);
  TEST_ASSERT_EQUAL_size_t(0, swipe_tiers_target_count(kSwipeTierBuiltin));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_default_key(), "~"));
}

static void test_next_from_first_navigable_page(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("FMS", 1), "Swerve"));
}

static void test_next_wraps_around_at_end(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("Extra", 1), "FMS"));
}

static void test_prev_wraps_around_at_start(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("FMS", -1), "Extra"));
}

static void test_prev_from_middle(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("Extra", -1), "Swerve"));
}

static void test_diagnostics_is_never_a_target(void) {
  // Cycling from FMS forward and back should never land on "diagnostics",
  // even though it's the first entry in kPages.
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_FALSE(key_eq(swipe_tiers_step("FMS", 1), "diagnostics"));
  TEST_ASSERT_FALSE(key_eq(swipe_tiers_step("FMS", -1), "diagnostics"));
}

static void test_current_key_not_in_navigable_set_starts_at_first_for_forward(void) {
  // Currently on "diagnostics" and the caller swipes forward -- lands on the first target.
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("diagnostics", 1), "FMS"));
}

static void test_current_key_not_in_navigable_set_starts_at_last_for_backward(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("diagnostics", -1), "Extra"));
}

static void test_null_or_unknown_current_key_steps_in_the_built_in_tier(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step(nullptr, 1), "FMS"));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("NoSuchPage", -1), "Extra"));
}

static void test_zero_direction_returns_null(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_NULL(swipe_tiers_step("FMS", 0));
}

static void test_no_pages_returns_null(void) {
  TEST_ASSERT_NULL(swipe_tiers_step("FMS", 1));
}

static void test_only_diagnostics_page_returns_null(void) {
  set_tier(kSwipeTierBuiltin, kOnlyDiagnostics);
  TEST_ASSERT_NULL(swipe_tiers_step("diagnostics", 1));
}

static void test_steps_stay_inside_the_tier_the_page_is_in(void) {
  const PageDescriptor custom[] = {{"CustomA", 8, 4, nullptr, 0}, {"CustomB", 8, 4, nullptr, 0}};
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCustom, custom);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("CustomA", 1), "CustomB"));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("CustomB", 1), "CustomA"));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("CustomA", -1), "CustomB"));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("Extra", 1), "FMS"));
}

// --- The table: lookup and collisions ------------------------------------------------------

namespace {
const PageDescriptor kStandard[] = {{"diagnostics", 8, 4, nullptr, 0, 0, 0, nullptr, kHidden},
                                    {"FMS", 8, 4, nullptr, 0}};
const PageDescriptor kCustom[] = {{"MyPage", 8, 4, nullptr, 0}};
const PageDescriptor kCameras[] = {{"Cam:Cam0", 8, 4, nullptr, 0}};

void use_standard_custom_cameras() {
  set_tier(kSwipeTierBuiltin, kStandard);
  set_tier(kSwipeTierCustom, kCustom);
  set_tier(kSwipeTierCameras, kCameras);
}
}  // namespace

static void test_pages_returns_what_was_set_per_tier(void) {
  use_standard_custom_cameras();
  size_t count = 99;
  TEST_ASSERT_EQUAL_PTR(kStandard, swipe_tiers_pages(kSwipeTierBuiltin, &count));
  TEST_ASSERT_EQUAL_UINT(2, count);
  TEST_ASSERT_EQUAL_PTR(kCustom, swipe_tiers_pages(kSwipeTierCustom, &count));
  TEST_ASSERT_EQUAL_UINT(1, count);
  TEST_ASSERT_EQUAL_PTR(kCameras, swipe_tiers_pages(kSwipeTierCameras, &count));
  TEST_ASSERT_EQUAL_UINT(1, count);
}

static void test_pages_of_an_empty_or_unknown_tier_is_null(void) {
  size_t count = 99;
  TEST_ASSERT_NULL(swipe_tiers_pages(kSwipeTierCustom, &count));
  TEST_ASSERT_EQUAL_UINT(0, count);
  count = 99;
  TEST_ASSERT_NULL(swipe_tiers_pages(kSwipeTierCount, &count));
  TEST_ASSERT_EQUAL_UINT(0, count);
  // A count with no array is no pages, and an unknown tier is ignored.
  swipe_tiers_set(kSwipeTierCustom, nullptr, 5);
  swipe_tiers_set(kSwipeTierCount, kPages, 4);
  TEST_ASSERT_NULL(swipe_tiers_pages(kSwipeTierCustom, &count));
  TEST_ASSERT_EQUAL_UINT(0, count);
}

static void test_find_returns_the_descriptor_in_its_tier(void) {
  use_standard_custom_cameras();
  TEST_ASSERT_EQUAL_PTR(&kStandard[1], swipe_tiers_find("FMS"));
  TEST_ASSERT_EQUAL_PTR(&kCustom[0], swipe_tiers_find("MyPage"));
  TEST_ASSERT_EQUAL_PTR(&kCameras[0], swipe_tiers_find("Cam:Cam0"));
}

static void test_find_is_unfiltered_for_hidden_pages(void) {
  // A hidden page is not a swipe target but is selectable by key.
  use_standard_custom_cameras();
  TEST_ASSERT_EQUAL_PTR(&kStandard[0], swipe_tiers_find("diagnostics"));
}

static void test_find_rejects_unknown_null_and_empty_keys(void) {
  use_standard_custom_cameras();
  TEST_ASSERT_NULL(swipe_tiers_find("NoSuchPage"));
  TEST_ASSERT_NULL(swipe_tiers_find(nullptr));
  TEST_ASSERT_NULL(swipe_tiers_find(""));
}

static void test_find_searches_built_in_then_custom_then_cameras(void) {
  const PageDescriptor shadow_custom[] = {{"FMS", 8, 4, nullptr, 0}};
  const PageDescriptor shadow_camera[] = {{"MyPage", 8, 4, nullptr, 0}};
  use_standard_custom_cameras();
  set_tier(kSwipeTierCustom, shadow_custom);
  set_tier(kSwipeTierCameras, shadow_camera);
  TEST_ASSERT_EQUAL_PTR(&kStandard[1], swipe_tiers_find("FMS"));
  TEST_ASSERT_EQUAL_PTR(&shadow_camera[0], swipe_tiers_find("MyPage"));
}

static void test_a_replaced_tier_is_looked_up_afresh(void) {
  use_standard_custom_cameras();
  const PageDescriptor replaced[] = {{"Other", 8, 4, nullptr, 0}};
  set_tier(kSwipeTierCustom, replaced);
  TEST_ASSERT_NULL(swipe_tiers_find("MyPage"));
  TEST_ASSERT_EQUAL_PTR(&replaced[0], swipe_tiers_find("Other"));
}

static void test_key_collides_ignores_tiers_that_were_never_set(void) {
  // Before page_manager_init() sets the built-in tier there is nothing to collide with.
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCustom, "FMS"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCameras, "FMS"));
  TEST_ASSERT_NULL(swipe_tiers_find("FMS"));
}

static void test_a_custom_key_equal_to_a_built_in_key_collides(void) {
  use_standard_custom_cameras();
  TEST_ASSERT_TRUE(swipe_tiers_key_collides(kSwipeTierCustom, "FMS"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCustom, "fms"));
}

static void test_a_built_in_query_never_collides(void) {
  use_standard_custom_cameras();
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierBuiltin, "FMS"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierBuiltin, "MyPage"));
}

static void test_the_cameras_tier_checks_built_in_and_custom(void) {
  use_standard_custom_cameras();
  TEST_ASSERT_TRUE(swipe_tiers_key_collides(kSwipeTierCameras, "FMS"));
  TEST_ASSERT_TRUE(swipe_tiers_key_collides(kSwipeTierCameras, "MyPage"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCameras, "Cam:Cam0"));
}

static void test_null_and_empty_keys_never_collide(void) {
  use_standard_custom_cameras();
  for (size_t tier = 0; tier < kSwipeTierCount; ++tier) {
    TEST_ASSERT_FALSE(swipe_tiers_key_collides(tier, nullptr));
    TEST_ASSERT_FALSE(swipe_tiers_key_collides(tier, ""));
  }
}

static void test_key_collides_with_a_page_in_an_earlier_tier_only(void) {
  use_standard_custom_cameras();
  // A custom page may not take a built-in key; a camera may not take a built-in or a custom one.
  TEST_ASSERT_TRUE(swipe_tiers_key_collides(kSwipeTierCustom, "FMS"));
  TEST_ASSERT_TRUE(swipe_tiers_key_collides(kSwipeTierCustom, "diagnostics"));
  TEST_ASSERT_TRUE(swipe_tiers_key_collides(kSwipeTierCameras, "FMS"));
  TEST_ASSERT_TRUE(swipe_tiers_key_collides(kSwipeTierCameras, "MyPage"));
  // Its own tier and later ones do not count: that is where the key is being registered.
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCustom, "MyPage"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCustom, "Cam:Cam0"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCameras, "Cam:Cam0"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierBuiltin, "FMS"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCustom, "NoSuchPage"));
  TEST_ASSERT_FALSE(swipe_tiers_key_collides(kSwipeTierCustom, nullptr));
}

// --- Where a page sits, and which pages count -----------------------------------------------

namespace {
const PageDescriptor kTwoCustom[] = {
    {"CustomA", 8, 4, nullptr, 0},
    {"CustomB", 8, 4, nullptr, 0},
};
const PageDescriptor kOneCamera[] = {
    {"Cam0", 8, 4, nullptr, 0},
};
}  // namespace

// BEHAVIOR: PAGE-012
static void test_target_count_skips_hidden_pages(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_EQUAL_UINT(3, swipe_tiers_target_count(kSwipeTierBuiltin));
  TEST_ASSERT_EQUAL_UINT(0, swipe_tiers_target_count(kSwipeTierCustom));
  TEST_ASSERT_EQUAL_UINT(0, swipe_tiers_target_count(kSwipeTierCount));
}

// BEHAVIOR: PAGE-012
static void test_locate_reports_tier_and_navigable_index(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCustom, kTwoCustom);
  set_tier(kSwipeTierCameras, kOneCamera);
  SwipeLocation loc = {};

  // "FMS" is kPages[1] but the first *navigable* page: diagnostics is skipped.
  TEST_ASSERT_TRUE(swipe_tiers_locate("FMS", &loc));
  TEST_ASSERT_EQUAL_UINT(kSwipeTierBuiltin, loc.tier);
  TEST_ASSERT_EQUAL_UINT(0, loc.index);
  TEST_ASSERT_EQUAL_UINT(3, loc.count);

  TEST_ASSERT_TRUE(swipe_tiers_locate("Extra", &loc));
  TEST_ASSERT_EQUAL_UINT(kSwipeTierBuiltin, loc.tier);
  TEST_ASSERT_EQUAL_UINT(2, loc.index);

  TEST_ASSERT_TRUE(swipe_tiers_locate("CustomB", &loc));
  TEST_ASSERT_EQUAL_UINT(kSwipeTierCustom, loc.tier);
  TEST_ASSERT_EQUAL_UINT(1, loc.index);
  TEST_ASSERT_EQUAL_UINT(2, loc.count);

  TEST_ASSERT_TRUE(swipe_tiers_locate("Cam0", &loc));
  TEST_ASSERT_EQUAL_UINT(kSwipeTierCameras, loc.tier);
  TEST_ASSERT_EQUAL_UINT(0, loc.index);
  TEST_ASSERT_EQUAL_UINT(1, loc.count);
}

// BEHAVIOR: PAGE-012
static void test_locate_index_matches_what_swipes_step_through(void) {
  // The indicator's dot for a page must be the one a left swipe would leave:
  // stepping forward from index i lands on index i+1.
  set_tier(kSwipeTierBuiltin, kPages);
  SwipeLocation here = {};
  SwipeLocation next = {};
  TEST_ASSERT_TRUE(swipe_tiers_locate("FMS", &here));
  const char *next_key = swipe_tiers_step("FMS", 1);
  TEST_ASSERT_TRUE(swipe_tiers_locate(next_key, &next));
  TEST_ASSERT_EQUAL_UINT(here.index + 1, next.index);
}

// BEHAVIOR: PAGE-012
static void test_locate_rejects_hidden_unknown_and_null(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCustom, kTwoCustom);
  SwipeLocation loc = {42, 42, 42};

  TEST_ASSERT_FALSE(swipe_tiers_locate("diagnostics", &loc));
  TEST_ASSERT_FALSE(swipe_tiers_locate("Nope", &loc));
  TEST_ASSERT_FALSE(swipe_tiers_locate(nullptr, &loc));
  TEST_ASSERT_FALSE(swipe_tiers_locate("FMS", nullptr));
  // A failed lookup must leave the caller's struct alone.
  TEST_ASSERT_EQUAL_UINT(42, loc.tier);
  TEST_ASSERT_EQUAL_UINT(42, loc.index);
  TEST_ASSERT_EQUAL_UINT(42, loc.count);
}

// BEHAVIOR: PAGE-012
static void test_locate_tolerates_an_empty_tier_before_the_page(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCameras, kOneCamera);
  SwipeLocation loc = {};
  TEST_ASSERT_TRUE(swipe_tiers_locate("Cam0", &loc));
  TEST_ASSERT_EQUAL_UINT(kSwipeTierCameras, loc.tier);
}

static void test_first_key_is_the_first_swipe_target(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_first_key(kSwipeTierBuiltin), "FMS"));
  TEST_ASSERT_NULL(swipe_tiers_first_key(kSwipeTierCustom));
  TEST_ASSERT_NULL(swipe_tiers_first_key(kSwipeTierCount));
  set_tier(kSwipeTierCustom, kOnlyDiagnostics);
  TEST_ASSERT_NULL(swipe_tiers_first_key(kSwipeTierCustom));
}

// The calibration page is a bench tool: reachable by name, never by swiping.
namespace {
const PageDescriptor kWithCalibration[] = {
    {"diagnostics", 8, 4, nullptr, 0, 0, 0, nullptr, kHidden},
    {"FMS", 8, 4, nullptr, 0},
    {"Extra", 8, 4, nullptr, 0},
    {"SafeAreaCalib", 1, 1, nullptr, 0, 0, 0, nullptr, kHidden},
};
}  // namespace

// BEHAVIOR: PAGE-013, CONN-009
static void test_calibration_page_is_never_a_swipe_target(void) {
  // Whether a page is a swipe target is its own hidden flag, not its key: the connecting splash
  // and a hidden custom page are skipped the same way.
  const PageDescriptor hidden_custom[] = {{"Tuning", 8, 4, nullptr, 0, 0, 0, nullptr, kHidden},
                                          {"Visible", 8, 4, nullptr, 0}};
  set_tier(kSwipeTierBuiltin, kWithCalibration);
  set_tier(kSwipeTierCustom, hidden_custom);
  TEST_ASSERT_EQUAL_UINT(2, swipe_tiers_target_count(kSwipeTierBuiltin));
  TEST_ASSERT_EQUAL_UINT(1, swipe_tiers_target_count(kSwipeTierCustom));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("Visible", 1), "Visible"));

  // Left/right swipes cycle past it in both directions, even though it is last.
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("Extra", 1), "FMS"));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("FMS", -1), "Extra"));
  // From the calibration page itself a swipe lands on a normal page.
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("SafeAreaCalib", 1), "FMS"));
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step("SafeAreaCalib", -1), "Extra"));
}

// BEHAVIOR: PAGE-013
static void test_calibration_page_has_no_position_in_a_tier(void) {
  set_tier(kSwipeTierBuiltin, kWithCalibration);
  SwipeLocation loc = {};
  TEST_ASSERT_FALSE(swipe_tiers_locate("SafeAreaCalib", &loc));
  TEST_ASSERT_TRUE(swipe_tiers_locate("Extra", &loc));
  TEST_ASSERT_EQUAL_UINT(1, loc.index);
  TEST_ASSERT_EQUAL_UINT(2, loc.count);  // the dots don't count it either
}

// --- Up/down: entering a tier at the page last shown in it ----------------------------------

static void test_a_tier_switch_returns_the_remembered_page_if_present(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  swipe_tiers_remember("Swerve");
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step_vertical("FMS", 1), "Swerve"));
}

static void test_a_tier_switch_falls_back_to_the_first_page_when_nothing_is_remembered(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step_vertical("FMS", 1), "FMS"));
}

static void test_remembering_nothing_usable_changes_nothing(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  swipe_tiers_remember("Swerve");
  swipe_tiers_remember(nullptr);
  swipe_tiers_remember("");
  swipe_tiers_remember("NoSuchPage");
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step_vertical("FMS", 1), "Swerve"));
}

static void test_a_remembered_page_that_is_gone_falls_back_to_the_first_page(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCustom, kTwoCustom);
  swipe_tiers_remember("CustomB");
  const PageDescriptor replaced[] = {{"CustomC", 8, 4, nullptr, 0}, {"CustomD", 8, 4, nullptr, 0}};
  set_tier(kSwipeTierCustom, replaced);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step_vertical("FMS", 1), "CustomC"));
}

static void test_a_remembered_page_survives_its_tier_being_replaced(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  set_tier(kSwipeTierCustom, kTwoCustom);
  swipe_tiers_remember("CustomB");
  const PageDescriptor again[] = {{"CustomA", 8, 4, nullptr, 0}, {"CustomB", 8, 4, nullptr, 0}};
  set_tier(kSwipeTierCustom, again);
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step_vertical("FMS", 1), "CustomB"));
}

static void test_a_hidden_page_is_never_entered_even_if_remembered(void) {
  // Remembering the calibration page (a hidden built-in) is allowed, but a tier switch never lands
  // on it: it is not a swipe target.
  set_tier(kSwipeTierBuiltin, kWithCalibration);
  set_tier(kSwipeTierCustom, kTwoCustom);
  swipe_tiers_remember("SafeAreaCalib");
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step_vertical("CustomA", 1), "FMS"));
}

static void test_the_diagnostics_page_is_never_remembered(void) {
  set_tier(kSwipeTierBuiltin, kPages);
  swipe_tiers_remember("Extra");
  swipe_tiers_remember("diagnostics");
  TEST_ASSERT_TRUE(key_eq(swipe_tiers_step_vertical("FMS", 1), "Extra"));
}

static void test_a_tier_switch_with_no_pages_or_only_hidden_pages_has_no_target(void) {
  TEST_ASSERT_NULL(swipe_tiers_step_vertical("FMS", 1));
  set_tier(kSwipeTierBuiltin, kOnlyDiagnostics);
  TEST_ASSERT_NULL(swipe_tiers_step_vertical("diagnostics", 1));
  TEST_ASSERT_NULL(swipe_tiers_step_vertical("diagnostics", -1));
}

// --- Vertical swipes: skip empty tiers, roll over at the ends -----------------------------
// Up/down steps between the swipe tiers (built-in / custom / cameras). A tier with
// nothing in it is not a place to land: stepping skips it, and the ends wrap, the
// same as left/right do within a tier. (Before this, a swipe down from the built-in
// pages landed on the empty camera tier and did nothing.)

namespace {

const PageDescriptor kStd[] = {{"diagnostics", 8, 4, nullptr, 0, 0, 0, nullptr, kHidden},
                               {"FMS", 8, 4, nullptr, 0},
                               {"Field", 8, 4, nullptr, 0}};
const PageDescriptor kCust[] = {{"MyPage", 8, 4, nullptr, 0}, {"MyPage2", 8, 4, nullptr, 0}};
const PageDescriptor kCam[] = {{"Cam:Front", 8, 4, nullptr, 0}};

constexpr int kUp = 1;
constexpr int kDown = -1;

// Resolves a vertical swipe the way input/gesture_router.cpp does: from the page now showing, with
// each tier remembering the page last shown in it (nullptr: nothing). The tiers are the arrays given
// (nullptr: an empty tier).
const char *vertical(const PageDescriptor *std_pages, size_t std_count,
                     const PageDescriptor *cust_pages, size_t cust_count,
                     const PageDescriptor *cam_pages, size_t cam_count, const char *current,
                     const char *std_last, const char *cust_last, const char *cam_last,
                     int direction) {
  setUp();  // nothing remembered but what this call says
  swipe_tiers_set(kSwipeTierBuiltin, std_pages, std_count);
  swipe_tiers_set(kSwipeTierCustom, cust_pages, cust_count);
  swipe_tiers_set(kSwipeTierCameras, cam_pages, cam_count);
  for (const char *last : {std_last, cust_last, cam_last}) {
    swipe_tiers_remember(last);
  }
  return swipe_tiers_step_vertical(current, direction);
}

// The common fixtures: built-in and custom, no cameras (A); all three (B); built-in and cameras (C).
const char *vertical_a(const char *current, const char *std_last, const char *cust_last,
                       int direction) {
  return vertical(kStd, 3, kCust, 2, nullptr, 0, current, std_last, cust_last, nullptr, direction);
}
const char *vertical_b(const char *current, const char *std_last, const char *cust_last,
                       const char *cam_last, int direction) {
  return vertical(kStd, 3, kCust, 2, kCam, 1, current, std_last, cust_last, cam_last, direction);
}
const char *vertical_c(const char *current, const char *std_last, const char *cam_last,
                       int direction) {
  return vertical(kStd, 3, nullptr, 0, kCam, 1, current, std_last, nullptr, cam_last, direction);
}

}  // namespace

// BEHAVIOR: PAGE-008
static void test_swipe_down_from_the_built_in_pages_skips_an_empty_camera_tier(void) {
  // The case from the field: built-in and custom pages exist, no cameras.
  // Down from built-in rolls over past the empty camera tier to the custom tier,
  // landing on the page last shown there.
  TEST_ASSERT_TRUE(key_eq(vertical_a("FMS", "FMS", "MyPage2", kDown), "MyPage2"));
}

// BEHAVIOR: PAGE-008
static void test_vertical_swipes_cycle_between_the_populated_tiers_both_ways(void) {
  // Up: built-in -> custom -> (camera is empty) -> built-in.
  TEST_ASSERT_TRUE(key_eq(vertical_a("FMS", "FMS", "MyPage", kUp), "MyPage"));
  TEST_ASSERT_TRUE(key_eq(vertical_a("MyPage", "FMS", "MyPage", kUp), "FMS"));
  // Down is the same two tiers the other way round.
  TEST_ASSERT_TRUE(key_eq(vertical_a("MyPage", "Field", "MyPage", kDown), "Field"));
  TEST_ASSERT_TRUE(key_eq(vertical_a("Field", "Field", "MyPage", kDown), "MyPage"));
}

// BEHAVIOR: PAGE-008
static void test_all_three_tiers_populated_still_cycle_in_order_and_wrap(void) {
  // Up: built-in -> custom -> cameras -> built-in (the roll-over).
  TEST_ASSERT_TRUE(key_eq(vertical_b("FMS", "FMS", "MyPage", "Cam:Front", kUp), "MyPage"));
  TEST_ASSERT_TRUE(key_eq(vertical_b("MyPage", "FMS", "MyPage", "Cam:Front", kUp), "Cam:Front"));
  TEST_ASSERT_TRUE(key_eq(vertical_b("Cam:Front", "FMS", "MyPage", "Cam:Front", kUp), "FMS"));
  // Down is the reverse, wrapping the other way.
  TEST_ASSERT_TRUE(key_eq(vertical_b("FMS", "FMS", "MyPage", "Cam:Front", kDown), "Cam:Front"));
  TEST_ASSERT_TRUE(key_eq(vertical_b("Cam:Front", "FMS", "MyPage", "Cam:Front", kDown), "MyPage"));
  TEST_ASSERT_TRUE(key_eq(vertical_b("MyPage", "FMS", "MyPage", "Cam:Front", kDown), "FMS"));
}

// BEHAVIOR: PAGE-008
static void test_an_empty_middle_tier_is_skipped_too(void) {
  TEST_ASSERT_TRUE(key_eq(vertical_c("FMS", "FMS", "Cam:Front", kUp), "Cam:Front"));
  TEST_ASSERT_TRUE(key_eq(vertical_c("Cam:Front", "FMS", "Cam:Front", kUp), "FMS"));
  TEST_ASSERT_TRUE(key_eq(vertical_c("FMS", "FMS", "Cam:Front", kDown), "Cam:Front"));
}

// BEHAVIOR: PAGE-008
static void test_a_tier_holding_only_hidden_pages_counts_as_empty(void) {
  // "diagnostics" is never a swipe target, so a tier with nothing else is empty.
  TEST_ASSERT_TRUE(key_eq(
      vertical(kStd, 3, kOnlyDiagnostics, 1, kCam, 1, "FMS", "FMS", nullptr, "Cam:Front", kUp),
      "Cam:Front"));
}

// BEHAVIOR: PAGE-008
static void test_with_only_one_populated_tier_a_vertical_swipe_stays_put(void) {
  // Nowhere else to go: it resolves to the page already showing, which the caller
  // treats as "already there" (nothing to do), not as an error.
  TEST_ASSERT_TRUE(key_eq(
      vertical(kStd, 3, nullptr, 0, nullptr, 0, "Field", "Field", nullptr, nullptr, kUp), "Field"));
  TEST_ASSERT_TRUE(
      key_eq(vertical(kStd, 3, nullptr, 0, nullptr, 0, "Field", "Field", nullptr, nullptr, kDown),
             "Field"));
}

// BEHAVIOR: PAGE-008
static void test_with_no_populated_tier_there_is_no_target(void) {
  TEST_ASSERT_NULL(vertical(kOnlyDiagnostics, 1, nullptr, 0, nullptr, 0, "diagnostics", nullptr,
                            nullptr, nullptr, kUp));
  TEST_ASSERT_NULL(vertical(kOnlyDiagnostics, 1, nullptr, 0, nullptr, 0, "diagnostics", nullptr,
                            nullptr, nullptr, kDown));
}

// BEHAVIOR: PAGE-008
static void test_from_an_unresolved_page_up_starts_at_the_first_tier_and_down_at_the_last(void) {
  // e.g. still on "diagnostics", which belongs to no tier's navigable pages.
  TEST_ASSERT_TRUE(key_eq(vertical_a("diagnostics", "FMS", "MyPage", kUp), "FMS"));
  TEST_ASSERT_TRUE(key_eq(vertical_a("diagnostics", "FMS", "MyPage", kDown), "MyPage"));
  TEST_ASSERT_TRUE(key_eq(vertical_a(nullptr, "FMS", "MyPage", kUp), "FMS"));
}

// BEHAVIOR: PAGE-008
static void test_a_tier_is_entered_at_the_page_last_shown_there_or_its_first(void) {
  // Remembered page still exists: resume it.
  TEST_ASSERT_TRUE(key_eq(vertical_a("FMS", "FMS", "MyPage2", kUp), "MyPage2"));
  // Nothing remembered yet, or it has gone: the tier's first page.
  TEST_ASSERT_TRUE(key_eq(vertical_a("FMS", "FMS", nullptr, kUp), "MyPage"));
  TEST_ASSERT_TRUE(key_eq(vertical_a("FMS", "FMS", "Gone", kUp), "MyPage"));
}

// BEHAVIOR: PAGE-008
static void test_a_full_lap_visits_every_populated_tier_once_in_either_direction(void) {
  for (int direction : {kUp, kDown}) {
    const char *here = "FMS";
    int visited_std = 0;
    int visited_cam = 0;
    for (int step = 0; step < 4; ++step) {
      here = vertical_c(here, "FMS", "Cam:Front", direction);
      TEST_ASSERT_NOT_NULL(here);
      if (key_eq(here, "FMS"))
        ++visited_std;
      if (key_eq(here, "Cam:Front"))
        ++visited_cam;
    }
    // Four steps over two populated tiers: each visited twice, alternating.
    TEST_ASSERT_EQUAL_INT(2, visited_std);
    TEST_ASSERT_EQUAL_INT(2, visited_cam);
  }
}

// BEHAVIOR: PAGE-008
static void test_a_zero_direction_gives_no_vertical_target(void) {
  TEST_ASSERT_NULL(vertical_b("FMS", "FMS", "MyPage", "Cam:Front", 0));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_an_excluded_page_is_not_found_counted_located_or_stepped_to);
  RUN_TEST(test_only_visible_built_in_pages_have_an_exclusion_bit);
  RUN_TEST(test_the_mask_leaves_other_tiers_alone);
  RUN_TEST(test_an_emptied_built_in_tier_is_skipped_by_vertical_swipes);
  RUN_TEST(test_the_default_page_stays_while_nothing_else_can_be_shown);
  RUN_TEST(test_next_from_first_navigable_page);
  RUN_TEST(test_next_wraps_around_at_end);
  RUN_TEST(test_prev_wraps_around_at_start);
  RUN_TEST(test_prev_from_middle);
  RUN_TEST(test_diagnostics_is_never_a_target);
  RUN_TEST(test_current_key_not_in_navigable_set_starts_at_first_for_forward);
  RUN_TEST(test_current_key_not_in_navigable_set_starts_at_last_for_backward);
  RUN_TEST(test_null_or_unknown_current_key_steps_in_the_built_in_tier);
  RUN_TEST(test_zero_direction_returns_null);
  RUN_TEST(test_no_pages_returns_null);
  RUN_TEST(test_only_diagnostics_page_returns_null);
  RUN_TEST(test_steps_stay_inside_the_tier_the_page_is_in);
  RUN_TEST(test_pages_returns_what_was_set_per_tier);
  RUN_TEST(test_pages_of_an_empty_or_unknown_tier_is_null);
  RUN_TEST(test_find_returns_the_descriptor_in_its_tier);
  RUN_TEST(test_find_is_unfiltered_for_hidden_pages);
  RUN_TEST(test_find_rejects_unknown_null_and_empty_keys);
  RUN_TEST(test_find_searches_built_in_then_custom_then_cameras);
  RUN_TEST(test_a_replaced_tier_is_looked_up_afresh);
  RUN_TEST(test_key_collides_ignores_tiers_that_were_never_set);
  RUN_TEST(test_a_custom_key_equal_to_a_built_in_key_collides);
  RUN_TEST(test_a_built_in_query_never_collides);
  RUN_TEST(test_the_cameras_tier_checks_built_in_and_custom);
  RUN_TEST(test_null_and_empty_keys_never_collide);
  RUN_TEST(test_key_collides_with_a_page_in_an_earlier_tier_only);
  RUN_TEST(test_target_count_skips_hidden_pages);
  RUN_TEST(test_locate_reports_tier_and_navigable_index);
  RUN_TEST(test_locate_index_matches_what_swipes_step_through);
  RUN_TEST(test_locate_rejects_hidden_unknown_and_null);
  RUN_TEST(test_locate_tolerates_an_empty_tier_before_the_page);
  RUN_TEST(test_first_key_is_the_first_swipe_target);
  RUN_TEST(test_calibration_page_is_never_a_swipe_target);
  RUN_TEST(test_calibration_page_has_no_position_in_a_tier);
  RUN_TEST(test_a_tier_switch_returns_the_remembered_page_if_present);
  RUN_TEST(test_a_tier_switch_falls_back_to_the_first_page_when_nothing_is_remembered);
  RUN_TEST(test_remembering_nothing_usable_changes_nothing);
  RUN_TEST(test_a_remembered_page_that_is_gone_falls_back_to_the_first_page);
  RUN_TEST(test_a_remembered_page_survives_its_tier_being_replaced);
  RUN_TEST(test_a_hidden_page_is_never_entered_even_if_remembered);
  RUN_TEST(test_the_diagnostics_page_is_never_remembered);
  RUN_TEST(test_a_tier_switch_with_no_pages_or_only_hidden_pages_has_no_target);
  RUN_TEST(test_swipe_down_from_the_built_in_pages_skips_an_empty_camera_tier);
  RUN_TEST(test_vertical_swipes_cycle_between_the_populated_tiers_both_ways);
  RUN_TEST(test_all_three_tiers_populated_still_cycle_in_order_and_wrap);
  RUN_TEST(test_an_empty_middle_tier_is_skipped_too);
  RUN_TEST(test_a_tier_holding_only_hidden_pages_counts_as_empty);
  RUN_TEST(test_with_only_one_populated_tier_a_vertical_swipe_stays_put);
  RUN_TEST(test_with_no_populated_tier_there_is_no_target);
  RUN_TEST(test_from_an_unresolved_page_up_starts_at_the_first_tier_and_down_at_the_last);
  RUN_TEST(test_a_tier_is_entered_at_the_page_last_shown_there_or_its_first);
  RUN_TEST(test_a_full_lap_visits_every_populated_tier_once_in_either_direction);
  RUN_TEST(test_a_zero_direction_gives_no_vertical_target);
  return UNITY_END();
}
