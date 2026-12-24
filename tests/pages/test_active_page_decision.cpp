// BEHAVIOR: PAGE-005 (see docs/internals/behavior.md; audited by scripts/check-behavior-links.py)

#include "pages/active_page_decision.h"

#include <cstring>
#include <initializer_list>

#include "pages/swipe_tiers.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr bool kHidden = true;

const PageDescriptor kBuiltin[] = {
    {"diagnostics", 8, 4, nullptr, 0, 0, 0, nullptr, kHidden},
    {"Pre-Match", 8, 4, nullptr, 0},
    {"FMS", 8, 4, nullptr, 0},
    {"Connecting", 8, 4, nullptr, 0, 0, 0, nullptr, kHidden},
};
const PageDescriptor kCustom[] = {{"late_page", 8, 4, nullptr, 0}, {"Other", 8, 4, nullptr, 0}};
const PageDescriptor kCameras[] = {{"Cam:A", 8, 4, nullptr, 0}, {"Cam:B", 8, 4, nullptr, 0}};

ActivePageMemory g_memory;

bool eq(const char *a, const char *b) {
  return a != nullptr && b != nullptr && std::strcmp(a, b) == 0;
}

// The inputs of one poll: only the fields a case cares about differ.
ActivePageInputs inputs(const char *active, const char *requested) {
  ActivePageInputs in = {};
  in.active_key = active;
  in.requested = requested;
  return in;
}

const char *decide(const ActivePageInputs &in) {
  return active_page_decide(g_memory, in);
}

}  // namespace

void setUp() {
  swipe_tiers_set_excluded(0);
  std::memset(&g_memory, 0, sizeof(g_memory));
  swipe_tiers_set(kSwipeTierBuiltin, kBuiltin, 4);
  swipe_tiers_set(kSwipeTierCustom, nullptr, 0);
  swipe_tiers_set(kSwipeTierCameras, nullptr, 0);
}

void tearDown() {}

// --- active_page_decide: connection edges ------------------------------------------------

// A drop always goes to the splash, whatever the (stale) request says.
// BEHAVIOR: PAGE-005, CONN-006
static void test_a_disconnect_goes_to_the_connecting_splash(void) {
  ActivePageInputs in = inputs("FMS", nullptr);
  in.just_disconnected = true;
  TEST_ASSERT_TRUE(eq(decide(in), "Connecting"));
  in.requested = "Pre-Match";
  TEST_ASSERT_TRUE(eq(decide(in), "Connecting"));
}

// BEHAVIOR: PAGE-006
static void test_a_connect_goes_to_the_requested_page_when_it_exists(void) {
  ActivePageInputs in = inputs("Connecting", "FMS");
  in.just_connected = true;
  TEST_ASSERT_TRUE(eq(decide(in), "FMS"));
}

// An excluded default page is stepped past wherever "the default page" is meant.
// BEHAVIOR: PAGE-056
static void test_an_excluded_default_page_is_stepped_past(void) {
  swipe_tiers_set_excluded(swipe_tiers_exclusion_bit("Pre-Match"));
  ActivePageInputs in = inputs("Connecting", nullptr);
  in.just_connected = true;
  TEST_ASSERT_TRUE(eq(decide(in), "FMS"));
  in.requested = "Pre-Match";
  TEST_ASSERT_TRUE(eq(decide(in), "FMS"));
  const ActivePageLeaveCandidates out = active_page_leave_candidates(true, "", nullptr);
  TEST_ASSERT_TRUE(eq(out.keys[0], "FMS"));
  TEST_ASSERT_TRUE(eq(active_page_vanished_fallback(kSwipeTierCustom, "gone"), "FMS"));
}

// BEHAVIOR: PAGE-006
static void test_a_connect_with_no_usable_request_goes_to_the_default_page(void) {
  ActivePageInputs in = inputs("Connecting", nullptr);
  in.just_connected = true;
  TEST_ASSERT_TRUE(eq(decide(in), "Pre-Match"));
  in.requested = "NoSuchPage";
  TEST_ASSERT_TRUE(eq(decide(in), "Pre-Match"));
  in.requested = "";
  TEST_ASSERT_TRUE(eq(decide(in), "Pre-Match"));
}

// A connect to a request naming the page already up still answers with it (a no-op switch).
static void test_a_connect_to_the_page_already_up_answers_with_it(void) {
  ActivePageInputs in = inputs("FMS", "FMS");
  in.just_connected = true;
  TEST_ASSERT_TRUE(eq(decide(in), "FMS"));
}

// --- active_page_decide: requests while connected ----------------------------------------

static void test_a_new_request_for_another_page_moves_the_page(void) {
  TEST_ASSERT_TRUE(eq(decide(inputs("FMS", "Pre-Match")), "Pre-Match"));
}

static void test_a_request_for_a_hidden_page_resolves_like_any_other(void) {
  TEST_ASSERT_TRUE(eq(decide(inputs("FMS", "diagnostics")), "diagnostics"));
}

static void test_a_request_for_the_page_up_or_no_request_changes_nothing(void) {
  TEST_ASSERT_NULL(decide(inputs("FMS", "FMS")));
  TEST_ASSERT_NULL(decide(inputs("FMS", nullptr)));
}

// Custom and camera pages resolve through the same tiers.
static void test_requests_resolve_in_every_tier(void) {
  swipe_tiers_set(kSwipeTierCustom, kCustom, 2);
  swipe_tiers_set(kSwipeTierCameras, kCameras, 2);
  TEST_ASSERT_TRUE(eq(decide(inputs("FMS", "Other")), "Other"));
  TEST_ASSERT_TRUE(eq(decide(inputs("FMS", "Cam:B")), "Cam:B"));
}

// A request naming no page leaves the page alone.
// BEHAVIOR: PAGE-007
static void test_an_unresolved_request_leaves_the_page_alone(void) {
  TEST_ASSERT_NULL(decide(inputs("FMS", "late_page")));
  TEST_ASSERT_TRUE(eq(g_memory.unresolved_key, "late_page"));
}

// A request known to name no page is not looked up again until the page set changes -- even when
// the page appeared (the lookup is what the guard saves) -- and then it is taken exactly once.
// BEHAVIOR: PAGE-007
static void test_an_unresolved_request_is_retried_only_after_the_page_set_changes(void) {
  TEST_ASSERT_NULL(decide(inputs("FMS", "late_page")));
  TEST_ASSERT_NULL(decide(inputs("FMS", "late_page")));

  swipe_tiers_set(kSwipeTierCustom, kCustom, 2);         // the page arrives...
  TEST_ASSERT_NULL(decide(inputs("FMS", "late_page")));  // ...but nobody said the set changed

  ActivePageInputs in = inputs("FMS", "late_page");
  in.page_set_changed = true;
  TEST_ASSERT_TRUE(eq(decide(in), "late_page"));
  TEST_ASSERT_EQUAL_STRING("", g_memory.unresolved_key);
}

// A page-set change that still does not hold the page keeps it unresolved and changes nothing.
static void test_a_page_set_change_that_does_not_help_changes_nothing(void) {
  ActivePageInputs in = inputs("FMS", "late_page");
  TEST_ASSERT_NULL(decide(in));
  in.page_set_changed = true;
  TEST_ASSERT_NULL(decide(in));
  TEST_ASSERT_TRUE(eq(g_memory.unresolved_key, "late_page"));
}

// A different unresolved key replaces the remembered one.
static void test_a_different_unresolved_request_replaces_the_remembered_one(void) {
  TEST_ASSERT_NULL(decide(inputs("FMS", "one")));
  TEST_ASSERT_NULL(decide(inputs("FMS", "two")));
  TEST_ASSERT_TRUE(eq(g_memory.unresolved_key, "two"));
}

// The request moving to the page now showing (the page set changed under it) is not a switch.
static void test_a_page_set_change_with_the_request_already_up_changes_nothing(void) {
  ActivePageInputs in = inputs("FMS", "FMS");
  in.page_set_changed = true;
  TEST_ASSERT_NULL(decide(in));
}

// A failed lookup is forgotten once the request moves on (to the page up, or to nothing) or the
// connection changes: asking for the page again later, once it exists, must not be suppressed.
static void test_a_forgotten_unresolved_request_is_looked_up_again_once_the_page_exists(void) {
  ActivePageInputs connect = inputs("FMS", "FMS");
  connect.just_connected = true;
  ActivePageInputs disconnect = inputs("FMS", "FMS");
  disconnect.just_disconnected = true;
  const ActivePageInputs edges[] = {inputs("FMS", "FMS"), inputs("FMS", nullptr), connect,
                                    disconnect};
  for (const ActivePageInputs &edge : edges) {
    swipe_tiers_set(kSwipeTierCustom, nullptr, 0);
    TEST_ASSERT_NULL(decide(inputs("FMS", "late_page")));  // not there yet: remembered
    decide(edge);                                          // the request moved on
    swipe_tiers_set(kSwipeTierCustom, kCustom, 2);         // the page is registered meanwhile
    TEST_ASSERT_TRUE(eq(decide(inputs("FMS", "late_page")), "late_page"));
  }
}

// --- active_page_leave_candidates --------------------------------------------------------

static void expect_candidates(const ActivePageLeaveCandidates &got,
                              std::initializer_list<const char *> want) {
  TEST_ASSERT_EQUAL_UINT32(want.size(), got.count);
  size_t i = 0;
  for (const char *key : want) {
    TEST_ASSERT_TRUE(eq(got.keys[i], key));
    ++i;
  }
}

// BEHAVIOR: CONN-007
static void test_leaving_with_no_server_goes_to_the_splash_alone(void) {
  expect_candidates(active_page_leave_candidates(false, "FMS", "Pre-Match"), {"Connecting"});
  expect_candidates(active_page_leave_candidates(false, "", nullptr), {"Connecting"});
}

// BEHAVIOR: CONN-007
static void test_leaving_with_a_server_prefers_the_page_it_was_opened_over(void) {
  expect_candidates(active_page_leave_candidates(true, "FMS", "Field"),
                    {"FMS", "Field", "Pre-Match", "Connecting"});
}

// Opened over the splash, then a server came up: the splash is not a place to return to.
// BEHAVIOR: CONN-007
static void test_leaving_does_not_return_to_the_splash_it_was_opened_over(void) {
  expect_candidates(active_page_leave_candidates(true, "Connecting", "Field"),
                    {"Field", "Pre-Match", "Connecting"});
}

static void test_leaving_skips_missing_empty_and_held_keys(void) {
  expect_candidates(active_page_leave_candidates(true, nullptr, nullptr),
                    {"Pre-Match", "Connecting"});
  expect_candidates(active_page_leave_candidates(true, "", ""), {"Pre-Match", "Connecting"});
  // The held page is never where leaving it goes, whoever named it.
  expect_candidates(active_page_leave_candidates(true, "diagnostics", "diagnostics"),
                    {"Pre-Match", "Connecting"});
}

// --- the vanished page and the held key --------------------------------------------------

// BEHAVIOR: PAGE-004
static void test_a_vanished_page_gives_way_to_its_tiers_first_swipe_target(void) {
  swipe_tiers_set(kSwipeTierCameras, kCameras, 2);
  TEST_ASSERT_TRUE(eq(active_page_vanished_fallback(kSwipeTierCameras, "Cam:Gone"), "Cam:A"));
}

// BEHAVIOR: PAGE-004
static void test_a_vanished_page_in_an_empty_tier_gives_way_to_the_default_page(void) {
  TEST_ASSERT_TRUE(eq(active_page_vanished_fallback(kSwipeTierCameras, "Cam:Gone"), "Pre-Match"));
  TEST_ASSERT_TRUE(eq(active_page_vanished_fallback(kSwipeTierCustom, "late_page"), "Pre-Match"));
}

static void test_only_the_diagnostics_key_is_held(void) {
  TEST_ASSERT_TRUE(page_key_is_held("diagnostics"));
  TEST_ASSERT_FALSE(page_key_is_held("FMS"));
  TEST_ASSERT_FALSE(page_key_is_held("Connecting"));
  TEST_ASSERT_FALSE(page_key_is_held(""));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_disconnect_goes_to_the_connecting_splash);
  RUN_TEST(test_a_connect_goes_to_the_requested_page_when_it_exists);
  RUN_TEST(test_a_connect_with_no_usable_request_goes_to_the_default_page);
  RUN_TEST(test_a_connect_to_the_page_already_up_answers_with_it);
  RUN_TEST(test_a_new_request_for_another_page_moves_the_page);
  RUN_TEST(test_a_request_for_a_hidden_page_resolves_like_any_other);
  RUN_TEST(test_a_request_for_the_page_up_or_no_request_changes_nothing);
  RUN_TEST(test_requests_resolve_in_every_tier);
  RUN_TEST(test_an_unresolved_request_leaves_the_page_alone);
  RUN_TEST(test_an_unresolved_request_is_retried_only_after_the_page_set_changes);
  RUN_TEST(test_a_page_set_change_that_does_not_help_changes_nothing);
  RUN_TEST(test_a_different_unresolved_request_replaces_the_remembered_one);
  RUN_TEST(test_a_page_set_change_with_the_request_already_up_changes_nothing);
  RUN_TEST(test_a_forgotten_unresolved_request_is_looked_up_again_once_the_page_exists);
  RUN_TEST(test_leaving_with_no_server_goes_to_the_splash_alone);
  RUN_TEST(test_leaving_with_a_server_prefers_the_page_it_was_opened_over);
  RUN_TEST(test_leaving_does_not_return_to_the_splash_it_was_opened_over);
  RUN_TEST(test_leaving_skips_missing_empty_and_held_keys);
  RUN_TEST(test_a_vanished_page_gives_way_to_its_tiers_first_swipe_target);
  RUN_TEST(test_a_vanished_page_in_an_empty_tier_gives_way_to_the_default_page);
  RUN_TEST(test_only_the_diagnostics_key_is_held);
  RUN_TEST(test_an_excluded_default_page_is_stepped_past);
  return UNITY_END();
}
