#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "nt4/networktables_ws.h"
#include "nt4/nt4_topics.h"

// Copies a widget's NT4 topic name into its fixed-size member buffer: a null
// name becomes the empty string, and a name too long for the buffer is cut and
// still NUL-terminated.
template <size_t N>
inline void nt4_copy_topic_name(char (&dst)[N], const char *topic) {
  static_assert(N > 0, "topic buffer needs room for the terminator");
  std::strncpy(dst, topic != nullptr ? topic : "", N - 1);
  dst[N - 1] = '\0';
}

// One NT4 topic a widget reads: the name (a 64-byte buffer) and the cached lookup (nt4_topic_ref_t) that makes an unchanged topic cost no table
// search. The name is stored once here and handed to the *_ref reads, so a widget can't pair
// one topic's name with another topic's cache. Same footprint as the char[64] +
// nt4_topic_ref_t pair it replaces; every method is a one-line inline forward.
// NT4SwerveChassis keeps its raw buffers on purpose: its object file runs from SRAM
// (ld/default_text_excludes.incl) and the migration cost it 64 B of headroom.
class NT4BoundTopic {
public:
  // Fits a schema topic name: PAGE_DEF_TOPIC_MAX (63) + NUL; deliberately
  // shorter than the topic table's NT4_TOPIC_NAME_MAX (68).
  static constexpr size_t kNameMax = 64;

  void set(const char *name) {
    nt4_copy_topic_name(name_, name);
  }
  const char *name() const {
    return name_;
  }

  // "Has anything new arrived?": 0 while the topic is unknown or has no value, else a number
  // that changes on every stored value (nt4_value_generation_ref()).
  uint32_t generation() {
    return nt4_value_generation_ref(&ref_, name_);
  }

  bool get_bool(bool *value) {
    return nt4_get_bool_ref(&ref_, name_, value);
  }
  bool get_double(double *value) {
    return nt4_get_double_ref(&ref_, name_, value);
  }
  bool get_int(int64_t *value) {
    return nt4_get_int_ref(&ref_, name_, value);
  }
  bool get_string(char *out, size_t out_size) {
    return nt4_get_string_ref(&ref_, name_, out, out_size);
  }
  bool get_raw(uint8_t *out, size_t out_size, size_t *out_len) {
    return nt4_get_raw_ref(&ref_, name_, out, out_size, out_len);
  }

private:
  char name_[kNameMax];  // filled by set(); not zeroed here, to keep the constructors small
  nt4_topic_ref_t ref_ = {};
};
