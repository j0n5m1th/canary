// NT4CameraStream's captions against the fake stream (which models camera_stream.h's memory
// rule: reserve, release, and a timed-out release that strands the memory): a pool too small for
// the decoder's state and the frame pair leaves "Camera: out of memory", a stranded stream leaves
// "Camera: restart needed" on every later page, and a stream is only opened once memory is
// reserved. The ownership rule itself lives in camera_stream.cpp and has no host test (lwIP and
// core1); the fake pins the contract the widget relies on.
//
// BEHAVIOR: CAM-DISP-015

#include <cstring>
#include <string>

#include "board/board_info.h"
#include "camera/camera_jpeg.h"
#include "camera/camera_layout.h"
#include "fake_camera_stream.h"
#include "pico/time.h"
#include "lvgl.h"
#include "nt4_widgets/nt4_camera_stream.h"

extern "C" {
#include "unity.h"
}

namespace {

constexpr int32_t kWidth = canary_board_info().default_width;
constexpr int32_t kHeight = canary_board_info().default_height;
uint16_t g_framebuffer[kWidth * kHeight];

void flush_cb(lv_display_t *display, const lv_area_t *, uint8_t *) {
  lv_display_flush_ready(display);
}

size_t pool_free() {
  lv_mem_monitor_t mon;
  lv_mem_monitor(&mon);
  return mon.free_size;
}

const char *caption(NT4CameraStream &stream) {
  return lv_label_get_text(lv_obj_get_child(stream.object(), 0));
}

// Takes pool memory in small pieces until about `target_free` bytes are left; give_back_pool()
// returns it.
void *g_squeeze[512];
size_t g_squeeze_count = 0;

void squeeze_pool_to(size_t target_free) {
  while (pool_free() > target_free && g_squeeze_count < 512) {
    void *piece = lv_malloc(256);
    if (piece == nullptr) {
      break;
    }
    g_squeeze[g_squeeze_count++] = piece;
  }
}

void give_back_pool() {
  while (g_squeeze_count > 0) {
    lv_free(g_squeeze[--g_squeeze_count]);
  }
}

// Gives the widget a size and polls once so it asks the stream to open.
void lay_out_and_poll(NT4CameraStream &stream) {
  lv_obj_set_size(stream.object(), kWidth, kHeight);
  lv_obj_update_layout(stream.object());
  stream.poll();
}

}  // namespace

void setUp(void) {
  fake_camera_stream_reset();
}
void tearDown(void) {}

static void test_destroying_after_an_idle_close_frees_the_frame_buffers(void) {
  lv_obj_t *screen = lv_screen_active();
  const size_t before = pool_free();
  {
    NT4CameraStream stream(screen, "Cam", "");
    TEST_ASSERT_LESS_THAN_size_t_MESSAGE(before - 2 * 8 * 1024, pool_free(),
                                         "the widget did not allocate a frame pair");
    TEST_ASSERT_NOT_NULL_MESSAGE(fake_camera_jpeg_workspace(),
                                 "the decoder got no workspace on open");
    lay_out_and_poll(stream);
    TEST_ASSERT_EQUAL_INT(1, fake_camera_stream_open_count());
    TEST_ASSERT_TRUE_MESSAGE(fake_camera_stream_opened_with_workspace(),
                             "the stream opened before the decoder had its workspace");
  }
  // A few bytes of allocator bookkeeping may differ; a frame pair is at least 16 KiB.
  TEST_ASSERT_GREATER_OR_EQUAL_size_t_MESSAGE(
      before - 256, pool_free(), "an idle close left the buffers or workspace allocated");
  TEST_ASSERT_NULL_MESSAGE(fake_camera_jpeg_workspace(),
                           "the decoder still points at freed memory");
}

static void test_a_pool_too_small_for_the_decoder_leaves_a_caption_and_nothing_allocated(void) {
  lv_obj_t *screen = lv_screen_active();
  const size_t before = pool_free();
  squeeze_pool_to(camera_jpeg_workspace_size() - 4 * 1024);
  {
    NT4CameraStream stream(screen, "Cam", "");
    TEST_ASSERT_EQUAL_STRING("Camera: out of memory", caption(stream));
    TEST_ASSERT_NULL(fake_camera_jpeg_workspace());
    lay_out_and_poll(stream);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, fake_camera_stream_open_count(),
                                  "a stream opened with no decoder workspace");
  }
  give_back_pool();
  TEST_ASSERT_GREATER_OR_EQUAL_size_t(before - 256, pool_free());
}

static void test_a_pool_with_room_for_the_decoder_but_no_frames_gives_the_decoder_back(void) {
  lv_obj_t *screen = lv_screen_active();
  const size_t before = pool_free();
  squeeze_pool_to(camera_jpeg_workspace_size() + 8 * 1024);
  {
    NT4CameraStream stream(screen, "Cam", "");
    TEST_ASSERT_EQUAL_STRING("Camera: out of memory", caption(stream));
    TEST_ASSERT_NULL_MESSAGE(fake_camera_jpeg_workspace(),
                             "the decoder kept a workspace for a page that cannot stream");
    lay_out_and_poll(stream);
    TEST_ASSERT_EQUAL_INT(0, fake_camera_stream_open_count());
  }
  give_back_pool();
  TEST_ASSERT_GREATER_OR_EQUAL_size_t(before - 256, pool_free());
}

static void test_a_second_page_opens_normally_after_clean_closes(void) {
  lv_obj_t *screen = lv_screen_active();
  {
    NT4CameraStream first(screen, "A", "");
  }
  NT4CameraStream second(screen, "B", "");
  lay_out_and_poll(second);
  TEST_ASSERT_EQUAL_STRING("B", caption(second));
  TEST_ASSERT_EQUAL_INT(1, fake_camera_stream_open_count());
}

// The pool fits the largest pair (16 KiB each) beside the decoder state; a change here is a
// change to the largest JPEG a camera page can show. Runs first: later tests leave the pool
// fragmented, which picks a smaller size.
static void test_the_frame_buffers_are_16_kib_each_beside_the_decoder_state(void) {
  lv_obj_t *screen = lv_screen_active();
  NT4CameraStream stream(screen, "Cam", "");
  lay_out_and_poll(stream);
  TEST_ASSERT_EQUAL_INT(1, fake_camera_stream_open_count());
  TEST_ASSERT_EQUAL_UINT32_MESSAGE(16384, (uint32_t)camera_stream_frame_capacity(),
                                   "the camera frame buffer size changed");
}

static void test_a_url_change_while_core1_is_still_decoding_is_refused_then_retried(void) {
  lv_obj_t *screen = lv_screen_active();
  char url[64] = "http://10.0.0.2:1181/?action=stream";
  NT4CameraStream stream(screen, "Cam", "");
  stream.set_url_source(url);
  lay_out_and_poll(stream);
  TEST_ASSERT_EQUAL_INT(1, fake_camera_stream_open_count());

  fake_camera_stream_set_close_result(false);  // core1 is still in a frame of the old stream
  snprintf(url, sizeof url, "%s", "http://10.0.0.3:1181/?action=stream");
  fake_advance_time_ms(1200);
  stream.poll();
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, fake_camera_stream_open_count(),
                                "the buffers were handed to a new stream while core1 held them");
  TEST_ASSERT_NOT_NULL_MESSAGE(strstr(caption(stream), "Core1 busy"),
                               "a refused open left no message on the caption");

  fake_camera_stream_set_close_result(true);  // core1 finished: the next check opens it
  fake_advance_time_ms(200);
  stream.poll();
  TEST_ASSERT_EQUAL_INT(2, fake_camera_stream_open_count());
}

// Skipped frames are visible on the caption (the stream's oversize counter), and the warning
// clears on its own. The widget reads the stats at every 100 ms check (the stall observer only once
// a second), so the tests step in 1.1 s (a whole slow tick) or in one fast tick.
namespace {

constexpr uint32_t kStepMs = 1100;
constexpr uint32_t kFastTickMs = 100;

lv_obj_t *caption_label(NT4CameraStream &stream) {
  return lv_obj_get_child(stream.object(), 0);
}

// `ms` later, one poll with the stream reporting `decoded` drawn and `oversize` skipped frames.
void step_for(NT4CameraStream &stream, uint32_t ms, uint32_t decoded, uint32_t oversize) {
  CameraStreamStats stats = {};
  stats.frames_decoded = decoded;
  stats.frames_oversize = oversize;
  stats.frames_dropped = oversize;
  fake_camera_stream_set_stats(stats);
  fake_advance_time_ms(ms);
  stream.poll();
}

void step_with(NT4CameraStream &stream, uint32_t decoded, uint32_t oversize) {
  step_for(stream, kStepMs, decoded, oversize);
}

// One 100 ms check.
void fast_step(NT4CameraStream &stream, uint32_t decoded, uint32_t oversize) {
  step_for(stream, kFastTickMs, decoded, oversize);
}

uint32_t clock_ms() {
  return static_cast<uint32_t>(fake_time_us() / 1000);
}

void count_draw_event(lv_event_t *e) {
  ++*static_cast<int *>(lv_event_get_user_data(e));
}

// Counts the draws of `label` for as long as it is in scope, then removes its callback (the label outlives the
// test function that counts it). Keep every Unity assertion outside the scope: a failing one longjmps past this
// destructor.
class DrawCounter {
public:
  explicit DrawCounter(lv_obj_t *label) : label_(label) {
    lv_obj_add_event_cb(label_, count_draw_event, LV_EVENT_DRAW_MAIN, &count_);
  }
  ~DrawCounter() {
    lv_obj_remove_event_cb_with_user_data(label_, count_draw_event, &count_);
  }
  DrawCounter(const DrawCounter &) = delete;
  DrawCounter &operator=(const DrawCounter &) = delete;
  int count() const {
    return count_;
  }

private:
  lv_obj_t *label_;
  int count_ = 0;
};

// The warning names the buffer the widget got, which is smaller than the best size once an
// earlier test has fragmented the pool.
std::string short_warning() {
  return ">" + std::to_string(camera_stream_frame_capacity() / 1024) + " KB skipped";
}

std::string long_warning() {
  return "Frames over " + std::to_string(camera_stream_frame_capacity() / 1024) +
         " KB skipped (lower stream size or quality)";
}

void size_to(NT4CameraStream &stream, int32_t w, int32_t h) {
  lv_obj_set_size(stream.object(), w, h);
  lv_obj_update_layout(stream.object());
}

lv_obj_t *warning_label(NT4CameraStream &stream) {
  return lv_obj_get_child(stream.object(), 1);
}

bool warning_visible(NT4CameraStream &stream) {
  return !lv_obj_has_flag(warning_label(stream), LV_OBJ_FLAG_HIDDEN);
}

const char *warning_text(NT4CameraStream &stream) {
  return lv_label_get_text(warning_label(stream));
}

lv_area_t page_area(NT4CameraStream &stream) {
  lv_area_t area;
  lv_obj_get_coords(stream.object(), &area);
  return area;
}

lv_area_t label_area(lv_obj_t *label) {
  lv_area_t area;
  lv_obj_update_layout(label);
  lv_obj_get_coords(label, &area);
  return area;
}

// The video area with no warning: the caption strip above it and nothing below, as before the
// warning existed (38 is the caption strip the widget reserves).
lv_area_t normal_area(NT4CameraStream &stream) {
  const lv_area_t page = page_area(stream);
  camera_layout::Rect video;
  TEST_ASSERT_TRUE(camera_layout::video_area({page.x1, page.y1, page.x2, page.y2}, 38, &video));
  return {video.x1, video.y1, video.x2, video.y2};
}

void assert_area_equal(const lv_area_t &expected, const lv_area_t &actual, const char *message) {
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected.x1, actual.x1, message);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected.y1, actual.y1, message);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected.x2, actual.x2, message);
  TEST_ASSERT_EQUAL_INT_MESSAGE(expected.y2, actual.y2, message);
}

// A label's whole text must be inside its box: one line that fits, or wrapped lines that fit.
void assert_label_text_fits(lv_obj_t *label) {
  lv_point_t size;
  lv_text_get_size(&size, lv_label_get_text(label), lv_obj_get_style_text_font(label, LV_PART_MAIN),
                   0, 0, lv_obj_get_width(label), LV_TEXT_FLAG_NONE);
  TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(lv_obj_get_height(label), size.y,
                                        "the label text is taller than its box");
}

void assert_caption_fully_visible(NT4CameraStream &stream) {
  lv_obj_t *label = caption_label(stream);
  lv_obj_update_layout(stream.object());
  assert_label_text_fits(label);
  TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(lv_obj_get_height(stream.object()),
                                        lv_obj_get_y(label) + lv_obj_get_height(label),
                                        "the caption runs off the page");
}

// The warning label is entirely inside the page and its text fits its box.
void assert_warning_inside_page(NT4CameraStream &stream) {
  lv_obj_update_layout(stream.object());
  const lv_area_t page = page_area(stream);
  const lv_area_t box = label_area(warning_label(stream));
  TEST_ASSERT_TRUE_MESSAGE(
      box.x1 >= page.x1 && box.x2 <= page.x2 && box.y1 >= page.y1 && box.y2 <= page.y2,
      "the warning runs off the page");
  assert_label_text_fits(warning_label(stream));
}

// The warning is the page's message: centered both ways, with the name still at the top.
void assert_warning_centered(NT4CameraStream &stream) {
  assert_warning_inside_page(stream);
  const lv_area_t page = page_area(stream);
  const lv_area_t box = label_area(warning_label(stream));
  TEST_ASSERT_INT_WITHIN_MESSAGE(3, (page.y1 + page.y2) / 2, (box.y1 + box.y2) / 2,
                                 "the warning is not centered vertically");
  TEST_ASSERT_INT_WITHIN_MESSAGE(2, (page.x1 + page.x2) / 2, (box.x1 + box.x2) / 2,
                                 "the warning is not centered horizontally");
  TEST_ASSERT_EQUAL_INT(LV_LABEL_LONG_MODE_WRAP, lv_label_get_long_mode(warning_label(stream)));
  TEST_ASSERT_EQUAL_STRING(long_warning().c_str(), warning_text(stream));
  TEST_ASSERT_TRUE(box.y1 > label_area(caption_label(stream)).y2);
  assert_area_equal(normal_area(stream), fake_camera_stream_dest(),
                    "a centered warning took video area");
}

// A picture draws: the short warning replaces the name in the caption, on one line that fits
// at the caption's font, and the video area and the centered label are untouched.
void assert_caption_warning(NT4CameraStream &stream) {
  lv_obj_t *label = caption_label(stream);
  lv_obj_update_layout(stream.object());
  TEST_ASSERT_EQUAL_STRING(short_warning().c_str(), caption(stream));
  TEST_ASSERT_FALSE_MESSAGE(warning_visible(stream), "the centered label shows with a picture");
  lv_point_t size;
  lv_text_get_size(&size, short_warning().c_str(), &lv_font_montserrat_24, 0, 0, LV_COORD_MAX,
                   LV_TEXT_FLAG_NONE);
  TEST_ASSERT_LESS_OR_EQUAL_INT_MESSAGE(lv_obj_get_width(label), size.x,
                                        "the caption warning is wider than the caption");
  TEST_ASSERT_EQUAL_INT_MESSAGE(lv_font_get_line_height(&lv_font_montserrat_24),
                                lv_obj_get_height(label), "the caption is not one line");
  assert_caption_fully_visible(stream);
  assert_area_equal(normal_area(stream), fake_camera_stream_dest(),
                    "a caption warning changed the video area");
}

void assert_no_warning(NT4CameraStream &stream) {
  TEST_ASSERT_FALSE_MESSAGE(warning_visible(stream), "a warning is showing");
  assert_area_equal(normal_area(stream), fake_camera_stream_dest(),
                    "the video area is not the normal one");
}

// Resizes the page as a turn of the board does, and lets the widget notice.
void turn_to(NT4CameraStream &stream, int32_t w, int32_t h) {
  size_to(stream, w, h);
  stream.poll();
}

}  // namespace

static void test_a_stream_that_skips_nothing_shows_just_the_name(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  for (uint32_t i = 1; i <= 3; ++i) {
    step_with(stream, 10 * i, 0);
    TEST_ASSERT_EQUAL_STRING("Cam", caption(stream));
    assert_no_warning(stream);
  }
}

static void test_skipped_frames_with_a_picture_replace_the_name_for_5_seconds(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  step_with(stream, 10, 0);
  assert_no_warning(stream);
  step_with(stream, 20, 1);  // a frame over the buffer was skipped
  assert_caption_warning(stream);

  // Still counted as skipped within the window, with no new skipped frame.
  for (uint32_t i = 1; i <= 3; ++i) {
    step_with(stream, 20 + 10 * i, 1);
    assert_caption_warning(stream);
  }
  step_with(stream, 60, 1);
  step_with(stream, 70, 1);
  TEST_ASSERT_EQUAL_STRING_MESSAGE("Cam", caption(stream),
                                   "the name did not return after 5 s without a skipped frame");
  assert_no_warning(stream);
}

static void test_a_new_skipped_frame_keeps_the_warning_up(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  step_with(stream, 10, 1);
  for (uint32_t i = 1; i <= 8; ++i) {
    step_with(stream, 10 + 10 * i, 1 + i);
    assert_caption_warning(stream);
  }
}

static void test_the_caption_warning_fits_one_line_in_both_orientations(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  step_with(stream, 10, 1);
  turn_to(stream, kHeight, kWidth);  // portrait
  assert_caption_warning(stream);
  turn_to(stream, kWidth, kHeight);  // landscape
  assert_caption_warning(stream);
}

static void test_skipped_frames_with_no_picture_center_the_full_advice_wrapped(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  step_with(stream, 0, 1);
  TEST_ASSERT_EQUAL_STRING_MESSAGE("Cam", caption(stream), "the name left the top");
  assert_warning_centered(stream);
  turn_to(stream, kHeight, kWidth);  // portrait
  assert_warning_centered(stream);
  turn_to(stream, kWidth, kHeight);
  assert_warning_centered(stream);
  for (int i = 0; i < 5; ++i) {
    step_with(stream, 0, 1);
  }
  TEST_ASSERT_EQUAL_STRING("Cam", caption(stream));
  assert_no_warning(stream);
}

static void test_a_stream_that_stalls_while_skipping_frames_says_why(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  step_with(stream, 10, 0);
  step_with(stream, 20, 0);
  for (uint32_t i = 1; i <= 4; ++i) {
    step_with(stream, 20, i);  // drawn frames stop, every new frame is over the buffer
  }
  TEST_ASSERT_EQUAL_STRING("Cam\nNo signal - retrying", caption(stream));
  assert_warning_centered(stream);
}

static void test_the_warning_follows_the_picture_through_every_transition(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  assert_no_warning(stream);
  step_with(stream, 0, 1);  // nothing decoded yet: centered
  assert_warning_centered(stream);
  step_with(stream, 10, 1);  // the first picture appears: the caption carries it
  assert_caption_warning(stream);
  step_with(stream, 20, 2);
  assert_caption_warning(stream);
  for (uint32_t i = 3; i <= 5; ++i) {
    step_with(stream, 20, i);  // the picture stalls while frames are still skipped: centered
  }
  assert_warning_centered(stream);
  step_with(stream, 30, 6);  // pictures again: the caption carries it
  assert_caption_warning(stream);
  for (uint32_t i = 1; i <= 5; ++i) {
    step_with(stream, 30 + 10 * i, 6);  // no more skipped frames: gone
  }
  assert_no_warning(stream);
  TEST_ASSERT_EQUAL_STRING("Cam", caption(stream));
}

static void test_a_steady_centered_warning_is_not_relabeled_or_repainted(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  int draws = 0;
  lv_obj_add_event_cb(
      warning_label(stream),
      [](lv_event_t *e) { ++*static_cast<int *>(lv_event_get_user_data(e)); }, LV_EVENT_DRAW_MAIN,
      &draws);
  step_with(stream, 0, 1);
  lv_refr_now(nullptr);
  TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, draws, "the warning was never drawn");
  const int after_first = draws;
  for (uint32_t i = 1; i <= 3; ++i) {
    step_with(stream, 0, 1);
    lv_refr_now(nullptr);
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(after_first, draws, "an unchanged warning was repainted");
}

static void test_a_reopened_stream_restarting_its_count_is_not_a_skipped_frame(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  step_with(stream, 10, 5);  // the first sighting of 5 skipped frames
  for (int i = 0; i < 6; ++i) {
    step_with(stream, 20 + 10 * i, 5);
  }
  TEST_ASSERT_EQUAL_STRING("Cam", caption(stream));
  assert_no_warning(stream);
  step_with(stream, 100, 0);  // the stream was reopened: counters restart
  step_with(stream, 110, 0);
  TEST_ASSERT_EQUAL_STRING("Cam", caption(stream));
  assert_no_warning(stream);
}

// The labels follow the stream at the 100 ms check, not the 1 Hz stall tick.
static void test_the_warning_appears_within_one_fast_tick_of_the_first_skipped_frame(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);  // the first poll is a slow tick; the next one is 900 ms away
  fast_step(stream, 10, 0);
  assert_no_warning(stream);
  fast_step(stream, 20, 1);
  assert_caption_warning(stream);
}

static void test_the_warning_moves_from_centered_to_caption_within_one_fast_tick_of_a_picture(
    void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  fast_step(stream, 0, 1);
  assert_warning_centered(stream);
  const int dest_calls = fake_camera_stream_set_dest_count();
  fast_step(stream, 1, 1);  // the first picture
  assert_caption_warning(stream);
  fast_step(stream, 0, 1);  // and back: the picture is gone, the advice returns
  assert_warning_centered(stream);
  fast_step(stream, 2, 1);
  assert_caption_warning(stream);
  TEST_ASSERT_EQUAL_INT_MESSAGE(dest_calls, fake_camera_stream_set_dest_count(),
                                "a warning moved the video area");
}

static void test_a_fault_caption_appears_and_clears_within_one_fast_tick(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  fast_step(stream, 0, 0);
  TEST_ASSERT_EQUAL_STRING("Cam", caption(stream));
  fake_camera_stream_set_state(CameraStreamState::kHttpError, 404);
  fast_step(stream, 0, 0);
  TEST_ASSERT_EQUAL_STRING("Cam\nHTTP 404", caption(stream));
  assert_caption_fully_visible(stream);
  fake_camera_stream_set_state(CameraStreamState::kConnecting);  // routine: back to the name alone
  fast_step(stream, 0, 0);
  TEST_ASSERT_EQUAL_STRING("Cam", caption(stream));
  fake_camera_stream_clear_state();
}

// The stall observer still runs once a second: a stream whose frames stop is called stalled at the
// first 1 Hz observation more than 3 s after the last one that saw progress, not at the first
// 100 ms check after 3 s.
static void test_stall_detection_still_follows_the_one_second_observation(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  fast_step(stream, 10, 0);
  const uint32_t picture_at = clock_ms();
  uint32_t stalled_after = 0;
  for (int i = 0; i < 80 && stalled_after == 0; ++i) {
    fast_step(stream, 10, 0);  // the counter stays put
    if (strstr(caption(stream), "No signal") != nullptr) {
      stalled_after = clock_ms() - picture_at;
    }
  }
  TEST_ASSERT_GREATER_THAN_UINT32_MESSAGE(0, stalled_after, "the stream never counted as stalled");
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32_MESSAGE(3500, stalled_after,
                                              "the stall observer ran faster than once a second");
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(5400, stalled_after);
  fast_step(stream, 11, 0);  // frames resume: the name returns at the next check
  TEST_ASSERT_EQUAL_STRING("Cam", caption(stream));
}

static void test_the_warning_clears_five_seconds_after_the_last_skipped_frame(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  fast_step(stream, 10, 0);
  fast_step(stream, 20, 1);
  const uint32_t skipped_at = clock_ms();
  assert_caption_warning(stream);
  uint32_t cleared_after = 0;
  for (uint32_t i = 1; i <= 70 && cleared_after == 0; ++i) {
    fast_step(stream, 20 + i, 1);
    if (strcmp(caption(stream), "Cam") == 0) {
      cleared_after = clock_ms() - skipped_at;
    }
  }
  // The fake clock moves a millisecond per read, so allow a few either side of 5000..5100.
  TEST_ASSERT_GREATER_OR_EQUAL_UINT32_MESSAGE(4990, cleared_after, "the warning cleared early");
  TEST_ASSERT_LESS_OR_EQUAL_UINT32_MESSAGE(5200, cleared_after, "the warning cleared late");
  assert_no_warning(stream);
}

// Neither label is set or repainted by a check that changes nothing, whatever the name: LVGL's
// DOTS mode rewrites the label's own text when the name is cut, which must not look like a change.
static void assert_labels_steady_over_fast_ticks(NT4CameraStream &stream, bool warning_up,
                                                 bool picture = true) {
  // The counters live only inside this block and every assertion is after it: Unity's TEST_ASSERT longjmps out
  // of a failing test, which would skip the destructors and leave an LVGL callback pointing at a dead stack object.
  int caption_before = 0, caption_after = 0, warning_before = 0, warning_after = 0;
  int dest_before = 0;
  {
    DrawCounter caption_draws(caption_label(stream));
    DrawCounter warning_draws(warning_label(stream));
    uint32_t decoded = 100;
    uint32_t oversize = 1;
    for (int i = 0; i < 4; ++i) {  // settle: the first sets and the layout after a turn
      fast_step(stream, picture ? ++decoded : 0, warning_up ? ++oversize : 0);
      lv_refr_now(nullptr);
    }
    caption_before = caption_draws.count();
    warning_before = warning_draws.count();
    dest_before = fake_camera_stream_set_dest_count();
    for (int i = 0; i < 50; ++i) {
      fast_step(stream, picture ? ++decoded : 0,
                warning_up ? ++oversize : 0);  // alive, with the same state
      lv_refr_now(nullptr);
    }
    caption_after = caption_draws.count();
    warning_after = warning_draws.count();
  }
  TEST_ASSERT_EQUAL_INT_MESSAGE(caption_before, caption_after,
                                "an unchanged caption was repainted");
  TEST_ASSERT_EQUAL_INT_MESSAGE(warning_before, warning_after,
                                "an unchanged warning was repainted");
  TEST_ASSERT_EQUAL_INT_MESSAGE(dest_before, fake_camera_stream_set_dest_count(),
                                "the video area was set with nothing changed");
}

static void test_steady_state_touches_neither_label_for_a_short_name(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  assert_labels_steady_over_fast_ticks(stream, false);
}

static void test_steady_state_touches_neither_label_with_a_caption_warning_up(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  assert_labels_steady_over_fast_ticks(stream, true);
  assert_caption_warning(stream);
}

static void test_steady_state_touches_neither_label_with_the_centered_warning_up(void) {
  NT4CameraStream stream(lv_screen_active(), "Cam", "");
  lay_out_and_poll(stream);
  assert_labels_steady_over_fast_ticks(stream, true, false);
  assert_warning_centered(stream);
}

static void test_steady_state_touches_neither_label_for_a_name_cut_by_dots_in_both_orientations(
    void) {
  // 31 wide letters: wider than the caption in landscape and in portrait.
  lv_point_t size;
  lv_text_get_size(&size, "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", &lv_font_montserrat_24, 0, 0,
                   LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  TEST_ASSERT_GREATER_THAN_INT_MESSAGE(kWidth, size.x, "the name is not too long for the caption");
  {
    NT4CameraStream stream(lv_screen_active(), "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "");
    lay_out_and_poll(stream);
    assert_labels_steady_over_fast_ticks(stream, false);
    turn_to(stream, kHeight, kWidth);
    assert_labels_steady_over_fast_ticks(stream, false);
  }
  NT4CameraStream warned(lv_screen_active(), "WWWWWWWWWWWWWWWWWWWWWWWWWWWWWWW", "");
  lay_out_and_poll(warned);
  assert_labels_steady_over_fast_ticks(warned, true);
  turn_to(warned, kHeight, kWidth);
  assert_labels_steady_over_fast_ticks(warned, true);
}

static void test_destroying_after_a_timed_out_close_keeps_the_buffers_and_refuses_the_next_page(
    void) {
  lv_obj_t *screen = lv_screen_active();
  const size_t before = pool_free();
  {
    NT4CameraStream stream(screen, "Cam", "");
    lay_out_and_poll(stream);
    fake_camera_stream_set_close_result(false);
  }
  // The frame pair and the decoder state stay allocated: core1 may still be using them.
  TEST_ASSERT_LESS_THAN_size_t_MESSAGE(before - 2 * 8 * 1024 - camera_jpeg_workspace_size(),
                                       pool_free(),
                                       "buffers were freed although core1 may still use them");
  TEST_ASSERT_NOT_NULL_MESSAGE(fake_camera_jpeg_workspace(),
                               "the workspace was cleared while core1 may still decode into it");

  const int opens_before = fake_camera_stream_open_count();
  const size_t free_before_second = pool_free();
  NT4CameraStream second(screen, "Cam", "");
  TEST_ASSERT_EQUAL_STRING("Camera: restart needed", caption(second));
  lay_out_and_poll(second);
  TEST_ASSERT_EQUAL_INT_MESSAGE(opens_before, fake_camera_stream_open_count(),
                                "a new stream was opened over buffers core1 may hold");
  TEST_ASSERT_TRUE_MESSAGE(free_before_second < pool_free() + 1024,
                           "the refused page still allocated a frame pair");
}

int main(void) {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return 0; });
  lv_display_t *display = lv_display_create(kWidth, kHeight);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_framebuffer, nullptr, sizeof(g_framebuffer),
                         LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, flush_cb);

  // One widget first, so the theme's lazily built styles are not counted as a leak.
  {
    NT4CameraStream warm_up(lv_screen_active(), "Cam", "");
  }

  UNITY_BEGIN();
  RUN_TEST(test_the_frame_buffers_are_16_kib_each_beside_the_decoder_state);
  RUN_TEST(test_destroying_after_an_idle_close_frees_the_frame_buffers);
  RUN_TEST(test_a_pool_too_small_for_the_decoder_leaves_a_caption_and_nothing_allocated);
  RUN_TEST(test_a_pool_with_room_for_the_decoder_but_no_frames_gives_the_decoder_back);
  RUN_TEST(test_a_second_page_opens_normally_after_clean_closes);
  RUN_TEST(test_a_url_change_while_core1_is_still_decoding_is_refused_then_retried);
  RUN_TEST(test_a_stream_that_skips_nothing_shows_just_the_name);
  RUN_TEST(test_skipped_frames_with_a_picture_replace_the_name_for_5_seconds);
  RUN_TEST(test_a_new_skipped_frame_keeps_the_warning_up);
  RUN_TEST(test_the_caption_warning_fits_one_line_in_both_orientations);
  RUN_TEST(test_skipped_frames_with_no_picture_center_the_full_advice_wrapped);
  RUN_TEST(test_a_stream_that_stalls_while_skipping_frames_says_why);
  RUN_TEST(test_the_warning_follows_the_picture_through_every_transition);
  RUN_TEST(test_a_steady_centered_warning_is_not_relabeled_or_repainted);
  RUN_TEST(test_a_reopened_stream_restarting_its_count_is_not_a_skipped_frame);
  RUN_TEST(test_the_warning_appears_within_one_fast_tick_of_the_first_skipped_frame);
  RUN_TEST(test_the_warning_moves_from_centered_to_caption_within_one_fast_tick_of_a_picture);
  RUN_TEST(test_a_fault_caption_appears_and_clears_within_one_fast_tick);
  RUN_TEST(test_stall_detection_still_follows_the_one_second_observation);
  RUN_TEST(test_the_warning_clears_five_seconds_after_the_last_skipped_frame);
  RUN_TEST(test_steady_state_touches_neither_label_for_a_short_name);
  RUN_TEST(test_steady_state_touches_neither_label_with_a_caption_warning_up);
  RUN_TEST(test_steady_state_touches_neither_label_with_the_centered_warning_up);
  RUN_TEST(test_steady_state_touches_neither_label_for_a_name_cut_by_dots_in_both_orientations);
  RUN_TEST(test_destroying_after_a_timed_out_close_keeps_the_buffers_and_refuses_the_next_page);
  return UNITY_END();
}
