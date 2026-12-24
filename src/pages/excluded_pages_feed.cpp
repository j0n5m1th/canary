#include "pages/excluded_pages_feed.h"

#include <cstdint>

#include "debug_log.h"
#include "nt4/device_setting.h"
#include "nt4/networktables_ws.h"
#include "page_keys.h"
#include "pages/page_manager.h"
#include "pages/swipe_tiers.h"

namespace {

// As for every setting, this Board's own list, when not empty, overrides the common one.
DeviceSettingRefs s_refs;
uint32_t s_generation = 0;

uint32_t read_mask() {
  nt4_topic_ref_t *ref = &s_refs.device;
  const char *name = device_topic(DEVICE_TOPIC_EXCLUDED_PAGES);
  size_t count = 0;
  if (!nt4_get_string_array_count_ref(ref, name, &count) || count == 0) {
    ref = &s_refs.common;
    name = NT4_EXCLUDED_PAGES_TOPIC;
    if (!nt4_get_string_array_count_ref(ref, name, &count)) {
      return 0;
    }
  }
  uint32_t mask = 0;
  for (size_t i = 0; i < count; ++i) {
    char key[PAGE_KEY_BUFFER_SIZE];
    if (nt4_get_string_array_element_ref(ref, name, i, key, sizeof(key))) {
      mask |= swipe_tiers_exclusion_bit(key);
    }
  }
  return mask;
}

}  // namespace

void excluded_pages_feed_poll() {
  const uint32_t generation =
      device_setting_generation(s_refs, NT4_EXCLUDED_PAGES_TOPIC, DEVICE_TOPIC_EXCLUDED_PAGES);
  if (generation == s_generation) {
    return;
  }
  s_generation = generation;

  const uint32_t mask = read_mask();
  if (mask != swipe_tiers_excluded()) {
    debug_log_linef("[PageManager] excluded built-in pages changed (mask 0x%lx)\n",
                    static_cast<unsigned long>(mask));
    page_manager_set_excluded_pages(mask);
  }
}

void excluded_pages_feed_reset_for_test() {
  s_refs = {};
  s_generation = 0;
}
