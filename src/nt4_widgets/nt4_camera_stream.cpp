#include "nt4_widgets/nt4_bound_topic.h"
#include "uptime_ms.h"
#include "nt4_widgets/nt4_camera_stream.h"

#include <cstdio>
#include <cstring>

#include "board/board.h"
#include "board/board_info.h"
#include "camera/camera_layout.h"
#include "camera/camera_stream.h"
#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "pico/time.h"
#include "release_build.h"
#include "widgets/lv_theme_canary.h"

namespace {

// How often poll() re-checks the URL topic and the layout.
constexpr uint32_t kCheckIntervalMs = 100;
// The stall observer and the debug line (camera_connection.h assumes ~1 Hz).
constexpr uint32_t kCaptionIntervalMs = 1000;

// The states a stream passes through on a normal open or close, as opposed to a failure.
// No default: a new CameraStreamState must classify itself here.
bool status_is_routine(CameraStreamState state) {
  switch (state) {
    case CameraStreamState::kClosed:
    case CameraStreamState::kConnecting:
    case CameraStreamState::kStreaming:
      return true;
    case CameraStreamState::kRetrying:
    case CameraStreamState::kCore1Busy:
    case CameraStreamState::kBadUrl:
    case CameraStreamState::kHttpError:
      break;
  }
  return false;
}

}  // namespace

// A message that replaces the name for good (no frame buffers, so update_caption() never runs):
// wrapped rather than cut with dots, since the longest is wider than a 320 px page.
static void show_static_message(lv_obj_t *label, const char *text) {
  lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_height(label, LV_SIZE_CONTENT);
  lv_label_set_text(label, text);
}

NT4CameraStream::NT4CameraStream(lv_obj_t *parent, const char *label, const char *topic) {
  nt4_copy_topic_name(topic_, topic);
  snprintf(label_, sizeof(label_), "%s", label != nullptr ? label : "Camera");

  root_ = lv_obj_create(parent);
  lv_obj_remove_style_all(root_);
  lv_obj_set_style_bg_color(root_, lv_theme_canary::background(), 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_remove_flag(root_, LV_OBJ_FLAG_SCROLLABLE);

  caption_ = lv_label_create(root_);
  // value_style(), not a bespoke small/secondary look: this line IS the
  // page's content (the camera's name),
  // the same reasoning lv_alerts_list.cpp's placeholder was updated for
  // -- and text_primary()'s brighter tone reads better overlaid on a
  // busy, variable video background than text_secondary() did.
  lv_obj_add_style(caption_, &lv_theme_canary::value_style(), 0);
  // Bounded width + height + truncation, not this label's previous
  // SIZE_CONTENT default: at Montserrat 24, the longer messages below
  // ("Camera view not supported on this display", "<label>  No signal
  // - retrying") can run past the panel's own width, which
  // SIZE_CONTENT would just let overflow off-screen instead of
  // truncating. LV_PCT(96), not 100: caption_ is itself offset 4px
  // right of root_'s left edge (see lv_obj_align() below), so 100%
  // would put its own right edge 4px past root_'s. The explicit height
  // (one line) is what makes LV_LABEL_LONG_MODE_DOTS actually kick in
  // -- an LV_SIZE_CONTENT height just wraps to a second line instead
  // once width alone is constrained, the same gotcha LVKeyValue::
  // set_layout(kKeyLeftValueRight) works around.
  lv_obj_set_width(caption_, LV_PCT(96));
  lv_obj_set_height(caption_, lv_font_get_line_height(&lv_font_montserrat_24));
  lv_label_set_long_mode(caption_, LV_LABEL_LONG_MODE_DOTS);
  lv_obj_align(caption_, LV_ALIGN_TOP_MID, 0, 2);
  lv_obj_set_style_text_align(caption_, LV_TEXT_ALIGN_CENTER, 0);
  lv_label_set_text(caption_, label_);
  snprintf(caption_text_, sizeof(caption_text_), "%s", label_);

  // A board that can't draw outside LVGL (the LCD147, for now) shows
  // that instead of decoding frames it could never display.
  if (!canary_board_info().supports_blit) {
    show_static_message(caption_, "Camera view not supported on this display");
    return;
  }

  switch (camera_stream_reserve()) {
    case CameraMemory::kReady:
      break;
    case CameraMemory::kOutOfMemory:
      show_static_message(caption_, "Camera: out of memory");
      return;
    case CameraMemory::kRestartNeeded:
      show_static_message(caption_, "Camera: restart needed");
      return;
  }
  reserved_ = true;

  warning_ = lv_label_create(root_);
  lv_obj_add_style(warning_, &lv_theme_canary::value_style(), 0);
  lv_obj_set_width(warning_, LV_PCT(96));
  lv_obj_set_style_text_align(warning_, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(warning_, lv_theme_canary::font_prominent(), 0);
  lv_label_set_long_mode(warning_, LV_LABEL_LONG_MODE_WRAP);
  lv_obj_set_height(warning_, LV_SIZE_CONTENT);
  lv_obj_align(warning_, LV_ALIGN_CENTER, 0, 0);
  lv_obj_add_flag(warning_, LV_OBJ_FLAG_HIDDEN);
}

NT4CameraStream::~NT4CameraStream() {
  if (reserved_) {
    camera_stream_release();
  }
  lv_obj_delete(root_);
}

lv_obj_t *NT4CameraStream::object() const {
  return root_;
}

void NT4CameraStream::current_url(char *out, size_t out_size) {
  out[0] = '\0';
  if (url_source_ != nullptr) {
    snprintf(out, out_size, "%s", url_source_);
  } else if (topic_[0] != '\0') {
    nt4_get_string_ref(&url_ref_, topic_, out, out_size);
  }
  if (out[0] == '\0') {
    const char *server = nt4_server_ip();
    snprintf(out, out_size, "http://%s:1181/?action=stream",
             server[0] != '\0' ? server : "0.0.0.0");
  }
}

bool NT4CameraStream::video_area(lv_area_t *out) const {
  lv_area_t coords;
  lv_obj_get_coords(root_, &coords);
  // Even-aligned, as the panel requires (see canary_board_blit()), and in the
  // display's logical frame, so it follows a rotation like the rest of the page.
  camera_layout::Rect video;
  if (!camera_layout::video_area({coords.x1, coords.y1, coords.x2, coords.y2}, kCaptionHeight,
                                 &video)) {
    return false;
  }
  *out = {video.x1, video.y1, video.x2, video.y2};
  return true;
}

// Every check (10 Hz) so the labels follow a page switch at once; the stall observer and the
// debug line run only on the 1 Hz tick, which its thresholds assume.
void NT4CameraStream::update_caption(uint32_t now_ms, bool slow_tick) {
  CameraStreamStats stats;
  camera_stream_get_stats(&stats);
  // A camera that stops while its page is up would otherwise freeze on
  // the last frame forever: core1's blits live outside LVGL, so nothing
  // owns those pixels and nothing repaints them. Say so, and hand the
  // area back to LVGL's backdrop once (the same trick the shrink
  // check below uses). camera_stream.cpp keeps reconnecting behind this,
  // so frames resume on their own if the camera comes back.
  if (slow_tick) {
    freshness_state_ = freshness_.observe(stats.frames_decoded, now_ms);
    if (freshness_state_ == StreamFreshness::kStalled) {
      if (!stalled_shown_) {
        stalled_shown_ = true;
        lv_obj_invalidate(root_);
        debug_log_trace_linef("[camera] %s: frames stopped, showing no-signal", label_);
      }
    } else {
      stalled_shown_ = false;
    }
  }
  // The last observation, moved on by what the counter shows now: the first picture, or frames
  // resuming, must not wait for the next 1 Hz observation.
  StreamFreshness freshness = freshness_state_;
  if (stats.frames_decoded == 0) {
    freshness = StreamFreshness::kPending;
  } else if (stats.frames_decoded != freshness_.last_frames_decoded) {
    freshness = StreamFreshness::kLive;
  }

  // Skipped frames are never silent: the caption names the buffer size for a while after each.
  // The count restarts at 0 when a stream is reopened, which is not a new skipped frame.
  if (stats.frames_oversize > oversize_seen_) {
    oversize_until_ms_ = now_ms + kOversizeWindowMs;
    oversize_shown_ = true;
  }
  oversize_seen_ = stats.frames_oversize;
  if (oversize_shown_ && (int32_t)(now_ms - oversize_until_ms_) >= 0) {
    oversize_shown_ = false;
  }
  const unsigned buffer_kb = (unsigned)(camera_stream_frame_capacity() / 1024);

  // The caption is the name (a fault message goes on a second line and may wrap, so it is
  // readable in portrait). A skipped-frame warning replaces the name in it while a picture
  // draws (short: "Frames >16 KB skipped" is wider than a portrait caption), and is its own
  // centered label with no picture; neither moves the video area.
  const CameraStreamState state = camera_stream_state();
  char text[96];
  bool fault = true;
  if (freshness == StreamFreshness::kStalled) {
    snprintf(text, sizeof(text), "%s\nNo signal - retrying", label_);
  } else if (stats.frames_decoded == 0 && !status_is_routine(state)) {
    // Something went wrong before the first frame (a bad URL, an HTTP error, a retry). The
    // routine "Connecting" every page open passes through is not shown: the caption would
    // grow to two lines and shrink again when the first frame arrives, and that repaint of
    // the taller area blanks the picture's first rows.
    char status[24];
    camera_stream_state_text(state, camera_stream_http_status(), status, sizeof(status));
    snprintf(text, sizeof(text), "%s\n%s", label_, status);
  } else {
    snprintf(text, sizeof(text), "%s", label_);
    fault = false;
  }

  const bool has_picture = freshness == StreamFreshness::kLive && stats.frames_decoded != 0;
  char warning[72];
  warning[0] = '\0';
  if (oversize_shown_ && has_picture) {
    snprintf(text, sizeof(text), ">%u KB skipped", buffer_kb);
  } else if (oversize_shown_) {
    snprintf(warning, sizeof(warning), "Frames over %u KB skipped (lower stream size or quality)",
             buffer_kb);
  }
  set_warning(warning[0] != '\0', warning);
  if (fault != caption_wraps_) {
    caption_wraps_ = fault;
    lv_label_set_long_mode(caption_, fault ? LV_LABEL_LONG_MODE_WRAP : LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(caption_,
                      fault ? LV_SIZE_CONTENT : lv_font_get_line_height(&lv_font_montserrat_24));
  }

  // Not when unchanged: LVGL repaints the caption (over its backdrop) on every set. Compared with
  // the last text set, not the label's: DOTS rewrites the label's own text when a name is cut.
  if (strcmp(caption_text_, text) != 0) {
    snprintf(caption_text_, sizeof(caption_text_), "%s", text);
    lv_label_set_text(caption_, text);
  }

  if (!slow_tick) {
    return;
  }
  if (!CANARY_RELEASE) {  // the trace line is compiled out of release; don't format it there
    char status[24];
    camera_stream_state_text(state, camera_stream_http_status(), status, sizeof(status));
    debug_log_trace_linef(
        "[camera] %s rx=%lu drawn=%lu dropped=%lu oversize=%lu err=%lu decode=%lums "
        "%ux%u->%ux%u kB=%lu",
        status, (unsigned long)stats.frames_received, (unsigned long)stats.frames_decoded,
        (unsigned long)stats.frames_dropped, (unsigned long)stats.frames_oversize,
        (unsigned long)stats.decode_errors, (unsigned long)(stats.last_decode_us / 1000),
        stats.source_width, stats.source_height, stats.drawn_width, stats.drawn_height,
        (unsigned long)(stats.bytes_received / 1024));
  }

  // A frame that shrank leaves the previous, bigger one's edges on the
  // panel: have LVGL repaint the backdrop once. Not for the first size seen (nothing of an
  // earlier picture is there to clean up, and the repaint would blank the first frames drawn
  // right after the page opens) nor for one that grew.
  if (stats.drawn_width != 0 && stats.drawn_height != 0 &&
      (stats.drawn_width != drawn_width_ || stats.drawn_height != drawn_height_)) {
    // Nor for the shrink a rotation causes (a landscape picture fitted into the narrower
    // portrait page): move_video_area_if_changed() already repainted both areas, and this
    // check only runs once a second, so repainting here would blank a picture that has
    // been showing correctly since the turn.
    const bool just_moved = area_moved_ && (now_ms - area_moved_ms_) < kMoveSettleMs;
    const bool shrank = !just_moved && drawn_width_ != 0 &&
                        (stats.drawn_width < drawn_width_ || stats.drawn_height < drawn_height_);
    drawn_width_ = stats.drawn_width;
    drawn_height_ = stats.drawn_height;
    if (shrank) {
      lv_obj_invalidate(root_);
    }
  }
}

void NT4CameraStream::set_warning(bool shown, const char *text) {
  if (warning_ == nullptr) {
    return;
  }
  if (shown != warning_shown_) {
    warning_shown_ = shown;
    if (shown) {
      lv_obj_remove_flag(warning_, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(warning_, LV_OBJ_FLAG_HIDDEN);
    }
  }
  // Not when unchanged: LVGL repaints the label (over its backdrop) on every set.
  if (shown && strcmp(lv_label_get_text(warning_), text) != 0) {
    lv_label_set_text(warning_, text);
  }
}

// Every call, not at the 10 Hz of the checks below: when the board is turned the page's shape
// changes at once, and core1 keeps drawing at the old place until it is told the new one.
// It stops the frame it is in the middle of as soon as it is (camera_stream.cpp), so this
// is what bounds the stale blocks. LVGL repaints the rotated page itself; what it does not
// know about is what core1 drew over it, which is inside the old or the new video area.
void NT4CameraStream::move_video_area_if_changed() {
  lv_area_t area;
  if (!video_area(&area) || memcmp(&area, &dest_, sizeof(area)) == 0) {
    return;
  }
  const lv_area_t old_area = dest_;
  dest_ = area;
  area_moved_ms_ = uptime_ms();
  area_moved_ = true;
  camera_stream_set_dest(area);
  lv_obj_t *screen = lv_obj_get_screen(root_);
  lv_obj_invalidate_area(screen, &old_area);
  lv_obj_invalidate_area(screen, &area);
}

void NT4CameraStream::poll() {
  if (open_) {
    camera_stream_poll();
    move_video_area_if_changed();
  }
  const uint32_t now = uptime_ms();
  if ((int32_t)(now - next_check_ms_) < 0 || !reserved_) {
    return;
  }
  next_check_ms_ = now + kCheckIntervalMs;

  lv_area_t area;
  if (!video_area(&area)) {
    return;  // not laid out yet
  }

  // Checked every time, not only when the topic moves: the default URL
  // follows the NT4 server address, which changes as the board rotates
  // network candidates. A string read at 10 Hz is nothing.
  char url[kUrlMax];
  current_url(url, sizeof(url));
  if (!open_ || strcmp(url, url_) != 0) {
    snprintf(url_, sizeof(url_), "%s", url);
    open_ = camera_stream_open(url_, area);
    dest_ = area;
  }

  const bool slow_tick = (int32_t)(now - next_caption_ms_) >= 0;
  if (slow_tick) {
    next_caption_ms_ = now + kCaptionIntervalMs;
  }
  update_caption(now, slow_tick);
}
