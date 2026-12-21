#pragma once

// The shared guts of the Systemcore hub protocol decoder, used by its three translation units --
// systemcore_diag_protocol.c (the state's definitions, the reset and invalidation, the getters,
// the formatting and the drift check), systemcore_diag_protocol_announce.c (the topic tables and
// the announce scan) and systemcore_diag_protocol_values.c (the binary value-frame decode) -- and
// by nothing else: everything public lives in systemcore_diag_protocol.h, which is included here.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "systemcore_diag_protocol.h"

// NT4 wire type tags (matches src/nt4/nt4_topics.h's nt4_value_type_t, duplicated rather than
// shared -- see systemcore_diag_protocol.h's header comment on why this module doesn't reuse
// that one's machinery).
enum {
  WIRE_BOOLEAN = 0,
  WIRE_DOUBLE = 1,
  WIRE_INT = 2,
  WIRE_STRING = 4,
  WIRE_RAW = 5,
};

// Every one of SYSDIAG_TOPIC_COUNT slots pays for slot_t's own size, so
// it's kept to just the three scalar shapes this module actually needs in
// most slots (bool/double/int64) -- the handful of topics whose value is
// bigger (a string, an array, or CANBUSINFO's 175-byte struct array) get
// their own small dedicated static storage below instead of forcing every
// slot to be sized for the largest one of them: sizing every slot for the
// largest value would push the AMOLED164 target's link past its RAM budget
// (see CLAUDE.md's "SRAM is nearly full").
typedef struct {
  int32_t id;  // -1 = not yet announced by the server
  bool valid;
  uint8_t wire_type;
  union {
    bool b;
    double d;
    int64_t i;
  } value;
} slot_t;

typedef struct {
  uint32_t rx_bytes, tx_bytes, rx_packets, tx_packets, errors;
  bool have;
} canivore_prev_t;

// The shared decode state, defined once by systemcore_diag_protocol.c.
extern slot_t sysdiag_slots[SYSDIAG_TOPIC_COUNT];

// Dedicated storage for the topics whose value doesn't fit slot_t's plain
// scalar union:
#define SYSDIAG_EMMC_STATUS_MAX 16  // "good"/"warning"/etc.
#define SYSDIAG_OSVER_MAX 40        // e.g. "limelightosr-2027.0.0-alpha14"
#define SYSDIAG_FAULTS_DATA_MAX 32  // struct:IOFaults is 30 bytes

extern char sysdiag_emmc_status[SYSDIAG_EMMC_STATUS_MAX];
extern char sysdiag_osver[SYSDIAG_OSVER_MAX];
extern uint8_t sysdiag_faults_data[SYSDIAG_FAULTS_DATA_MAX];
extern size_t sysdiag_faults_data_len;
extern double
    sysdiag_canbusutil[SYSTEMCORE_DIAG_CAN_BUS_COUNT * SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS];
extern size_t sysdiag_canbusutil_count;
extern double sysdiag_canbushealth[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
extern size_t sysdiag_canbushealth_count;

// CANBUSINFO's own 175-byte raw value (5 CanBusInfoEntry structs) is never
// kept around at all -- the widget only needs each bus's "fd" flag, so
// store_canbusinfo_fd_flags() decodes that field straight out of the incoming
// WS frame and keeps just 5 values plus their validity.
extern bool sysdiag_canbus_is_fd[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
extern bool sysdiag_canbus_is_fd_known[SYSTEMCORE_DIAG_CAN_BUS_COUNT];

// Bit i set = a value for slot i arrived with a wire type other than
// kSystemcoreDiagExpectedWireType[i] (the hub retyped that topic).
extern uint32_t sysdiag_type_mismatch_mask;

// The SmartIO channels' val and rate (the first two int32s of each struct:IOGet), decoded on arrival.
extern int32_t sysdiag_io_val[SYSTEMCORE_DIAG_IO_CHANNEL_COUNT];
extern int32_t sysdiag_io_rate[SYSTEMCORE_DIAG_IO_CHANNEL_COUNT];

// The on-demand topics whose value is more than a scalar. Everything here is decoded on arrival into just
// the fields something reads, never the whole value.
#define SYSDIAG_LANGUAGE_MAX 16
#define SYSDIAG_FRAMEWORK_MAX 24
#define SYSDIAG_WPILIB_MAX 24
#define SYSDIAG_CONSOLE_LINE_MAX 80
extern char sysdiag_language[SYSDIAG_LANGUAGE_MAX];
extern char sysdiag_framework[SYSDIAG_FRAMEWORK_MAX];
extern char sysdiag_wpilib[SYSDIAG_WPILIB_MAX];
extern char sysdiag_console_line[SYSDIAG_CONSOLE_LINE_MAX];
extern systemcore_diag_console_info_t sysdiag_error_info;
extern systemcore_diag_console_info_t sysdiag_crash_info;
extern systemcore_diag_net_t sysdiag_net[SYSDIAG_IFACE_COUNT];
extern float sysdiag_can_fps[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
extern size_t sysdiag_can_fps_count;
extern systemcore_diag_imu_t sysdiag_imu;

// Per CANivore candidate: the reading (see systemcore_diag_canivore_t) and the previous update's counters
// (32-bit: only differences are used, so a wrap is harmless), which the next update's deltas are taken from.
extern systemcore_diag_canivore_t sysdiag_canivore[SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT];
extern canivore_prev_t sysdiag_canivore_prev[SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT];

// Where a string topic's text lives.
bool sysdiag_string_storage(systemcore_diag_topic_t topic, char **dest, size_t *size);
