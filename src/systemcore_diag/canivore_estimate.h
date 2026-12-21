#pragma once

#include <stdint.h>

// Estimating a CANivore's bus utilization from the Systemcore hub's counters. Pure, host-tested by
// test_canivore_estimate.
//
// The hub publishes /diagnostics/<iface> for a CANivore's kernel interface (can5, ...) but no utilization:
// the real figure lives only in the CANivore's own firmware (`caniv -i`, /sys/class/net/<iface>/ctre_info/
// busutil), neither of which the board can reach. What the hub does give is frame and byte counters, which
// is enough for an estimate of the time the frames occupied the wire: a per-frame cost for the arbitration
// phase and framing, plus the payload at the data-phase bit rate.
//
// Checked on a real Systemcore against the CANivore's own reading: a bus carrying ~170 received
// frames/s (44 B average) and ~120 transmitted frames/s (8 B average) read 2 % on the CANivore and 2.1 % by
// this estimate. It assumes the CAN-FD setup the CANivore comes up with (1 Mbit/s nominal, bit-rate
// switching to the data rate, 29-bit identifiers); a bus configured differently reads off by the ratio.

#define CANIVORE_NOMINAL_BPS 1000000.0
#define CANIVORE_DATA_BPS 10000000.0
// Bits at the nominal rate per frame: SOF, 29-bit identifier and control bits up to the bit-rate switch,
// then ACK, EOF and the interframe space.
#define CANIVORE_NOMINAL_BITS_PER_FRAME 50.0
// Bits at the data rate per frame besides the payload: ESI, DLC and a 21-bit CRC.
#define CANIVORE_DATA_BITS_PER_FRAME 26.0

// Seconds the wire was busy carrying `frames` frames holding `payload_bytes` bytes in all.
static inline double canivore_busy_seconds(uint32_t frames, uint32_t payload_bytes) {
  return (double)frames * (CANIVORE_NOMINAL_BITS_PER_FRAME / CANIVORE_NOMINAL_BPS +
                           CANIVORE_DATA_BITS_PER_FRAME / CANIVORE_DATA_BPS) +
         (double)payload_bytes * 8.0 / CANIVORE_DATA_BPS;
}

// Utilization in hundredths of a percent (0..10000) of `frames` / `payload_bytes` over `seconds`.
static inline uint16_t canivore_utilization_hundredths(uint32_t frames, uint32_t payload_bytes,
                                                       double seconds) {
  if (!(seconds > 0.0)) {
    return 0;
  }
  const double hundredths = canivore_busy_seconds(frames, payload_bytes) / seconds * 10000.0 + 0.5;
  return hundredths >= 10000.0 ? 10000 : (uint16_t)hundredths;
}
