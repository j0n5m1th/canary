#pragma once

#include <cstddef>
#include <cstdint>

#include "camera/camera_connection.h"
#include "lvgl.h"
#include "nt4/nt4_topics.h"

// A live MJPEG camera view filling its cell (a whole page, like NT4Field):
// the standard page-background backdrop LVGL draws once, with the video written over it
// directly by core1 (see camera/camera_stream.h), plus a one-line caption
// above it ("<label>", centered).
//
// The stream URL comes from the string topic `topic` (page_manager owns
// that subscription). Until one is published it defaults to a robot
// program's own WPILib CameraServer on the NT4 server --
// http://<nt4-server>:1181/?action=stream -- which also serves any camera
// started with CameraServer.startAutomaticCapture().
//
// Only one can exist at a time (there's one stream and one core1). On a
// board without canary_board_blit() support it only shows a caption
// saying so.
class NT4CameraStream {
public:
  NT4CameraStream(lv_obj_t *parent, const char *label, const char *topic);

  // Releases the stream's memory (camera_stream_release(): waits for core1, and strands it if
  // core1 did not finish; later camera pages then show "restart needed").
  ~NT4CameraStream();

  // Read the stream URL from a string the page's owner keeps current (a discovered camera) instead of
  // the topic. nullptr = the topic, else the CameraServer default.
  void set_url_source(const char *url) {
    url_source_ = url;
  }

  // Call once per main-loop iteration.
  void poll();

  lv_obj_t *object() const;

private:
  static constexpr size_t kTopicNameMax = 64;
  static constexpr size_t kUrlMax = 128;
  static constexpr size_t kLabelMax = 32;
  // The rows below the page's top that LVGL may repaint when the caption changes, which it
  // does once a second. Measured on the board (the caption's repaint area ran to 36 rows below
  // the page's top although the label is 27 px tall at a 2 px offset), plus the 2 px burn-in
  // shift's reach. The video must start below this: an LVGL repaint paints the backdrop over whatever
  // core1 drew there, which showed as the picture's top rows flashing once a second.
  static constexpr int32_t kCaptionHeight = 38;

  lv_obj_t *root_;
  lv_obj_t *caption_;
  // The skipped-frame advice shown centered while no picture draws; created once the stream
  // memory is reserved. With a picture the warning replaces the caption's text instead, because
  // anything over core1's blits would be painted over and the video area never changes for it.
  lv_obj_t *warning_ = nullptr;
  bool warning_shown_ = false;

  char topic_[kTopicNameMax];
  char label_[kLabelMax];
  char url_[kUrlMax] = {};

  bool reserved_ = false;  // camera_stream_reserve() succeeded: release it, and open the stream

  nt4_topic_ref_t url_ref_ = {};
  const char *url_source_ = nullptr;
  lv_area_t dest_ = {};
  bool open_ = false;

  uint32_t next_check_ms_ = 0;
  uint32_t next_caption_ms_ = 0;
  uint16_t drawn_width_ = 0;
  uint16_t drawn_height_ = 0;
  // When the video area last moved (the board was turned), so the "picture shrank" repaint
  // can tell that shrink from a source that changed resolution; see update_caption().
  static constexpr uint32_t kMoveSettleMs = 2500;
  uint32_t area_moved_ms_ = 0;
  bool area_moved_ = false;
  bool caption_wraps_ = false;  // showing a fault message (wraps) rather than the name
  // A frame over the buffer size was skipped within the last kOversizeWindowMs.
  static constexpr uint32_t kOversizeWindowMs = 5000;
  uint32_t oversize_seen_ = 0;
  uint32_t oversize_until_ms_ = 0;
  bool oversize_shown_ = false;

  // Detects a stream that stopped delivering frames while its page is
  // up (see camera/camera_connection.h), and remembers whether the
  // "No signal" state is currently on screen so the backdrop gets
  // repainted exactly once per transition rather than every caption
  // tick.
  StreamFreshnessTracker freshness_;
  StreamFreshness freshness_state_ = StreamFreshness::kPending;  // freshness_'s last answer
  bool stalled_shown_ = false;
  char caption_text_[96] = {};  // what the caption was last set to (the label may shorten its own)

  // The URL to use now: the topic's value, or the CameraServer default.
  void current_url(char *out, size_t out_size);

  // Tells core1 and LVGL when the video area has moved (the board was turned).
  void move_video_area_if_changed();

  // The logical-coordinate rectangle below the caption, or false before
  // the first layout pass has given root_ a size.
  bool video_area(lv_area_t *out) const;

  void update_caption(uint32_t now_ms, bool slow_tick);
  void set_warning(bool shown, const char *text);
};
