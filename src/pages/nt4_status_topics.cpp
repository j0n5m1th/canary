// The values of the /Canary/Devices/<id>/Status/* topics (canary_nt4/nt4_status_topics.h's
// nt4_status_topic_t), produced on demand when the publish path asks, so no copy of any of them is
// kept. Lives in pages/ because they read page state; the enum and hook declarations are in
// canary_nt4/nt4_status_topics.h.
// Flash-resident (not in ld/default_text_excludes.incl): it runs only when one of
// them changes and once per connection.

#include <cstdio>
#include <cstring>

#include "board/board_info.h"
#include "canary_nt4/nt4_status_topics.h"
#include "firmware_version.h"
#include "identity/device_identity.h"
#include "nt4/nt4_msgpack.h"
#include "nt4/nt4_publish.h"
#include "pages/page_def_json.h"
#include "pages/page_loader.h"
#include "pages/page_manager.h"
#include "pages/swipe_tiers.h"

// The board API version a client can check before publishing pages (a new major
// shape of the topics this board reads or writes bumps it).
#define BOARD_API_VERSION 2

namespace {

constexpr uint8_t kNt4TypeString = 4;
constexpr uint8_t kNt4TypeStringArray = 20;

// Formatted text written straight into the record: a str16 header (valid
// msgpack for any length) and the text after it, so no second buffer is needed.
template <typename Format>
size_t write_formatted_string(uint8_t *out, size_t cap, uint8_t *nt4_type, Format format) {
  if (cap < 4) {
    return 0;
  }
  const size_t len = format(reinterpret_cast<char *>(out + 3), cap - 3);
  if (len == 0 || len > NT4_STRING_PUBLISH_MAX || len + 3 > cap) {
    return 0;
  }
  out[0] = 0xDA;
  out[1] = static_cast<uint8_t>(len >> 8);
  out[2] = static_cast<uint8_t>(len);
  *nt4_type = kNt4TypeString;
  return len + 3;
}

size_t format_info(char *out, size_t cap) {
  const int n =
      snprintf(out, cap,
               "{\"id\":\"%s\",\"firmware\":\"%s\",\"git\":\"%s\",\"build\":\"%s\",\"api\":%d,"
               "\"pageSchema\":%d,"
               "\"board\":\"%s\",\"limits\":{\"customPages\":%d,\"widgets\":%d,\"grid\":%d,"
               "\"pageBytes\":%d,\"key\":%d,\"topic\":%d,\"label\":%d,\"unit\":%d}}",
               device_id(), firmware_version(), firmware_git_sha(), firmware_build_kind(),
               BOARD_API_VERSION, PAGE_DEF_VERSION, canary_board_info().id, PAGE_LOADER_MAX_PAGES,
               PAGE_DEF_MAX_WIDGETS, PAGE_DEF_GRID_MAX, PAGE_DEF_MAX_BYTES, PAGE_DEF_KEY_MAX,
               PAGE_DEF_TOPIC_MAX, PAGE_DEF_LABEL_MAX, PAGE_DEF_UNIT_MAX);
  return n > 0 && static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : 0;
}

// Every page a swipe can reach, tier by tier (built-in, custom, cameras), as a
// string[]. A list that would not fit ends early rather than not being sent.
size_t write_page_keys(uint8_t *out, size_t cap, uint8_t *nt4_type) {
  size_t count = 0;
  for (size_t tier = 0; tier < kSwipeTierCount; ++tier) {
    count += swipe_tiers_target_count(tier);
  }
  // array16 header (3 bytes), patched at the end with how many fitted.
  if (cap < 3) {
    return 0;
  }
  size_t pos = 3;
  size_t written = 0;
  for (size_t tier = 0; tier < kSwipeTierCount && written < count; ++tier) {
    size_t n = 0;
    const PageDescriptor *pages = swipe_tiers_pages(tier, &n);
    for (size_t i = 0; i < n; ++i) {
      if (!swipe_tiers_is_target(tier, i)) {
        continue;
      }
      const size_t len =
          nt4_msgpack_write_string(pages[i].key, strlen(pages[i].key), out + pos, cap - pos);
      if (len == 0) {
        tier = kSwipeTierCount;  // out of room: stop here
        break;
      }
      pos += len;
      ++written;
    }
  }
  out[0] = 0xDC;
  out[1] = static_cast<uint8_t>(written >> 8);
  out[2] = static_cast<uint8_t>(written);
  *nt4_type = kNt4TypeStringArray;
  return pos;
}

}  // namespace

extern "C" size_t nt4_status_topic_value(nt4_status_topic_t topic, uint8_t *out, size_t cap,
                                         uint8_t *nt4_type) {
  switch (topic) {
    case NT4_STATUS_INFO:
      return write_formatted_string(out, cap, nt4_type, format_info);
    case NT4_STATUS_CURRENT_PAGE: {
      const char *key = page_manager_active_page_key();
      *nt4_type = kNt4TypeString;
      return nt4_msgpack_write_string(key, strlen(key), out, cap);
    }
    case NT4_STATUS_PAGE_KEYS:
      return write_page_keys(out, cap, nt4_type);
    case NT4_STATUS_PAGES:
      return write_formatted_string(out, cap, nt4_type, page_loader_format_status);
    case NT4_STATUS_TOPIC_COUNT:
      break;
  }
  return 0;
}
