#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>

// "Uptime" row of the diagnostics page: time since power-up in the two most
// significant units, so the text stays short and only changes once a second at
// worst: "41s", "7m 12s", "2h 05m", "3d 4h". Pure, host-tested
// (test_diagnostics_uptime).
inline void diagnostics_format_uptime(uint64_t seconds, char *out, size_t out_size) {
  if (out == nullptr || out_size == 0) {
    return;
  }
  const unsigned long s = static_cast<unsigned long>(seconds % 60);
  const unsigned long m = static_cast<unsigned long>((seconds / 60) % 60);
  const unsigned long h = static_cast<unsigned long>((seconds / 3600) % 24);
  const unsigned long d = static_cast<unsigned long>(seconds / 86400);
  if (seconds < 60) {
    std::snprintf(out, out_size, "%lus", s);
  } else if (seconds < 3600) {
    std::snprintf(out, out_size, "%lum %02lus", m, s);
  } else if (seconds < 86400) {
    std::snprintf(out, out_size, "%luh %02lum", h, m);
  } else {
    std::snprintf(out, out_size, "%lud %luh", d, h);
  }
}
