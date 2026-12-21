#pragma once

#include <cstddef>
#include <cstdio>

// Pure formatting for LVCanStatus's utilization readout, host-tested by
// tests/widgets/test_lv_can_status_format.cpp.
//
// One decimal, truncated not rounded ("3.1%" for 3.14%, "99.9%" for 99.99%, so
// a bus never reads 100% until it is). Two decimals ("56.78%") filled a
// landscape column edge to edge, and the label broke the reading at the decimal
// point whenever it did not quite fit; tenths are narrower and carry all the
// precision a glance needs. A completely saturated bus reads "100%".

namespace lv_can_status {

// Longest result, with its terminator: "99.9%" and "100%" both fit well inside.
constexpr size_t kUtilizationTextMax = 8;

// `hundredths_percent` is 0..10000 for 0.00..100.00%; larger values read 100%.
inline void format_utilization(unsigned hundredths_percent, char *out, size_t out_size) {
  if (out == nullptr || out_size == 0) {
    return;
  }
  if (hundredths_percent >= 10000) {
    std::snprintf(out, out_size, "100%%");
    return;
  }
  const unsigned tenths = hundredths_percent / 10;
  std::snprintf(out, out_size, "%u.%u%%", tenths / 10, tenths % 10);
}

}  // namespace lv_can_status
