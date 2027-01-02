#include "pages/excluded_pages_feed.h"

#include <cstdint>

#include "canary_nt4/nt4_topic_names.h"
#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "nt4/nt4_binary_frame.h"
#include "page_keys.h"
#include "pages/page_manager.h"
#include "pages/swipe_tiers.h"
#include "pkg_version/pkg_version_client.h"

namespace {

nt4_topic_ref_t s_ref;
uint32_t s_generation = 0;
uint32_t s_listed = 0;  // the robot's list, as a mask

uint32_t read_mask() {
  size_t count = 0;
  if (!nt4_get_string_array_count_ref(&s_ref, NT4_EXCLUDED_PAGES_TOPIC, &count)) {
    return 0;
  }
  uint32_t mask = 0;
  for (size_t i = 0; i < count; ++i) {
    char key[PAGE_KEY_BUFFER_SIZE];
    if (nt4_get_string_array_element_ref(&s_ref, NT4_EXCLUDED_PAGES_TOPIC, i, key, sizeof(key))) {
      mask |= swipe_tiers_exclusion_bit(key);
    }
  }
  return mask;
}

}  // namespace

void excluded_pages_feed_init() {
  nt4_binary_frame_keep_whole(NT4_EXCLUDED_PAGES_TOPIC);
}

void excluded_pages_feed_poll() {
  const uint32_t generation = nt4_value_generation_ref(&s_ref, NT4_EXCLUDED_PAGES_TOPIC);
  if (generation != s_generation) {
    s_generation = generation;
    s_listed = read_mask();
  }

  // The Radio page needs the firewall rules the Systemcore package installs (ADR 0021).
  uint32_t mask = s_listed;
  if (!pkg_version_client_package_installed()) {
    mask |= swipe_tiers_exclusion_bit("Radio");
  }
  if (mask != swipe_tiers_excluded()) {
    debug_log_linef("[PageManager] excluded built-in pages changed (mask 0x%lx)\n",
                    static_cast<unsigned long>(mask));
    page_manager_set_excluded_pages(mask);
  }
}

void excluded_pages_feed_reset_for_test() {
  s_ref = {};
  s_generation = 0;
  s_listed = 0;
}
