#include "identity/device_identity.h"

#include <stddef.h>
#include <string.h>

#include "release_build.h"

// Each name is written out with a placeholder id that device_identity_init() overwrites in place:
// no formatting code, and each array is exactly as long as its topic.
#define ID_PLACEHOLDER "000000"
#define DEVICE_NAME(var, leaf) static char var[] = DEVICE_TOPIC_ROOT ID_PLACEHOLDER "/" leaf

_Static_assert(sizeof(ID_PLACEHOLDER) == DEVICE_ID_LEN + 1, "one placeholder character per id one");

DEVICE_NAME(s_prefix, "");
DEVICE_NAME(s_active_page, "ActivePage");
DEVICE_NAME(s_accent_color, "AccentColor");
DEVICE_NAME(s_render_orientation, "RenderOrientation");
DEVICE_NAME(s_pages_prefix, "Pages/");
// The developer triggers are never read by a release image, and their names are not in one.
#if CANARY_RELEASE
DEVICE_NAME(s_bootsel_mode, "");
DEVICE_NAME(s_log_save, "");
DEVICE_NAME(s_log_export, "");
#else
DEVICE_NAME(s_bootsel_mode, "BootselMode");
DEVICE_NAME(s_log_save, "LogSave");
DEVICE_NAME(s_log_export, "LogExport");
#endif
DEVICE_NAME(s_status_info, "Status/Info");
DEVICE_NAME(s_status_current_page, "Status/CurrentPage");
DEVICE_NAME(s_status_page_keys, "Status/PageKeys");
DEVICE_NAME(s_status_pages, "Status/Pages");
DEVICE_NAME(s_status_debug_log, "Status/DebugLog");
DEVICE_NAME(s_status_save_waiting, "Status/SaveWaiting");
DEVICE_NAME(s_status_saving, "Status/Saving");
DEVICE_NAME(s_excluded_pages, "ExcludedPages");

const char *const g_device_topics[DEVICE_TOPIC_COUNT] = {
    s_prefix,           s_active_page,         s_accent_color,     s_render_orientation,
    s_pages_prefix,     s_bootsel_mode,        s_log_save,         s_log_export,
    s_status_info,      s_status_current_page, s_status_page_keys, s_status_pages,
    s_status_debug_log, s_status_save_waiting, s_status_saving,    s_excluded_pages,
};

static char s_id[DEVICE_ID_LEN + 1] = ID_PLACEHOLDER;
static uint64_t s_hash;      // of the unique id: the device ID and the subnet come from it
static uint64_t s_mac_hash;  // a second, differently seeded one for the MAC

static uint64_t fnv1a(uint64_t seed, const uint8_t *data, size_t len) {
  uint64_t hash = seed;
  for (size_t i = 0; i < len; ++i) {
    hash ^= data[i];
    hash *= 0x100000001b3ull;
  }
  // FNV alone leaves the high bits weak for short inputs: finish with a mix.
  hash ^= hash >> 33;
  hash *= 0xff51afd7ed558ccdull;
  hash ^= hash >> 33;
  return hash;
}

void device_identity_init(const uint8_t raw_id[DEVICE_RAW_ID_BYTES]) {
  s_hash = fnv1a(0xcbf29ce484222325ull, raw_id, DEVICE_RAW_ID_BYTES);
  s_mac_hash = fnv1a(0x84222325cbf29ce4ull, raw_id, DEVICE_RAW_ID_BYTES);

  for (int i = 0; i < DEVICE_ID_LEN; ++i) {
    s_id[i] = "0123456789ABCDEF"[(s_hash >> (4 * (DEVICE_ID_LEN - 1 - i))) & 0xF];
  }
  for (size_t i = 0; i < DEVICE_TOPIC_COUNT; ++i) {
    memcpy((char *)g_device_topics[i] + sizeof(DEVICE_TOPIC_ROOT) - 1, s_id, DEVICE_ID_LEN);
  }
}

const char *device_id(void) {
  return s_id;
}

void device_mac(uint8_t out[DEVICE_MAC_BYTES]) {
  out[0] = 0x02;  // locally administered, unicast
  for (int i = 1; i < DEVICE_MAC_BYTES; ++i) {
    out[i] = (uint8_t)(s_mac_hash >> (8 * i));
  }
  out[DEVICE_MAC_BYTES - 1] &= 0xFE;
}

void device_link_subnet(uint8_t out[4]) {
  // 172.28.0.0/15 holds 16384 blocks of /29; the id's bits above the device ID's pick one. The
  // range stays clear of the Systemcore's own (172.26, 172.27 and 172.30) and of 10.TE.AM.
  const uint32_t offset = (uint32_t)((s_hash >> 24) & 0x3FFF) * 8u;
  out[0] = 172;
  out[1] = (uint8_t)(28u + (offset >> 16));
  out[2] = (uint8_t)(offset >> 8);
  out[3] = (uint8_t)offset;
}
