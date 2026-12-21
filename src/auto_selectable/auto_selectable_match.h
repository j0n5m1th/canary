#pragma once

// Pure rules for finding the robot's autonomous-routine selectable among the
// Tunables: a WPILib 2027 Tunables `Selectable` is a base path ("/Tunables/Auto
// Selectable") whose child "<base>/.type" holds the string "Selectable" (docs/nt4-api.md).
// The Pre-Match page uses the first one whose name mentions "auto". Kept free of
// NT4 and LVGL so it is host-tested (tests/pages/test_auto_selectable_discovery.cpp).

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace auto_selectable {

// Where the search looks. Also the one prefix subscription the search holds.
constexpr const char *kSearchPrefix = "/Tunables/";

// While no selectable is found, the topic table is scanned this often. (A scan is
// also made one second after the table last gained a topic, since a topic's
// value can trail its announce.)
constexpr uint32_t kRescanIntervalMs = 5000;
constexpr uint32_t kRescanAfterNewTopicMs = 1000;

// Longest base path NT4Selectable can drive: its longest leaf, "/selected/value",
// must still fit NT4_TOPIC_NAME_MAX (68) -- see nt4_selectable.cpp.
constexpr size_t kBaseMax = 48;

constexpr const char *kTypeLeaf = "/.type";
constexpr const char *kSelectableType = "Selectable";

inline char lower(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

// Case-insensitive substring test. An empty needle matches.
inline bool contains_ignoring_case(const char *haystack, const char *needle) {
  if (haystack == nullptr || needle == nullptr) {
    return false;
  }
  const size_t needle_len = std::strlen(needle);
  if (needle_len == 0) {
    return true;
  }
  for (; *haystack != '\0'; ++haystack) {
    size_t i = 0;
    while (i < needle_len && haystack[i] != '\0' && lower(haystack[i]) == lower(needle[i])) {
      ++i;
    }
    if (i == needle_len) {
      return true;
    }
  }
  return false;
}

// If `topic` is "/Tunables/<...>/.type", copies "/Tunables/<...>" into base and
// returns true. False for any other name, for a base that is just the prefix, and
// for a base longer than base_size - 1 or kBaseMax (a selectable NT4Selectable could
// not drive).
inline bool type_topic_base(const char *topic, char *base, size_t base_size) {
  if (topic == nullptr || base == nullptr || base_size == 0) {
    return false;
  }
  const size_t prefix_len = std::strlen(kSearchPrefix);
  const size_t leaf_len = std::strlen(kTypeLeaf);
  const size_t len = std::strlen(topic);
  if (len <= prefix_len + leaf_len || std::strncmp(topic, kSearchPrefix, prefix_len) != 0 ||
      std::strcmp(topic + len - leaf_len, kTypeLeaf) != 0) {
    return false;
  }
  const size_t base_len = len - leaf_len;
  if (base_len >= base_size || base_len > kBaseMax) {
    return false;
  }
  std::memcpy(base, topic, base_len);
  base[base_len] = '\0';
  return true;
}

// Whether a base path names an autonomous selectable: "auto" (any case) somewhere
// after the "/Tunables/" prefix.
inline bool base_names_an_auto_selectable(const char *base) {
  const size_t prefix_len = std::strlen(kSearchPrefix);
  if (base == nullptr || std::strlen(base) <= prefix_len) {
    return false;
  }
  return contains_ignoring_case(base + prefix_len, "auto");
}

inline bool type_value_is_selectable(const char *value) {
  return value != nullptr && std::strcmp(value, kSelectableType) == 0;
}

// When the next scan is due, given whether the table gained topics since the last.
inline uint32_t next_scan_delay_ms(bool table_gained_topics) {
  return table_gained_topics ? kRescanAfterNewTopicMs : kRescanIntervalMs;
}

}  // namespace auto_selectable
