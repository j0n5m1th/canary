// Whether this is the only Canary on the server. A lone Board also serves the plain
// /Canary/Status/* topics and writes /Canary/ActivePage, so a robot program written for one Board
// needs no Device ID; with more than one, those would overwrite each other, so they are withdrawn
// (docs/adr/0020).
//
// The Board listens for the other Boards' topic names, and after NT4_SOLO_SETTLE_MS of a connection
// with no other Board's Status/Info it is alone, until one appears. Flash-resident cold code.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define NT4_SOLO_SETTLE_MS 3000  // for the other Boards' names to arrive after connecting
#define NT4_SOLO_SCAN_MS 250

// Once per main-loop iteration.
void nt4_solo_poll(uint32_t now_ms);

#ifdef __cplusplus
}
#endif
