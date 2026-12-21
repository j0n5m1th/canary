#pragma once

// Pure, LVGL-free value-to-text formatting for LVKeyValue. Kept separate
// so the exact text LVKeyValue displays for a given value is
// unit-testable without a running LVGL context -- see
// tests/widgets/test_lv_key_value_format.cpp.

#include <cinttypes>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace lv_key_value {

// Formats value the same way LVKeyValue's int32_t overload displays it.
// Returns the number of characters written (excluding the NUL
// terminator), or 0 if it didn't fit in out_size.
inline size_t format_int(int32_t value, char *out, size_t out_size) {
  const int written = std::snprintf(out, out_size, "%" PRId32, value);
  if (written < 0 || static_cast<size_t>(written) >= out_size) {
    return 0;
  }
  return static_cast<size_t>(written);
}

// Formats value with the given number of decimal places, the same way
// LVKeyValue's double overload displays it. Returns the number of
// characters written (excluding the NUL terminator), or 0 if it didn't
// fit in out_size.
inline size_t format_double(double value, uint8_t decimal_places, char *out, size_t out_size) {
  const int written = std::snprintf(out, out_size, "%.*f", static_cast<int>(decimal_places), value);
  if (written < 0 || static_cast<size_t>(written) >= out_size) {
    return 0;
  }
  return static_cast<size_t>(written);
}

// Appends `unit` (verbatim -- the author includes any space, " m/s") to the NUL-terminated text in `out`.
// Returns false, leaving `out` unchanged, when it would not fit. A null or empty unit is a no-op (true).
inline bool append_unit(char *out, size_t out_size, const char *unit) {
  if (unit == nullptr || unit[0] == '\0') {
    return true;
  }
  size_t length = 0;
  while (out[length] != '\0') {
    ++length;
  }
  size_t unit_length = 0;
  while (unit[unit_length] != '\0') {
    ++unit_length;
  }
  if (length + unit_length + 1 > out_size) {
    return false;
  }
  for (size_t i = 0; i <= unit_length; ++i) {
    out[length + i] = unit[i];
  }
  return true;
}

// The exact text LVKeyValue's bool overload displays.
constexpr const char *bool_text(bool value) {
  return value ? "true" : "false";
}

}  // namespace lv_key_value
