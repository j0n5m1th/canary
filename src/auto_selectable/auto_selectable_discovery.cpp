#include "auto_selectable/auto_selectable_discovery.h"

#include <cstdio>
#include <cstring>

#include "debug_log.h"
#include "nt4/networktables_ws.h"
#include "auto_selectable/auto_selectable_match.h"

namespace {

char s_base[auto_selectable::kBaseMax + 1] = {};
bool s_found = false;
uint32_t s_generation = 0;

// Whether this module holds a granted subscription to the search prefix.
bool s_prefix_held = false;

uint32_t s_last_scan_revision = 0;
uint32_t s_next_scan_ms = 0;
bool s_scan_scheduled = false;

void release_search_prefix() {
  if (s_prefix_held) {
    nt4_unsubscribe(auto_selectable::kSearchPrefix);
    s_prefix_held = false;
  }
}

// Looks for a Selectable named like an auto selectable in the topic table; latches
// the first one.
void scan_table() {
  for (size_t i = 0;; ++i) {
    const char *name = nt4_name_at(i);
    if (name == nullptr) {
      break;
    }
    char base[auto_selectable::kBaseMax + 1];
    if (!auto_selectable::type_topic_base(name, base, sizeof(base)) ||
        !auto_selectable::base_names_an_auto_selectable(base)) {
      continue;
    }
    char type[16];
    if (!nt4_get_string(name, type, sizeof(type)) ||
        !auto_selectable::type_value_is_selectable(type)) {
      continue;
    }
    std::memcpy(s_base, base, sizeof(s_base));
    s_found = true;
    ++s_generation;
    release_search_prefix();
    debug_log_linef("[AutoSelectable] found '%s'\n", s_base);
    return;
  }
}

}  // namespace

void auto_selectable_discovery_poll(uint32_t now_ms) {
  if (s_found) {
    release_search_prefix();
    s_scan_scheduled = false;
    return;
  }
  if (!s_prefix_held) {
    // Granted or not: if the set is full there is nothing to release, and the
    // scan below still finds a selectable another holder's subscription announced.
    s_prefix_held = nt4_subscribe(auto_selectable::kSearchPrefix);
    s_scan_scheduled = false;
  }
  const uint32_t revision = nt4_revision();
  if (!s_scan_scheduled) {
    s_scan_scheduled = true;
    s_next_scan_ms = now_ms;  // scan straight away on arriving
    s_last_scan_revision = revision - 1;
  }
  if (static_cast<int32_t>(now_ms - s_next_scan_ms) < 0) {
    return;
  }
  const bool gained = revision != s_last_scan_revision;
  s_last_scan_revision = revision;
  scan_table();
  if (!s_found) {
    s_next_scan_ms = now_ms + auto_selectable::next_scan_delay_ms(gained);
  }
}

void auto_selectable_discovery_release() {
  release_search_prefix();
  s_scan_scheduled = false;
}

bool auto_selectable_page_poll(uint32_t seen_generation, uint32_t now_ms) {
  if (s_generation != seen_generation) {
    return true;
  }
  if (!s_found) {
    auto_selectable_discovery_poll(now_ms);
  }
  return false;
}

bool auto_selectable_provide_status(char *out, size_t out_size) {
  std::snprintf(out, out_size, "%s", "None found");
  return true;
}

const char *auto_selectable_base() {
  return s_found ? s_base : nullptr;
}

uint32_t auto_selectable_generation() {
  return s_generation;
}

void auto_selectable_discovery_reset() {
  release_search_prefix();
  s_found = false;
  s_base[0] = '\0';
  ++s_generation;
  s_scan_scheduled = false;
  s_last_scan_revision = 0;
}
