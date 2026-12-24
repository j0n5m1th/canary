// NT4NumberBar and NT4RadialGauge against the NT4 fake and a real LVGL display: both read their topic
// as a double, else an int, only when its value generation moved and the rate limiter allows, and
// ignore a topic that has no value. They share one poll() (nt4_numeric_gauge.h), so every case runs on both.

#include <cstdint>
#include <cstring>
#include <string>

#include "fake_networktables_ws.h"
#include "lvgl.h"
#include "nt4_widgets/nt4_bandwidth_view.h"
#include "nt4_widgets/nt4_number_bar.h"
#include "nt4_widgets/nt4_radial_gauge.h"
#include "pico/time.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kWidth = 456;
constexpr int32_t kHeight = 280;
constexpr char kTopic[] = "/test/Gauge";
constexpr char kOtherTopic[] = "/test/Other";

uint16_t g_framebuffer[kWidth * kHeight];

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

// Every label's text under `obj`, joined with '|'.
void collect_text(lv_obj_t *obj, std::string *out) {
  if (lv_obj_check_type(obj, &lv_label_class)) {
    out->append(lv_label_get_text(obj));
    out->push_back('|');
  }
  const uint32_t count = lv_obj_get_child_count(obj);
  for (uint32_t i = 0; i < count; ++i) {
    collect_text(lv_obj_get_child(obj, static_cast<int32_t>(i)), out);
  }
}

std::string text_of(lv_obj_t *obj) {
  std::string out;
  collect_text(obj, &out);
  return out;
}

bool shows(lv_obj_t *obj, const char *needle) {
  return text_of(obj).find(needle) != std::string::npos;
}

// Past the rate limit (200 ms) and the idle refresh, so the next poll may take a changed value.
void let_the_limiter_open() {
  fake_advance_time_ms(300);
}

template <class Widget>
void value_arrives_as_a_double() {
  fake_nt4_clear_numeric_values();
  Widget w(lv_screen_active(), "Key", kTopic, {0.0, 100.0, 1});
  w.poll();  // no value yet: nothing to show
  TEST_ASSERT_FALSE(shows(w.object(), "42.5"));
  let_the_limiter_open();
  fake_nt4_set_numeric_values(kTopic, true, 42.5, false, 0);
  w.poll();
  TEST_ASSERT_TRUE_MESSAGE(shows(w.object(), "42.5"), text_of(w.object()).c_str());
}

template <class Widget>
void an_int_only_topic_is_shown() {
  Widget w(lv_screen_active(), "Key", kTopic, {0.0, 100.0, 1});
  w.poll();
  let_the_limiter_open();
  fake_nt4_set_numeric_values(kTopic, false, 0.0, true, 7);
  w.poll();
  TEST_ASSERT_TRUE_MESSAGE(shows(w.object(), "7.0"), text_of(w.object()).c_str());
}

template <class Widget>
void a_double_wins_over_an_int() {
  Widget w(lv_screen_active(), "Key", kTopic, {0.0, 100.0, 1});
  w.poll();
  let_the_limiter_open();
  fake_nt4_set_numeric_values(kTopic, true, 12.5, true, 99);
  w.poll();
  TEST_ASSERT_TRUE(shows(w.object(), "12.5"));
  TEST_ASSERT_FALSE(shows(w.object(), "99"));
}

template <class Widget>
void a_change_inside_the_rate_limit_waits() {
  Widget w(lv_screen_active(), "Key", kTopic, {0.0, 100.0, 1});
  w.poll();
  let_the_limiter_open();
  fake_nt4_set_numeric_values(kTopic, true, 10.0, false, 0);
  w.poll();
  TEST_ASSERT_TRUE(shows(w.object(), "10.0"));
  fake_nt4_set_numeric_values(kTopic, true, 20.0, false, 0);
  w.poll();  // the generation moved, but not 200 ms after the last change
  TEST_ASSERT_TRUE(shows(w.object(), "10.0"));
  TEST_ASSERT_FALSE(shows(w.object(), "20.0"));
  let_the_limiter_open();
  w.poll();
  TEST_ASSERT_TRUE(shows(w.object(), "20.0"));
}

template <class Widget>
void another_topics_value_is_ignored() {
  Widget w(lv_screen_active(), "Key", kTopic, {0.0, 100.0, 1});
  w.poll();
  let_the_limiter_open();
  fake_nt4_set_numeric_values(kOtherTopic, true, 55.5, false, 0);
  w.poll();
  let_the_limiter_open();
  w.poll();
  TEST_ASSERT_FALSE(shows(w.object(), "55.5"));
}

template <class Widget>
void the_unit_is_appended() {
  Widget w(lv_screen_active(), "Key", kTopic, {0.0, 100.0, 1});
  w.set_unit(" rpm");
  w.poll();
  let_the_limiter_open();
  fake_nt4_set_numeric_values(kTopic, true, 30.0, false, 0);
  w.poll();
  TEST_ASSERT_TRUE_MESSAGE(shows(w.object(), "30.0 rpm"), text_of(w.object()).c_str());
}

bool s_have_reading;

bool bandwidth_source(double *mbps) {
  *mbps = 3.5;
  return s_have_reading;
}

lv_obj_t *find_bar(lv_obj_t *obj) {
  if (lv_obj_check_type(obj, &lv_bar_class)) {
    return obj;
  }
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    if (lv_obj_t *found = find_bar(lv_obj_get_child(obj, static_cast<int32_t>(i)))) {
      return found;
    }
  }
  return nullptr;
}

}  // namespace

void setUp(void) {
  fake_nt4_clear_numeric_values();
}
void tearDown(void) {}

static void test_number_bar_shows_a_double(void) {
  value_arrives_as_a_double<NT4NumberBar>();
}
static void test_radial_gauge_shows_a_double(void) {
  value_arrives_as_a_double<NT4RadialGauge>();
}
static void test_number_bar_shows_an_int_only_topic(void) {
  an_int_only_topic_is_shown<NT4NumberBar>();
}
static void test_radial_gauge_shows_an_int_only_topic(void) {
  an_int_only_topic_is_shown<NT4RadialGauge>();
}
static void test_number_bar_prefers_the_double(void) {
  a_double_wins_over_an_int<NT4NumberBar>();
}
static void test_radial_gauge_prefers_the_double(void) {
  a_double_wins_over_an_int<NT4RadialGauge>();
}
static void test_number_bar_waits_out_the_rate_limit(void) {
  a_change_inside_the_rate_limit_waits<NT4NumberBar>();
}
static void test_radial_gauge_waits_out_the_rate_limit(void) {
  a_change_inside_the_rate_limit_waits<NT4RadialGauge>();
}
static void test_number_bar_ignores_another_topic(void) {
  another_topics_value_is_ignored<NT4NumberBar>();
}
static void test_radial_gauge_ignores_another_topic(void) {
  another_topics_value_is_ignored<NT4RadialGauge>();
}
static void test_number_bar_appends_the_unit(void) {
  the_unit_is_appended<NT4NumberBar>();
}
static void test_radial_gauge_appends_the_unit(void) {
  the_unit_is_appended<NT4RadialGauge>();
}

// NT4BandwidthView reading one of the board's own sources (the radio): no reading, no old number.
// BEHAVIOR: RADIO-SHOW-001
static void test_bandwidth_view_clears_when_its_source_has_no_reading(void) {
  NT4BandwidthView view(lv_screen_active(), "Bandwidth", "");
  view.set_source(bandwidth_source);
  s_have_reading = true;
  view.poll();
  lv_obj_t *bar = find_bar(view.object());
  TEST_ASSERT_NOT_NULL(bar);
  TEST_ASSERT_TRUE(shows(view.object(), "3.50"));
  TEST_ASSERT_TRUE(lv_bar_get_value(bar) > 0);

  s_have_reading = false;
  let_the_limiter_open();
  view.poll();
  TEST_ASSERT_TRUE_MESSAGE(shows(view.object(), "--"), text_of(view.object()).c_str());
  TEST_ASSERT_EQUAL_INT32(0, lv_bar_get_value(bar));

  s_have_reading = true;
  let_the_limiter_open();
  view.poll();
  TEST_ASSERT_TRUE(shows(view.object(), "3.50"));
}

int main(void) {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return 0; });
  lv_display_t *display = lv_display_create(kWidth, kHeight);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer, nullptr, sizeof(g_framebuffer),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  UNITY_BEGIN();
  RUN_TEST(test_number_bar_shows_a_double);
  RUN_TEST(test_radial_gauge_shows_a_double);
  RUN_TEST(test_number_bar_shows_an_int_only_topic);
  RUN_TEST(test_radial_gauge_shows_an_int_only_topic);
  RUN_TEST(test_number_bar_prefers_the_double);
  RUN_TEST(test_radial_gauge_prefers_the_double);
  RUN_TEST(test_number_bar_waits_out_the_rate_limit);
  RUN_TEST(test_radial_gauge_waits_out_the_rate_limit);
  RUN_TEST(test_number_bar_ignores_another_topic);
  RUN_TEST(test_radial_gauge_ignores_another_topic);
  RUN_TEST(test_number_bar_appends_the_unit);
  RUN_TEST(test_radial_gauge_appends_the_unit);
  RUN_TEST(test_bandwidth_view_clears_when_its_source_has_no_reading);
  return UNITY_END();
}
