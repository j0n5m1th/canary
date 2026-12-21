#pragma once

#include <cstdint>

namespace sim_touch {
// Where the one simulated finger is, in the panel's own coordinates (the display is not rotated in
// these tests, so they are also the logical ones).
void set_finger(bool down, int32_t x, int32_t y);
// The next `count` register reads NACK (the controller does this about once in 1,300 reads).
void fail_next_reads(int count);
}  // namespace sim_touch
