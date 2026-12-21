#include "camera_pages.h"
#include "cstr_copy.h"

#include <cstdio>
#include <cstring>

#include "camera_discovery_parser.h"
#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_topics.h"  // NT4_STRING_ARRAY_MAX_ELEMENTS
#include "pages/page.h"
#include "pages/page_manager.h"
#include "pages/swipe_tiers.h"

namespace {

constexpr size_t kUrlMax = 96;

struct CameraSlot {
  bool in_use = false;
  bool rejected = false;    // key collided with an existing page -- logged once, never retried
  bool registered = false;  // has resolved at least one URL and been added to s_registered
  char name[CAMERA_NAME_MAX] = {};
  char streams_topic[NT4_TOPIC_NAME_MAX] = {};
  nt4_topic_ref_t streams_ref = {};
  uint32_t last_stream_generation = 0;
  char key[CAMERA_PAGE_KEY_MAX] = {};
  char last_url[kUrlMax] = {};
  WidgetDescriptor descriptor_widget{};
  PageDescriptor descriptor{};
};

CameraSlot s_slots[CAMERA_PAGE_MAX_COUNT];

PageDescriptor s_registered[CAMERA_PAGE_MAX_COUNT];
size_t s_registered_count = 0;
bool s_pool_full_logged = false;
uint32_t s_last_scan_revision = 0;

CameraSlot *find_slot(const char *name) {
  for (auto &slot : s_slots) {
    if (slot.in_use && strcmp(slot.name, name) == 0) {
      return &slot;
    }
  }
  return nullptr;
}

CameraSlot *create_slot(const char *name, const char *streams_topic) {
  for (auto &slot : s_slots) {
    if (!slot.in_use) {
      slot = CameraSlot{};
      slot.in_use = true;
      cstr_copy(slot.name, sizeof(slot.name), name);
      cstr_copy(slot.streams_topic, sizeof(slot.streams_topic), streams_topic);
      return &slot;
    }
  }
  if (!s_pool_full_logged) {
    debug_log_linef("[CameraPages] pool full (%d), dropping newly-seen camera '%s'\n",
                    CAMERA_PAGE_MAX_COUNT, name);
    s_pool_full_logged = true;
  }
  return nullptr;
}

// Builds this slot's page key/widget shape -- independent of whether a
// stream URL has resolved yet, unlike a custom page's shape (which
// genuinely depends on published fields arriving over time). Runs once,
// right after the slot is created.
void prepare_descriptor(CameraSlot *slot) {
  camera_discovery_page_key(slot->name, slot->key, sizeof(slot->key));
  // A discovered camera key is built from an arbitrary robot-published name
  // (camera_discovery_page_key(): CAMERA_PAGE_KEY_PREFIX + name), so it could in principle look like
  // anything. Two DIFFERENT cameras can never collide with each other: a camera's key embeds its own
  // name verbatim, and create_slot()'s caller never creates a second slot for a name being tracked
  // (find_slot()).
  if (swipe_tiers_key_collides(kSwipeTierCameras, slot->key)) {
    slot->rejected = true;
    debug_log_linef("[CameraPages] camera '%s' rejected: key '%s' collides with an existing page\n",
                    slot->name, slot->key);
    return;
  }
  // The widget reads the resolved URL straight from the slot (live_text), not from a topic.
  slot->descriptor_widget =
      WidgetDescriptor{nullptr, slot->name, WidgetType::kCameraStream, 0, 0, 1, 1};
  slot->descriptor_widget.live_text = slot->last_url;
  slot->descriptor.key = slot->key;
  slot->descriptor.grid_cols = 1;
  slot->descriptor.grid_rows = 1;
  slot->descriptor.widgets = &slot->descriptor_widget;
  slot->descriptor.widget_count = 1;
}

// Checks the cached value generation every poll, but only reads and parses
// streams[] when a new value arrives. A camera's URL can change (a restart
// on a different port) with no new topic ever announced, so this cannot be
// gated on the table revision used for discovery. Sets
// *out_newly_registered when this is the FIRST time the slot resolves a URL
// (page_manager needs to learn about it exactly once; the widget reads
// subsequent changes from the mirror topic live). Sets
// *out_newly_expired for the reverse: the robot is still publishing this
// camera's streams[] but it no longer names an mjpg: stream -- the camera
// was unplugged from the robot (CameraServer republishes the list
// without it). A server unannounce evicts the topic (see
// nt4_topics_unannounce()) and the generation then reads 0 ("no value");
// for a registered slot that had seen a value that is the same signal as a
// value that lost its mjpg: entry (a camera that CameraServer cleanly
// unannounced), and expires it too -- otherwise the page would live on
// pointing at a dead URL. A reconnect does not unannounce, so it never
// zeroes the generation and causes no spurious expiry. A slot that never
// registered just stays pending.
void refresh_slot(CameraSlot *slot, bool *out_newly_registered, bool *out_newly_expired) {
  if (slot->rejected) {
    return;
  }

  const uint32_t generation = nt4_value_generation_ref(&slot->streams_ref, slot->streams_topic);
  if (generation == 0) {
    // No value. For a slot that has seen one this is an eviction (the server
    // unannounced the topic; a reconnect never zeroes the generation), so a
    // registered camera is gone exactly as if it had lost its mjpg: entry.
    // Resetting last_stream_generation lets a re-announce + value register it
    // again even with the same URL. A never-registered slot just stays pending.
    if (slot->last_stream_generation != 0) {
      slot->last_stream_generation = 0;
      if (slot->registered) {
        slot->registered = false;
        slot->last_url[0] = '\0';
        debug_log_linef("[CameraPages] camera '%s' streams topic unannounced, page removed\n",
                        slot->name);
        *out_newly_expired = true;
      }
    }
    return;
  }
  if (generation == slot->last_stream_generation) {
    return;  // unchanged
  }

  size_t count = 0;
  if (!nt4_get_string_array_count_ref(&slot->streams_ref, slot->streams_topic, &count)) {
    return;  // no value yet
  }
  const size_t usable =
      count < NT4_STRING_ARRAY_MAX_ELEMENTS ? count : NT4_STRING_ARRAY_MAX_ELEMENTS;
  char bufs[NT4_STRING_ARRAY_MAX_ELEMENTS][kUrlMax];
  const char *elements[NT4_STRING_ARRAY_MAX_ELEMENTS];
  for (size_t i = 0; i < usable; ++i) {
    if (!nt4_get_string_array_element_ref(&slot->streams_ref, slot->streams_topic, i, bufs[i],
                                          sizeof(bufs[i]))) {
      return;  // shouldn't happen; stay pending rather than use partial data
    }
    elements[i] = bufs[i];
  }
  slot->last_stream_generation = generation;

  // Prefer whichever "mjpg:" entry's host matches the NT4 server this
  // board is actually connected through -- a multi-homed publisher (a
  // Systemcore's own Limelight service, confirmed live) lists the same
  // port on every interface it has, most of which this board can't route
  // to. See camera_discovery_pick_stream_url()'s own comment.
  char url[kUrlMax];
  if (!camera_discovery_pick_stream_url(elements, usable, nt4_server_ip(), url, sizeof(url))) {
    // No "mjpg:" entry. A slot that never resolved one stays pending
    // (that's its normal state until the camera's stream comes up); a
    // registered one gives its page back. The slot itself stays in_use
    // and tracked: a camera that comes back republishes under the same
    // topic name with no revision bump, so a freed slot could never find
    // it again -- an expired one re-registers automatically the moment
    // an mjpg: entry returns. The mirror topic keeps its last URL (the
    // page is about to be unregistered; and if the camera returns with
    // the same URL, clearing last_url here makes this next pass rewrite
    // it and re-register).
    if (slot->registered) {
      slot->registered = false;
      slot->last_url[0] = '\0';
      debug_log_linef("[CameraPages] camera '%s' lost its stream, page removed\n", slot->name);
      *out_newly_expired = true;
    }
    return;
  }
  if (strcmp(slot->last_url, url) == 0) {
    return;  // unchanged
  }
  cstr_copy(slot->last_url, sizeof(slot->last_url), url);

  if (!slot->registered) {
    slot->registered = true;
    debug_log_linef("[CameraPages] camera '%s' activated as '%s' (%s)\n", slot->name, slot->key,
                    url);
    *out_newly_registered = true;
  }
}

void rebuild_registered_pointers() {
  s_registered_count = 0;
  for (auto &slot : s_slots) {
    if (slot.registered && s_registered_count < CAMERA_PAGE_MAX_COUNT) {
      s_registered[s_registered_count++] = slot.descriptor;
    }
  }
}

}  // namespace

void camera_pages_init() {
  for (auto &slot : s_slots) {
    slot = CameraSlot{};
  }
  s_registered_count = 0;
  s_pool_full_logged = false;
  s_last_scan_revision = 0;
  nt4_subscribe_permanent(CAMERA_PUBLISHER_TOPIC_PREFIX);
}

void camera_pages_poll() {
  bool any_newly_registered = false;
  bool any_newly_expired = false;

  // Check each tracked camera's value generation every poll; only decode
  // streams[] when it changes. Bounded by CAMERA_PAGE_MAX_COUNT, not the
  // whole topic table.
  for (auto &slot : s_slots) {
    if (slot.in_use) {
      refresh_slot(&slot, &any_newly_registered, &any_newly_expired);
    }
  }

  // Expensive: only scan the whole topic table for a NEW camera when a
  // new topic could actually exist (see nt4_revision()'s own comment).
  const uint32_t revision = nt4_revision();
  if (revision != s_last_scan_revision) {
    s_last_scan_revision = revision;
    for (size_t i = 0;; ++i) {
      const char *topic_name = nt4_name_at(i);
      if (topic_name == nullptr) {
        break;
      }
      char camera_name[CAMERA_NAME_MAX];
      if (!camera_discovery_parse_streams_topic(topic_name, camera_name, sizeof(camera_name))) {
        continue;
      }
      if (find_slot(camera_name) != nullptr) {
        continue;  // already tracked
      }
      CameraSlot *slot = create_slot(camera_name, topic_name);
      if (slot == nullptr) {
        continue;  // pool full, already logged
      }
      prepare_descriptor(slot);
      refresh_slot(slot, &any_newly_registered, &any_newly_expired);
    }
  }

  // Either direction needs page_manager to re-learn the set: a page that
  // just appeared, or one that just disappeared (its key must stop
  // resolving -- and page_manager_register_camera_pages() is also what
  // lets it fall back off a page that was on screen).
  if (any_newly_registered || any_newly_expired) {
    rebuild_registered_pointers();
    page_manager_register_camera_pages(s_registered, s_registered_count);
  }
}

const PageDescriptor *camera_pages_get(size_t *out_count) {
  *out_count = s_registered_count;
  return s_registered;
}
