// Taking turns with the other Canaries on the robot to save a support bundle. The Systemcore's
// bundle service holds one job: a second request deletes the first one's, a download in progress
// included (docs/internals/saved-logs.md), so only one Board may be saving at a time.
//
// The signal is whether a topic exists, so no values travel between Boards: a Board publishes
// Status/SaveWaiting from the moment it asks and Status/Saving as well once it saves, and listens
// for the names under /Canary/Devices/. The server removes them when the Board goes away, so
// nothing can stay stuck. A Board goes once it has waited kSettleMs, no other Board is saving, and
// no lower device ID is waiting. Flash-resident cold code.
#pragma once

#include <cstdint>

namespace log_turn {

constexpr uint32_t kSettleMs = 3000;  // for the other Boards' names to arrive
constexpr uint32_t kScanMs = 250;

// Joins the queue (leaving any earlier turn first).
void claim(uint32_t now_ms);
// Poll while claimed: true once the turn is this Board's, and from then on until release().
bool granted(uint32_t now_ms);
// Gives up the turn or the place in the queue. Does nothing when neither is held.
void release();

}  // namespace log_turn
