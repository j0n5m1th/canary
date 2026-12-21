// Host-side test of the Mounted page module (pages/mounted_page.h) through its interface: mount, unmount,
// swap and relayout against a REAL LVGL display, the real widget classes and the real refcounted
// subscription set (fake_networktables_ws.c backs nt4_subscribe() with nt4/nt4_subscriptions.c).
// The page manager's own tests (test_page_activation_memory.cpp) cover which page is up and when; this
// covers that building and tearing one down keeps the subscription rule: give back exactly what was
// granted, nothing more.
//
// A "witness" is a reference this test holds on a topic across a mount: the page's release must leave
// it (an over-release would drop it), and once the witness lets go the topic must be gone (a leak
// would keep it).

#include <cstdio>
#include <string>
#include <vector>

#include "lvgl.h"

#include "board/board_info.h"
#include "diagnostics/diagnostics.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_subscriptions.h"
#include "pages/mounted_page.h"
#include "pages/page_manager.h"

#include "fake_networktables_ws.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kScreenWidth = canary_board_info().default_width;
constexpr int32_t kScreenHeight = canary_board_info().default_height;

std::vector<uint16_t> g_framebuffer;
lv_obj_t *g_screen = nullptr;

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

uint32_t tick_cb() {
  return 0;
}

// A page with a command button (reads "<topic>/running", never its own topic), a selectable (reads
// "<base>/"), a field (two topics), a numeric reading and a local kind that reads no topic.
WidgetDescriptor g_mixed_widgets[] = {
    {"/M/Pose", "Field", WidgetType::kNT4Field, 0, 0, 2, 2},
    {"/M/Cmd", "Cmd", WidgetType::kNT4CommandButton, 2, 0, 2, 1},
    {"/M/Num", "Num", WidgetType::kNT4NumericKeyValue, 2, 1, 2, 1},
    {"/Tunables/Mixed Selectable", "Sel", WidgetType::kNT4Selectable, 0, 2, 4, 1},
    {nullptr, "Local", WidgetType::kLocalKeyValue, 0, 3, 4, 1, diagnostics_provide_usb_ip},
};
const PageDescriptor g_mixed_page = {"mixed", 4, 4, g_mixed_widgets, 5};
const char *const kMixedTopics[] = {"/M/Pose", "/DriverStation/IsRedAlliance", "/M/Cmd/running",
                                    "/M/Num", "/Tunables/Mixed Selectable/"};

WidgetDescriptor g_a_widgets[] = {
    {"/A/One", "One", WidgetType::kNT4NumericKeyValue, 0, 0, 1, 1},
    {"/A/Two", "Two", WidgetType::kNT4StringKeyValue, 1, 0, 1, 1},
};
const PageDescriptor g_page_a = {"A", 2, 1, g_a_widgets, 2};
const char *const kATopics[] = {"/A/One", "/A/Two"};

WidgetDescriptor g_b_widgets[] = {
    {"/B/One", "One", WidgetType::kNT4NumericKeyValue, 0, 0, 1, 1},
    {"/B/Cmd", "Cmd", WidgetType::kNT4CommandButton, 1, 0, 1, 1},
    {"/B/Two", "Two", WidgetType::kNT4StringKeyValue, 2, 0, 1, 1},
};
const PageDescriptor g_page_b = {"B", 3, 1, g_b_widgets, 3};
const char *const kBTopics[] = {"/B/One", "/B/Cmd/running", "/B/Two"};

template <size_t N>
void witness_hold(const char *const (&topics)[N]) {
  for (const char *topic : topics) {
    TEST_ASSERT_TRUE(nt4_subscribe(topic));
  }
}

template <size_t N>
void witness_release(const char *const (&topics)[N]) {
  for (const char *topic : topics) {
    nt4_unsubscribe(topic);
  }
}

template <size_t N>
void expect_held(const char *const (&topics)[N], bool held, const char *what) {
  for (const char *topic : topics) {
    char message[96];
    std::snprintf(message, sizeof(message), "%s: '%s'", what, topic);
    TEST_ASSERT_EQUAL_MESSAGE(held, nt4_subscriptions_contains(topic), message);
  }
}

bool nothing_is_mounted() {
  const MountedPage &page = mounted_page::g_page;
  return page.descriptor == nullptr && page.container == nullptr && page.widget_count == 0 &&
         !page.has_auto_selectable && !page.keeps_display_awake && page.can_slide;
}

}  // namespace

void setUp() {
  fake_nt4_clear_all_strings();
  fake_nt4_set_string_publisher_pool_full(false);
}

void tearDown() {
  mounted_page::unmount();
}

// BEHAVIOR: PAGE-001, SUB-001
static void test_mounting_and_unmounting_leaves_every_refcount_where_it_started(void) {
  const size_t idle = fake_nt4_subscription_count();
  witness_hold(kMixedTopics);
  TEST_ASSERT_EQUAL_size_t(idle + 5, fake_nt4_subscription_count());

  TEST_ASSERT_TRUE(mounted_page::mount(&g_mixed_page, g_screen, 0));
  TEST_ASSERT_EQUAL_size_t(5, mounted_page::g_page.widget_count);
  TEST_ASSERT_NOT_NULL(mounted_page::g_page.container);
  // The page joined the witness's references: no new slot, but a second reference each.
  TEST_ASSERT_EQUAL_size_t(idle + 5, fake_nt4_subscription_count());

  mounted_page::unmount();
  TEST_ASSERT_TRUE(nothing_is_mounted());
  expect_held(kMixedTopics, true, "the page released more than it took");
  witness_release(kMixedTopics);
  expect_held(kMixedTopics, false, "the page kept a reference after unmount");
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
}

// BEHAVIOR: SUB-001
static void test_a_page_holds_exactly_its_topics_while_mounted(void) {
  const size_t idle = fake_nt4_subscription_count();
  TEST_ASSERT_TRUE(mounted_page::mount(&g_mixed_page, g_screen, 0));
  expect_held(kMixedTopics, true, "a topic the page reads is not subscribed");
  // Its field's two topics, the button's "/running", the selectable's prefix, the number: five
  // distinct names, and none for the local kind or the descriptor topics a widget derives from.
  TEST_ASSERT_EQUAL_size_t(idle + 5, fake_nt4_subscription_count());
  TEST_ASSERT_FALSE(nt4_subscriptions_contains("/M/Cmd"));
  TEST_ASSERT_FALSE(nt4_subscriptions_contains("/Tunables/Mixed Selectable"));
  mounted_page::unmount();
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
}

// BEHAVIOR: SUB-002
static void test_a_full_set_refuses_some_and_unmount_releases_only_what_was_granted(void) {
  const size_t idle = fake_nt4_subscription_count();
  // Leave room for only three of the page's five topics.
  std::vector<std::string> fillers;
  while (fake_nt4_subscription_count() + 3 < NT4_MAX_SUBSCRIPTIONS) {
    fillers.push_back("/Fill/" + std::to_string(fillers.size()));
    TEST_ASSERT_TRUE(nt4_subscribe(fillers.back().c_str()));
  }
  TEST_ASSERT_TRUE(mounted_page::mount(&g_mixed_page, g_screen, 0));
  TEST_ASSERT_EQUAL_size_t(NT4_MAX_SUBSCRIPTIONS, fake_nt4_subscription_count());
  size_t granted = 0;
  for (const char *topic : kMixedTopics) {
    granted += nt4_subscriptions_contains(topic) ? 1u : 0u;
  }
  TEST_ASSERT_EQUAL_size_t(3, granted);

  // Slots free up and a bystander takes every one of the page's names, the refused ones included:
  // the refused names are now the bystander's alone.
  for (const std::string &filler : fillers) {
    nt4_unsubscribe(filler.c_str());
  }
  witness_hold(kMixedTopics);
  mounted_page::unmount();
  expect_held(kMixedTopics, true, "unmount released a reference the page never held");
  witness_release(kMixedTopics);
  expect_held(kMixedTopics, false, "a granted reference leaked");
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
}

// BEHAVIOR: PAGE-001, SUB-001
static void test_a_swap_holds_exactly_the_new_pages_topics(void) {
  const size_t idle = fake_nt4_subscription_count();
  TEST_ASSERT_TRUE(mounted_page::swap(g_screen, 0, &g_page_a));
  expect_held(kATopics, true, "page A's topics after mounting it");
  TEST_ASSERT_EQUAL_size_t(idle + 2, fake_nt4_subscription_count());

  TEST_ASSERT_TRUE(mounted_page::swap(g_screen, 0, &g_page_b));
  expect_held(kATopics, false, "page A's topics after the swap to B");
  expect_held(kBTopics, true, "page B's topics after the swap to B");
  TEST_ASSERT_EQUAL_size_t(idle + 3, fake_nt4_subscription_count());
  TEST_ASSERT_EQUAL_PTR(&g_page_b, mounted_page::g_page.descriptor);
  TEST_ASSERT_EQUAL_size_t(3, mounted_page::g_page.widget_count);

  mounted_page::unmount();
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
}

// BEHAVIOR: PAGE-001, SUB-001
static void test_an_in_place_swap_holds_the_same_topics_once(void) {
  const size_t idle = fake_nt4_subscription_count();
  witness_hold(kATopics);
  TEST_ASSERT_TRUE(mounted_page::swap(g_screen, 0, &g_page_a));
  lv_obj_t *first_container = mounted_page::g_page.container;
  TEST_ASSERT_TRUE(mounted_page::swap(g_screen, 0, &g_page_a));
  TEST_ASSERT_NOT_NULL(first_container);
  TEST_ASSERT_EQUAL_PTR(&g_page_a, mounted_page::g_page.descriptor);
  TEST_ASSERT_EQUAL_size_t(2, mounted_page::g_page.widget_count);
  expect_held(kATopics, true, "A to A");

  mounted_page::unmount();
  expect_held(kATopics, true, "the in-place swap over-released");
  witness_release(kATopics);
  expect_held(kATopics, false, "the in-place swap leaked");
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
}

// BEHAVIOR: PAGE-001, SUB-001
static void test_a_page_with_an_invalid_grid_mounts_nothing_and_leaves_nothing_behind(void) {
  const size_t idle = fake_nt4_subscription_count();
  static const PageDescriptor too_wide = {"too_wide", PAGE_MANAGER_MAX_GRID_COLS + 1, 1,
                                          g_a_widgets, 2};
  static const PageDescriptor no_rows = {"no_rows", 1, 0, g_a_widgets, 2};

  TEST_ASSERT_FALSE(mounted_page::mount(nullptr, g_screen, 0));
  TEST_ASSERT_TRUE(nothing_is_mounted());

  TEST_ASSERT_TRUE(mounted_page::swap(g_screen, 0, &g_page_a));
  const uint32_t children = lv_obj_get_child_count(g_screen);
  TEST_ASSERT_FALSE(mounted_page::swap(g_screen, 0, &too_wide));
  // The previous page is gone and the refused one built nothing: no container, no subscriptions.
  TEST_ASSERT_TRUE(nothing_is_mounted());
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
  TEST_ASSERT_EQUAL_UINT32(children - 1, lv_obj_get_child_count(g_screen));

  TEST_ASSERT_FALSE(mounted_page::mount(&no_rows, g_screen, 0));
  TEST_ASSERT_TRUE(nothing_is_mounted());
  TEST_ASSERT_EQUAL_size_t(idle, fake_nt4_subscription_count());
}

namespace {

struct StepLog {
  bool ran = false;
  size_t widgets_at_step = 99;
  const PageDescriptor *page_at_step = &g_page_a;
  size_t subscriptions_at_step = 0;
};

const PageDescriptor *between_step(const void *ctx) {
  auto *log = const_cast<StepLog *>(static_cast<const StepLog *>(ctx));
  log->ran = true;
  log->widgets_at_step = mounted_page::g_page.widget_count;
  log->page_at_step = mounted_page::g_page.descriptor;
  log->subscriptions_at_step = fake_nt4_subscription_count();
  return &g_page_b;
}

}  // namespace

// BEHAVIOR: PAGE-001
static void test_the_between_step_runs_after_unmount_and_before_mount(void) {
  const size_t idle = fake_nt4_subscription_count();
  TEST_ASSERT_TRUE(mounted_page::swap(g_screen, 0, &g_page_a));

  StepLog log;
  TEST_ASSERT_TRUE(mounted_page::swap(g_screen, 0, between_step, &log));
  TEST_ASSERT_TRUE(log.ran);
  TEST_ASSERT_EQUAL_size_t(0, log.widgets_at_step);
  TEST_ASSERT_NULL(log.page_at_step);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(idle, log.subscriptions_at_step,
                                   "page A was still subscribed when the step ran");
  TEST_ASSERT_EQUAL_PTR(&g_page_b, mounted_page::g_page.descriptor);
  expect_held(kBTopics, true, "the page the step named");
}

namespace {

constexpr GridCell kPortraitCells[] = {{0, 0, 1, 1}, {0, 1, 1, 1}};
const PageDescriptor g_turnable_page = {"turnable", 2, 1, g_a_widgets, 2, 1, 2, kPortraitCells};

}  // namespace

// BEHAVIOR: PAGE-001
static void test_relayout_turns_a_page_with_a_portrait_layout_and_only_that_page(void) {
  TEST_ASSERT_TRUE(mounted_page::mount(&g_turnable_page, g_screen, 0));
  TEST_ASSERT_TRUE(mounted_page::g_page.has_portrait);
  TEST_ASSERT_FALSE(mounted_page::g_page.layout_is_portrait);  // the host display is landscape
  const size_t widgets = mounted_page::g_page.widget_count;
  mounted_page::relayout(true);
  TEST_ASSERT_TRUE(mounted_page::g_page.layout_is_portrait);
  TEST_ASSERT_EQUAL_size_t(widgets, mounted_page::g_page.widget_count);
  mounted_page::relayout(false);
  TEST_ASSERT_FALSE(mounted_page::g_page.layout_is_portrait);

  TEST_ASSERT_TRUE(mounted_page::swap(g_screen, 0, &g_page_a));  // no portrait layout
  TEST_ASSERT_FALSE(mounted_page::g_page.has_portrait);
  mounted_page::relayout(true);
  TEST_ASSERT_FALSE(mounted_page::g_page.layout_is_portrait);
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  lv_display_t *display = lv_display_create(kScreenWidth, kScreenHeight);
  g_framebuffer.assign(static_cast<size_t>(kScreenWidth) * static_cast<size_t>(kScreenHeight), 0);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);
  g_screen = lv_screen_active();

  UNITY_BEGIN();
  RUN_TEST(test_mounting_and_unmounting_leaves_every_refcount_where_it_started);
  RUN_TEST(test_a_page_holds_exactly_its_topics_while_mounted);
  RUN_TEST(test_a_full_set_refuses_some_and_unmount_releases_only_what_was_granted);
  RUN_TEST(test_a_swap_holds_exactly_the_new_pages_topics);
  RUN_TEST(test_an_in_place_swap_holds_the_same_topics_once);
  RUN_TEST(test_a_page_with_an_invalid_grid_mounts_nothing_and_leaves_nothing_behind);
  RUN_TEST(test_the_between_step_runs_after_unmount_and_before_mount);
  RUN_TEST(test_relayout_turns_a_page_with_a_portrait_layout_and_only_that_page);
  return UNITY_END();
}
