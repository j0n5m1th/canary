#pragma once

#include <cstdint>

namespace radio_client_schedule {

// Keep successful polls responsive while limiting retries for a missing radio.
constexpr uint32_t kPollIntervalMs = 1000;
constexpr uint32_t kRequestTimeoutMs = 2000;
constexpr uint32_t kRetryBackoffMs = 2000;

}  // namespace radio_client_schedule
