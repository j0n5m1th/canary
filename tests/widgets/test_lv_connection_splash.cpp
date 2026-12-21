// LVConnectionSplash (the "Connecting" page's widget) against a REAL LVGL display and
// a local provider for its plain model (the LVConnectionSplashModel the page wiring
// hands it from src/diagnostics/connection_status.cpp on the board): it shows the title, the servers and the attempt
// line for each state; the server being tried is marked; in both a landscape-sized and a
// portrait-sized page every visible object stays inside the widget (nothing clipped or
// pushed off the 260 px page); it re-lays itself out when the page is resized; and it gives
// every LVGL object back when it is deleted.
//
// (BEHAVIOR tags are on each case; see docs/internals/behavior.md section 3a.)

#include "widgets/lv_connection_splash.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "lvgl.h"

extern "C" {
#include "unity.h"
}

namespace {

// The page area the page manager gives a 1x1 page: the screen minus the safe-area inset.
constexpr int32_t kLandscapeW = 436;
constexpr int32_t kLandscapeH = 222;
constexpr int32_t kPortraitW = 260;
constexpr int32_t kPortraitH = 398;

std::vector<uint16_t> g_framebuffer;
lv_display_t *g_display = nullptr;
uint32_t g_tick_ms = 0;
uint32_t tick_cb() {
  return g_tick_ms;
}
void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

lv_obj_t *make_cell(int32_t w, int32_t h) {
  lv_obj_t *cell = lv_obj_create(lv_screen_active());
  lv_obj_remove_style_all(cell);
  lv_obj_set_size(cell, w, h);
  lv_obj_set_pos(cell, 0, 0);
  return cell;
}

void settle() {
  lv_obj_update_layout(lv_screen_active());
  lv_refr_now(g_display);
}

void poll(LVConnectionSplash &splash) {
  g_tick_ms += 1000;
  splash.poll();
  settle();
}

bool is_hidden(lv_obj_t *obj) {
  return lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

lv_obj_t *find_label(lv_obj_t *obj, const char *text) {
  if (lv_obj_check_type(obj, &lv_label_class) && std::strcmp(lv_label_get_text(obj), text) == 0) {
    return obj;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    lv_obj_t *child = lv_obj_get_child(obj, static_cast<int32_t>(i));
    if (is_hidden(child)) {
      continue;
    }
    if (lv_obj_t *found = find_label(child, text)) {
      return found;
    }
  }
  return nullptr;
}

// The first visible label whose text starts with `prefix`.
lv_obj_t *find_label_starting(lv_obj_t *obj, const char *prefix) {
  if (lv_obj_check_type(obj, &lv_label_class) &&
      std::strncmp(lv_label_get_text(obj), prefix, std::strlen(prefix)) == 0) {
    return obj;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    lv_obj_t *child = lv_obj_get_child(obj, static_cast<int32_t>(i));
    if (is_hidden(child)) {
      continue;
    }
    if (lv_obj_t *found = find_label_starting(child, prefix)) {
      return found;
    }
  }
  return nullptr;
}

// Every visible descendant lies inside `root`'s area; returns the first one that does not (or null).
lv_obj_t *first_outside(lv_obj_t *root, lv_obj_t *obj, lv_area_t *where) {
  lv_area_t outer;
  lv_obj_get_coords(root, &outer);
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    lv_obj_t *child = lv_obj_get_child(obj, static_cast<int32_t>(i));
    if (is_hidden(child)) {
      continue;
    }
    lv_area_t a;
    lv_obj_get_coords(child, &a);
    if (a.x1 < outer.x1 || a.x2 > outer.x2 || a.y1 < outer.y1 || a.y2 > outer.y2) {
      *where = a;
      return child;
    }
    if (lv_obj_t *deeper = first_outside(root, child, where)) {
      return deeper;
    }
  }
  return nullptr;
}

void assert_everything_inside(LVConnectionSplash &splash, const char *what) {
  lv_area_t where = {};
  lv_obj_t *outside = first_outside(splash.object(), splash.object(), &where);
  lv_area_t root;
  lv_obj_get_coords(splash.object(), &root);
  char message[200];
  std::snprintf(message, sizeof(message),
                "%s: an object spills outside the splash (x %d..%d, y %d..%d; the splash is x "
                "%d..%d, y %d..%d)",
                what, static_cast<int>(where.x1), static_cast<int>(where.x2),
                static_cast<int>(where.y1), static_cast<int>(where.y2), static_cast<int>(root.x1),
                static_cast<int>(root.x2), static_cast<int>(root.y1), static_cast<int>(root.y2));
  TEST_ASSERT_NULL_MESSAGE(outside, message);
}

// The server rows (the children of the rows box, the root's third child).
lv_obj_t *rows_box(LVConnectionSplash &splash) {
  return lv_obj_get_child(splash.object(), 1);
}

size_t visible_rows(LVConnectionSplash &splash) {
  lv_obj_t *box = rows_box(splash);
  size_t n = 0;
  for (uint32_t i = 0; i < lv_obj_get_child_count(box); ++i) {
    if (!is_hidden(lv_obj_get_child(box, static_cast<int32_t>(i)))) {
      ++n;
    }
  }
  return n;
}

// Whether a row has the highlighted ("selected") look: an accent background.
bool is_highlighted(lv_obj_t *row) {
  return lv_obj_get_style_bg_opa(row, LV_PART_MAIN) == LV_OPA_COVER;
}

// The data the widget shows: the same plain model the board's page wiring
// fetches from src/diagnostics/connection_status.cpp, here scripted directly.
// By default the board is on its second candidate (usb1) of three, four
// attempts in, with the USB link up -- what the goldens and the fake use.
LVConnectionSplashModel default_model() {
  LVConnectionSplashModel s = {};
  s.usb_ready = true;
  s.candidate_count = 3;
  s.current = 1;
  s.attempt = 4;
  s.seconds_left = 5;
  s.state = LVConnectionSplashState::kRetrying;
  s.candidates[0].label = "systemcore-usb0";
  std::strcpy(s.candidates[0].ip, "172.27.0.1");
  s.candidates[1].label = "systemcore-usb1";
  std::strcpy(s.candidates[1].ip, "172.26.0.1");
  s.candidates[2].label = "dev-host-dhcp";
  std::strcpy(s.candidates[2].ip, "192.168.7.2");
  return s;
}

LVConnectionSplashModel g_model = default_model();

void fetch(LVConnectionSplashModel *out) {
  *out = g_model;
}

LVConnectionSplashModel worst_case() {
  LVConnectionSplashModel s = default_model();
  s.candidate_count = LVConnectionSplashModel::kMaxServers;
  s.current = 3;
  s.attempt = 4294967295u;
  s.seconds_left = 99;
  s.candidates[3].label = "a-very-long-server-name";  // 23 characters
  std::strcpy(s.candidates[3].ip, "255.255.255.255");
  return s;
}

}  // namespace

void setUp(void) {
  lv_obj_clean(lv_screen_active());
  g_model = default_model();
}

void tearDown(void) {}

// BEHAVIOR: CONN-003
static void test_it_shows_only_the_server_being_tried_and_follows_the_rotation(void) {
  lv_obj_t *cell = make_cell(kLandscapeW, kLandscapeH);
  LVConnectionSplash splash(cell, &fetch, 0);
  poll(splash);

  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "Connecting"));
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "No answer, retrying"));
  TEST_ASSERT_EQUAL_UINT(1, visible_rows(splash));
  TEST_ASSERT_NOT_NULL(
      find_label(splash.object(), "systemcore-usb1"));  // the default snapshot is on usb1
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "172.26.0.1"));
  TEST_ASSERT_NULL(find_label(splash.object(), "systemcore-usb0"));
  TEST_ASSERT_NULL(find_label(splash.object(), "dev-host-dhcp"));
  TEST_ASSERT_TRUE(is_highlighted(lv_obj_get_child(rows_box(splash), 0)));

  // The rotation moves on: the one row follows it.
  LVConnectionSplashModel s = default_model();
  s.current = 2;
  g_model = s;
  poll(splash);
  TEST_ASSERT_EQUAL_UINT(1, visible_rows(splash));
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "dev-host-dhcp"));
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "192.168.7.2"));
  TEST_ASSERT_NULL(find_label(splash.object(), "systemcore-usb1"));
}

// BEHAVIOR: CONN-005
static void test_it_shows_the_attempt_counter_and_follows_it(void) {
  lv_obj_t *cell = make_cell(kLandscapeW, kLandscapeH);
  LVConnectionSplash splash(cell, &fetch, 0);
  poll(splash);
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "Attempt 4 - next server in 5 s"));

  LVConnectionSplashModel s = default_model();
  s.attempt = 5;
  s.seconds_left = 3;
  g_model = s;
  poll(splash);
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "Attempt 5 - next server in 3 s"));
  TEST_ASSERT_NULL(find_label(splash.object(), "Attempt 4 - next server in 5 s"));
}

// BEHAVIOR: CONN-004
static void test_while_reconnecting_it_says_so_and_lists_only_the_connected_server(void) {
  lv_obj_t *cell = make_cell(kLandscapeW, kLandscapeH);
  LVConnectionSplash splash(cell, &fetch, 0);
  LVConnectionSplashModel s = default_model();
  s.reconnecting = true;
  s.current = 0;
  s.attempt = 3;
  s.seconds_left = 0;
  g_model = s;
  poll(splash);

  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "Reconnecting"));
  TEST_ASSERT_NULL(find_label(splash.object(), "Connecting"));
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "Attempt 3"));
  TEST_ASSERT_EQUAL_UINT(1, visible_rows(splash));
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "systemcore-usb0"));
  TEST_ASSERT_NULL(find_label(splash.object(), "systemcore-usb1"));
  TEST_ASSERT_TRUE(is_highlighted(lv_obj_get_child(rows_box(splash), 0)));

  // And back to the first-connection look.
  g_model = default_model();
  poll(splash);
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "Connecting"));
  TEST_ASSERT_EQUAL_UINT(1, visible_rows(splash));
}

// BEHAVIOR: CONN-002
static void test_without_a_usb_link_it_says_it_is_waiting_for_one(void) {
  lv_obj_t *cell = make_cell(kLandscapeW, kLandscapeH);
  LVConnectionSplash splash(cell, &fetch, 0);
  LVConnectionSplashModel s = default_model();
  s.usb_ready = false;
  s.attempt = 0;
  g_model = s;
  poll(splash);
  TEST_ASSERT_NOT_NULL(find_label(splash.object(), "Waiting for the USB link"));
  TEST_ASSERT_NULL(find_label_starting(splash.object(), "Attempt"));
  // Nothing is being tried yet, so no server is highlighted.
  lv_obj_t *box = rows_box(splash);
  for (uint32_t i = 0; i < lv_obj_get_child_count(box); ++i) {
    TEST_ASSERT_FALSE(is_highlighted(lv_obj_get_child(box, static_cast<int32_t>(i))));
  }
}

// BEHAVIOR: CONN-008
static void test_everything_fits_inside_a_landscape_page_in_every_state(void) {
  lv_obj_t *cell = make_cell(kLandscapeW, kLandscapeH);
  LVConnectionSplash splash(cell, &fetch, 0);
  poll(splash);  // the first layout pass sizes the splash, which picks its form
  TEST_ASSERT_EQUAL_INT(kLandscapeW, lv_obj_get_width(splash.object()));
  TEST_ASSERT_EQUAL_INT(LV_FLEX_FLOW_ROW, lv_obj_get_style_flex_flow(
                                              lv_obj_get_child(rows_box(splash), 0), LV_PART_MAIN));
  assert_everything_inside(splash, "landscape connecting");

  LVConnectionSplashModel s = worst_case();
  g_model = s;
  poll(splash);
  TEST_ASSERT_EQUAL_UINT(1, visible_rows(splash));
  assert_everything_inside(splash, "landscape, longest server text and attempt line");

  s.reconnecting = true;
  g_model = s;
  poll(splash);
  assert_everything_inside(splash, "landscape reconnecting");

  s = default_model();
  s.usb_ready = false;
  g_model = s;
  poll(splash);
  assert_everything_inside(splash, "landscape waiting for USB");
}

// BEHAVIOR: CONN-008
static void test_everything_fits_inside_a_portrait_page_in_every_state(void) {
  lv_obj_t *cell = make_cell(kPortraitW, kPortraitH);
  LVConnectionSplash splash(cell, &fetch, 0);
  poll(splash);  // the first layout pass sizes the splash, which picks its form
  TEST_ASSERT_EQUAL_INT(kPortraitW, lv_obj_get_width(splash.object()));
  TEST_ASSERT_EQUAL_INT(
      LV_FLEX_FLOW_COLUMN,
      lv_obj_get_style_flex_flow(lv_obj_get_child(rows_box(splash), 0), LV_PART_MAIN));
  assert_everything_inside(splash, "portrait connecting");

  LVConnectionSplashModel s = worst_case();
  g_model = s;
  poll(splash);
  TEST_ASSERT_EQUAL_UINT(1, visible_rows(splash));
  assert_everything_inside(splash, "portrait, longest server text and attempt line");

  s.reconnecting = true;
  g_model = s;
  poll(splash);
  assert_everything_inside(splash, "portrait reconnecting");

  s = default_model();
  s.usb_ready = false;
  g_model = s;
  poll(splash);
  assert_everything_inside(splash, "portrait waiting for USB");
}

// BEHAVIOR: CONN-008
static void test_it_re_lays_itself_out_when_the_page_is_rotated(void) {
  lv_obj_t *cell = make_cell(kLandscapeW, kLandscapeH);
  LVConnectionSplash splash(cell, &fetch, 0);
  poll(splash);
  lv_obj_t *first_row = lv_obj_get_child(rows_box(splash), 0);
  TEST_ASSERT_EQUAL_INT(LV_FLEX_FLOW_ROW, lv_obj_get_style_flex_flow(first_row, LV_PART_MAIN));

  // The display turns to portrait: the cell is resized and the widget follows.
  lv_obj_set_size(cell, kPortraitW, kPortraitH);
  poll(splash);
  TEST_ASSERT_EQUAL_INT(LV_FLEX_FLOW_COLUMN, lv_obj_get_style_flex_flow(first_row, LV_PART_MAIN));
  assert_everything_inside(splash, "after rotating to portrait");

  lv_obj_set_size(cell, kLandscapeW, kLandscapeH);
  poll(splash);
  TEST_ASSERT_EQUAL_INT(LV_FLEX_FLOW_ROW, lv_obj_get_style_flex_flow(first_row, LV_PART_MAIN));
  assert_everything_inside(splash, "after rotating back to landscape");
}

// BEHAVIOR: CONN-008
static void test_the_spinner_is_a_spinner_and_is_not_clickable(void) {
  lv_obj_t *cell = make_cell(kLandscapeW, kLandscapeH);
  LVConnectionSplash splash(cell, &fetch, 0);
  lv_obj_t *head = lv_obj_get_child(splash.object(), 0);
  lv_obj_t *spinner = lv_obj_get_child(head, 0);
  TEST_ASSERT_TRUE(lv_obj_check_type(spinner, &lv_spinner_class));
  TEST_ASSERT_FALSE(lv_obj_has_flag(spinner, LV_OBJ_FLAG_CLICKABLE));
}

// BEHAVIOR: CONN-008
static void test_building_and_deleting_it_leaks_nothing_from_the_lvgl_pool(void) {
  lv_obj_t *cell = make_cell(kLandscapeW, kLandscapeH);
  {
    LVConnectionSplash warm_up(cell, &fetch, 0);  // first-time allocations (styles, fonts' caches)
    poll(warm_up);
  }
  lv_mem_monitor_t before;
  lv_mem_monitor(&before);
  for (int i = 0; i < 25; ++i) {
    auto *splash = new LVConnectionSplash(cell, &fetch, 0);
    g_model = (i % 2 ? worst_case() : default_model());
    poll(*splash);
    delete splash;
  }
  lv_mem_monitor_t after;
  lv_mem_monitor(&after);
  TEST_ASSERT_EQUAL_UINT_MESSAGE(
      before.free_size, after.free_size,
      "building and deleting the splash changed the LVGL pool's free bytes");
  TEST_ASSERT_EQUAL_UINT32(0, lv_obj_get_child_count(cell));
}

int main(void) {
  lv_init();
  lv_tick_set_cb(tick_cb);
  g_display = lv_display_create(456, 456);
  g_framebuffer.assign(static_cast<size_t>(456) * 456, 0);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(g_display, g_framebuffer.data(), nullptr,
                         static_cast<uint32_t>(g_framebuffer.size() * sizeof(uint16_t)),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(g_display, flush_cb);

  UNITY_BEGIN();
  RUN_TEST(test_it_shows_only_the_server_being_tried_and_follows_the_rotation);
  RUN_TEST(test_it_shows_the_attempt_counter_and_follows_it);
  RUN_TEST(test_while_reconnecting_it_says_so_and_lists_only_the_connected_server);
  RUN_TEST(test_without_a_usb_link_it_says_it_is_waiting_for_one);
  RUN_TEST(test_everything_fits_inside_a_landscape_page_in_every_state);
  RUN_TEST(test_everything_fits_inside_a_portrait_page_in_every_state);
  RUN_TEST(test_it_re_lays_itself_out_when_the_page_is_rotated);
  RUN_TEST(test_the_spinner_is_a_spinner_and_is_not_clickable);
  RUN_TEST(test_building_and_deleting_it_leaks_nothing_from_the_lvgl_pool);
  return UNITY_END();
}
