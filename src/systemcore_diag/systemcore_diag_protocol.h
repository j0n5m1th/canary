#pragma once

// Pure, host-tested logic for reading the Systemcore's internal/undocumented
// NT4 hub (port 6810) and its UDP "LLPhoneHome" discovery reply
// (port 5808/5809), for the "Overview" and "System" pages.
//
// This does NOT go through src/nt4/'s existing nt4_topics.c /
// nt4_announce.c / nt4_binary_frame.c: those are hardwired to ONE shared
// global topic table for THIS board's own (5810) NT4 connection. The
// internal hub is a second, independent NT4 server with its own,
// independently-assigned topic ids -- id 5 there means something unrelated
// to id 5 on the main connection. Feeding its announces/values through the
// shared table would risk one connection's value landing on the other
// connection's topic (matched purely by numeric id). This module keeps its
// own small, fixed table instead: every topic it will ever care about is
// known at compile time (there are only a handful, listed in
// kSystemcoreDiagTopicNames), so there's no need for the shared table's
// general by-name hash/dynamic-growth machinery either.

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "can_status.h"
#include "channel_status.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  SYSDIAG_TEAMNUM = 0,    // /sys/teamnum            int
  SYSDIAG_BATTERY,        // /sys/battery            double (volts)
  SYSDIAG_CANFD_ACTIVE,   // /mc/canfd_active        bool
  SYSDIAG_CANBUSUTIL,     // /diagnostics/canbusutil double[10], two utilization values per bus
  SYSDIAG_CANBUSHEALTH,   // /diagnostics/canbushealth double[5], 0 = healthy per bus
  SYSDIAG_CANBUSINFO,     // /diagnostics/canbusinfo raw, 5x CanBusInfoEntry (35 bytes each)
  SYSDIAG_CPU,            // /sys/cpu                double (percent)
  SYSDIAG_TEMP,           // /sys/temp               double (celsius)
  SYSDIAG_STORAGEAVAIL,   // /sys/storageavail       int (bytes)
  SYSDIAG_RAMAVAIL,       // /sys/ramAvail           int (bytes)
  SYSDIAG_EMMC_STATUS,    // /sys/emmc/status        string
  SYSDIAG_FAULTS_DATA,    // /sys/faults/data        raw, struct:IOFaults (30 bytes)
  SYSDIAG_OSVER,          // /sys/osver              string
  SYSDIAG_HAS_USER_CODE,  // /Netcomm/Status/HasUserCode bool: robot code (any language) is running
  SYSDIAG_IO0,            // /io/0/dataget raw, struct:IOGet (12 bytes): SmartIO channel 0
  SYSDIAG_IO1,            // /io/1/dataget
  SYSDIAG_IO2,            // /io/2/dataget
  SYSDIAG_IO3,            // /io/3/dataget
  SYSDIAG_IO4,            // /io/4/dataget
  SYSDIAG_IO5,            // /io/5/dataget
  // --- On-demand topics (below): subscribed only while a widget that reads them is on screen. -----------
  SYSDIAG_BROWNOUT,    // /sys/brownout                  int: nonzero = the supply browned out
  SYSDIAG_CURRENT3V3,  // /sys/current3v3                double (amps on the 3.3 V rail)
  SYSDIAG_IOFREQ,      // /sys/iofreq                    int (Hz: updates sent to the RT subsystem)
  SYSDIAG_IORXFREQ,    // /sys/iorxfreq                  int (Hz: updates received from it)
  SYSDIAG_FAULTCOUNT_CAN_DOWN,     // /sys/faultcounts/canbus_down      int
  SYSDIAG_FAULTCOUNT_CAN_UNAVAIL,  // /sys/faultcounts/canbus_unavail   int
  SYSDIAG_IMU_DATA,                // /imu/data                      raw, struct:IMUData (224 bytes)
  SYSDIAG_NET_WLAN0,               // /diagnostics/wlan0             double[10]
  SYSDIAG_NET_ETH0,                // /diagnostics/eth0              double[10]
  SYSDIAG_CANBUSFPS,       // /diagnostics/canbusfps         double[5], frames per second per bus
  SYSDIAG_CODE_READY,      // /Netcomm/Status/HasUserCodeReady    bool
  SYSDIAG_WATCHDOG,        // /Netcomm/Control/WatchdogActive     bool
  SYSDIAG_LANGUAGE,        // /Netcomm/Reporting/Usage/Language       string
  SYSDIAG_FRAMEWORK,       // /Netcomm/Reporting/Usage/Framework      string
  SYSDIAG_WPILIB_VERSION,  // /Netcomm/Reporting/Usage/WPILibVersion  string
  SYSDIAG_CONSOLE_LINE,  // /Netcomm/Console/ConsoleLine            string: the robot program's last line
  SYSDIAG_ERROR_INFO,  // /Netcomm/Console/ErrorInfo              raw, proto ProtobufErrorInfo
  SYSDIAG_CRASH_INFO,  // /Netcomm/Console/ProgramCrashInfo       raw, proto ProtobufProgramCrashInfo
  // The kernel interfaces a CANivore can come up as (/diagnostics/can0 ... can7, double[10]), see
  // SYSDIAG_CANIVORE_SLOT(). Only the ones that exist are announced.
  SYSDIAG_CANIVORE_FIRST,
  SYSDIAG_CANIVORE_LAST = SYSDIAG_CANIVORE_FIRST + 8 - 1,
  // The motor-controller banks: SYSTEMCORE_DIAG_MC_BANK_COUNT x SYSTEMCORE_DIAG_MC_BANK_FIELDS slots, use
  // SYSDIAG_MC_BANK_SLOT(). Empty on a bench with no motor controllers.
  SYSDIAG_MC_BANKS_FIRST,
  SYSDIAG_MC_BANKS_LAST = SYSDIAG_MC_BANKS_FIRST + 5 * 4 - 1,
  SYSDIAG_TOPIC_COUNT
} systemcore_diag_topic_t;

// The topics subscribed for the whole hub session (everything above the first on-demand one). The drift
// check and the 4 s summary cover just these: an on-demand topic is legitimately absent while unwanted.
enum { SYSDIAG_CORE_TOPIC_COUNT = SYSDIAG_BROWNOUT };

#define SYSTEMCORE_DIAG_MC_BANK_COUNT 5
#define SYSTEMCORE_DIAG_MC_BANK_FIELDS 4
typedef enum {
  SYSDIAG_MC_CURRENT_MA = 0,  // /mc/banks/N/current_ma             int
  SYSDIAG_MC_TEMP,            // /mc/banks/N/temp                   double (celsius)
  SYSDIAG_MC_FAST_FAULT,      // /mc/banks/N/overcurrent_fast_fault bool
  SYSDIAG_MC_SLOW_FAULT,      // /mc/banks/N/overcurrent_slow_fault bool
} systemcore_diag_mc_field_t;
#define SYSDIAG_MC_BANK_SLOT(bank, field)                                                       \
  ((systemcore_diag_topic_t)(SYSDIAG_MC_BANKS_FIRST + (bank) * SYSTEMCORE_DIAG_MC_BANK_FIELDS + \
                             (field)))

// The demand groups: which topics a widget needs, subscribed together. GROUP_CORE is always on.
typedef enum {
  SYSDIAG_GROUP_CORE = 0,
  SYSDIAG_GROUP_POWER,     // BROWNOUT, CURRENT3V3
  SYSDIAG_GROUP_IO_LINK,   // IOFREQ, IORXFREQ
  SYSDIAG_GROUP_FAULTS,    // the two CAN fault counters (the IOFaults counts are core)
  SYSDIAG_GROUP_IMU,       // IMU_DATA
  SYSDIAG_GROUP_NET,       // NET_WLAN0, NET_ETH0
  SYSDIAG_GROUP_CAN_FPS,   // CANBUSFPS
  SYSDIAG_GROUP_ROBOT,     // CODE_READY, WATCHDOG, LANGUAGE, FRAMEWORK, WPILIB_VERSION
  SYSDIAG_GROUP_CONSOLE,   // CONSOLE_LINE, ERROR_INFO, CRASH_INFO
  SYSDIAG_GROUP_MC_BANKS,  // every MC bank slot
  SYSDIAG_GROUP_CANIVORE,  // every CANIVORE slot
  SYSDIAG_GROUP_COUNT
} systemcore_diag_group_t;

systemcore_diag_group_t systemcore_diag_topic_group(systemcore_diag_topic_t topic);

// The longest topic name an announce is parsed with (longer names are not matched). The alert topics
// (alerts_hub.h) are the long ones: /Netcomm/Alerts/Phoenix 6/1/Pigeon 2 0 ("can_s2") Apply Configs
// Warning/active is 80 characters.
#define SYSDIAG_TOPIC_NAME_MAX 128

// Forgets every value of the group's topics (the hub stopped sending them when the group was unsubscribed,
// so what is left would only go stale). The announced ids stay.
void systemcore_diag_invalidate_group(systemcore_diag_group_t group);

// Topic names, in the same order as systemcore_diag_topic_t -- the single
// source of truth for both the subscribe request the transport builds and
// the announce-name matching below.
extern const char *const kSystemcoreDiagTopicNames[SYSDIAG_TOPIC_COUNT];

// NT4 wire type code each slot is expected to arrive as, and the OS image
// strings (/sys/osver) this module's decoding was validated on. Exposed for
// the drift check below and for tests.
extern const uint8_t kSystemcoreDiagExpectedWireType[SYSDIAG_TOPIC_COUNT];
extern const char *const kSystemcoreDiagValidatedOsVersions[];
extern const size_t kSystemcoreDiagValidatedOsVersionCount;

void systemcore_diag_protocol_reset(void);

// Matches name (as it appears in a server announce, e.g. "/sys/cpu") against
// kSystemcoreDiagTopicNames and remembers id -> slot for later
// systemcore_diag_protocol_ingest_binary_frame() calls. A name that isn't
// one of ours is silently ignored -- the hub announces ~250 topics; this
// module only tracks 14 of them.
void systemcore_diag_protocol_ingest_announce_name(uint32_t id, const char *name);

// Scans one WebSocket text-frame control message (a JSON array of
// {"method":...,"params":{...}} objects) for "announce" entries and calls
// systemcore_diag_protocol_ingest_announce_name() for each -- a minimal,
// purpose-built scanner, NOT nt4_announce_apply_text() (see this file's header
// comment for why that one can't be reused here). data need not be
// NUL-terminated.
void systemcore_diag_protocol_ingest_text_frame(const char *data, size_t len);

// Decodes one binary WS frame's back-to-back msgpack
// [id, timestamp, type, value] records (the same record shape
// nt4_binary_frame_apply() decodes) and stores any whose id matches a
// slot from a prior ingest_announce_name() call.
void systemcore_diag_protocol_ingest_binary_frame(const uint8_t *data, size_t len);

// Raw per-topic getters -- false if that slot has no value yet, or the
// value stored doesn't match the getter's type.
bool systemcore_diag_get_double(systemcore_diag_topic_t topic, double *out);
bool systemcore_diag_get_int(systemcore_diag_topic_t topic, int64_t *out);
bool systemcore_diag_get_bool(systemcore_diag_topic_t topic, bool *out);
bool systemcore_diag_get_string(systemcore_diag_topic_t topic, char *out, size_t out_size);
bool systemcore_diag_get_raw(systemcore_diag_topic_t topic, uint8_t *out, size_t out_size,
                             size_t *out_len);
bool systemcore_diag_get_double_array(systemcore_diag_topic_t topic, double *out, size_t max_count,
                                      size_t *out_count);

// Whichever bus's "fd" flag last arrived via SYSDIAG_CANBUSINFO -- decoded
// straight off the wire and kept as just this one bool/bus (see
// systemcore_diag_protocol.c's own comment); there's no generic raw getter
// for SYSDIAG_CANBUSINFO the way there is for SYSDIAG_FAULTS_DATA. False if
// no CANBUSINFO value has arrived yet, or bus_index is out of range.
bool systemcore_diag_get_canbus_is_fd(size_t bus_index, bool *out_is_fd);

// --- SmartIO channels (/io/N/dataget, struct:IOGet { int32 val; int32 rate; int32 period; }) -----------
#define SYSTEMCORE_DIAG_IO_CHANNEL_COUNT 6

// The last val / rate the hub sent for SmartIO channel `channel` (little-endian int32s at offsets 0 and 4
// of the raw value). False if that channel has no value yet or channel is out of range.
bool systemcore_diag_get_io_channel(size_t channel, int32_t *out_val, int32_t *out_rate);

// A channel is active while it reports a nonzero value or rate, idle otherwise (a channel_state_t).
uint8_t systemcore_diag_io_channel_state(int32_t val, int32_t rate);

// --- On-demand topics' decoded values ------------------------------------------------------------------
// (The scalar ones -- SYSDIAG_BROWNOUT, IOFREQ, the MC banks, ... -- use the plain getters above;
// systemcore_diag_get_string() also serves LANGUAGE, FRAMEWORK, WPILIB_VERSION and CONSOLE_LINE.)

// One network interface's /diagnostics/<name> array: [rx bytes, tx bytes, rx packets, tx packets, 4 error
// and drop counters, rx rate, tx rate], the rates in kilobits per second (checked against the byte counters
// over 13 s on a real Systemcore). Only these four are kept.
typedef struct {
  double rx_bytes;
  double tx_bytes;
  float rx_kbps;
  float tx_kbps;
} systemcore_diag_net_t;
typedef enum {
  SYSDIAG_IFACE_WLAN0 = 0,
  SYSDIAG_IFACE_ETH0,
  SYSDIAG_IFACE_COUNT
} systemcore_diag_iface_t;
// The hub topic of interface iface (a systemcore_diag_iface_t; anything else reads as ETH0).
systemcore_diag_topic_t systemcore_diag_net_topic(size_t iface);
bool systemcore_diag_get_net(size_t iface, systemcore_diag_net_t *out);

// /diagnostics/canbusfps: frames per second on each bus (RX + TX; checked against the kernel counters). The
// number of buses actually sent is in *out_count (at most max_count).
bool systemcore_diag_get_can_fps(float *out, size_t max_count, size_t *out_count);

// --- CANivore (/diagnostics/can0 ... can7: the same double[10] as a network interface) --------------------
// The hub names a CANivore by its kernel interface (can5 on the bench Systemcore) and never by its CANbus name
// ("canfd"), and publishes no utilization for it, so the protocol turns each update's counter deltas into a
// utilization estimate (canivore_estimate.h) as the value arrives.
#define SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT 8
#define SYSDIAG_CANIVORE_SLOT(n) ((systemcore_diag_topic_t)(SYSDIAG_CANIVORE_FIRST + (n)))

typedef struct {
  bool util_known;  // false until two updates have arrived (a rate needs a previous counter)
  uint16_t util_hundredths_percent;  // estimated, 0..10000
  uint16_t fps;                      // frames per second, receive plus transmit
  // How many updates carried an error or drop counter that had changed. Only ever compared for inequality.
  uint32_t error_seq;
} systemcore_diag_canivore_t;

// Interface n's latest reading (n = 5 for can5). False if the hub has not sent one (no such interface,
// or the group is not subscribed) or n is out of range.
bool systemcore_diag_get_canivore(size_t iface, systemcore_diag_canivore_t *out);

// The interface number in a name of the form "can<digits>" ("can5" -> 5); -1 for anything else.
int systemcore_diag_canivore_iface_from_name(const char *name);

// Which interface a page's CANivore name means. The name is the CANbus name the robot program uses, which
// the hub never shows, so it can only be matched when it is itself an interface name ("can5"); otherwise
// the lowest interface the hub has sent a reading for is the CANivore. -1 when none has been heard.
int systemcore_diag_canivore_pick(const char *name);

// The attitude and motion fields of /imu/data (struct:IMUData: accel[3] in g, gyro[3] in degrees per second,
// quat[4], then pitch / roll / yaw for each of the flat, landscape and portrait mountings, 224 bytes). The
// "flat" mounting's pitch and roll, and its wrapped, trimmed yaw, in degrees: the Systemcore lying level.
typedef struct {
  float accel[3];
  float gyro[3];
  float pitch;
  float roll;
  float yaw;
} systemcore_diag_imu_t;
bool systemcore_diag_get_imu(systemcore_diag_imu_t *out);

// /Netcomm/Console/ErrorInfo and ProgramCrashInfo (protobuf: IsError, ErrorCode, Details, Location,
// CallStack; the crash message has no first two). Only the flag, the code and the Details text are kept.
#define SYSTEMCORE_DIAG_CONSOLE_TEXT_MAX 80
typedef struct {
  bool is_error;  // ErrorInfo only: an error rather than a warning
  int32_t code;   // ErrorInfo only
  char text[SYSTEMCORE_DIAG_CONSOLE_TEXT_MAX];
} systemcore_diag_console_info_t;
// topic is SYSDIAG_ERROR_INFO or SYSDIAG_CRASH_INFO. False until one has arrived.
bool systemcore_diag_get_console_info(systemcore_diag_topic_t topic,
                                      systemcore_diag_console_info_t *out);

// Decodes the fields this module keeps from a protobuf message (varint and length-delimited fields only; an
// unknown field is skipped). Exposed for tests.
bool systemcore_diag_decode_console_proto(const uint8_t *data, size_t len, bool has_error_fields,
                                          systemcore_diag_console_info_t *out);

// True once the server has announced topic (an id was assigned via
// systemcore_diag_protocol_ingest_announce_name()), regardless of whether
// a value has arrived yet -- lets a caller tell "never subscribed/
// announced" apart from "announced but no value yet", which a plain
// get_*() failure can't distinguish. Diagnostic use only.
bool systemcore_diag_is_announced(systemcore_diag_topic_t topic);

// --- Formatting helpers -------------------------------------------------
// Pure: take already-fetched raw data rather than reaching back into the
// table themselves, so each is testable with synthetic input independent
// of the protocol/transport plumbing above.

#define SYSTEMCORE_DIAG_CAN_BUS_COUNT CAN_STATUS_BUS_COUNT
#define SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS 2
// Size of one packed CanBusInfoEntry within /diagnostics/canbusinfo's raw
// value: "double nominalMbps;double dataMbps;double samplePoint;double
// dataSamplePoint;bool fd;bool avail;bool up" (src/nt4's mirrored copy of
// the hub's own /.schema/struct:CanBusInfoEntry), tightly packed with no
// alignment padding -- confirmed against a real capture (4 doubles = 32
// bytes + 3 bools = 3 bytes = 35), matching the exact repeat period seen in
// a captured 175-byte canbusinfo value (5 buses x 35).
#define SYSTEMCORE_DIAG_CAN_BUS_INFO_ENTRY_SIZE 35

// Reads bus_index's "fd" flag out of a raw canbusinfo value. Fails if
// canbusinfo_len is too short to contain that bus's entry.
bool systemcore_diag_canbusinfo_is_fd(const uint8_t *canbusinfo, size_t canbusinfo_len,
                                      size_t bus_index, bool *out_is_fd);

// Builds a compact per-bus snapshot. Utilization is the sum of the two
// canbusutil percentage components for that bus. It is shown only when health
// and mode are known and healthy; missing/invalid inputs remain unknown.
// Bit i of is_fd_known_mask says bus i's fd flag is known (so an unknown
// flag on one bus never hides a later bus's); bit i of is_fd_mask is its value
// (ignored where the known bit is clear).
bool systemcore_diag_build_can_status(const double *canbusutil, size_t canbusutil_count,
                                      const double *canbushealth, size_t canbushealth_count,
                                      uint32_t is_fd_known_mask, uint32_t is_fd_mask,
                                      can_status_t *out);

// Formats "S0:OK S1:OK ..." from canbushealth (0 = healthy, matching the
// sibling /sys/faults/* topics' own "0 = no fault" convention; nonzero
// shows "FAULT" for that bus instead of "OK"). Fails if out is too small or
// count is 0.
bool systemcore_diag_format_can_health(const double *canbushealth, size_t count, char *out,
                                       size_t out_size);

// Decodes a raw struct:IOFaults value (6 leading bool bytes -- brownout,
// io, rsl, usb, display, imu, in that declaration order -- then 6 int32
// occurrence counts not used here, 30 bytes total) into "none" or a
// comma-separated list of the currently-active ones. Fails if
// faults_data_len < 6 (the counts aren't required) or out is too small.
bool systemcore_diag_format_faults(const uint8_t *faults_data, size_t faults_data_len, char *out,
                                   size_t out_size);

// The hardware subsystems the Systemcore's IO daemon reports on in the same IOFaults struct, as the
// Factory page (and the usb_ok / rsl_ok / io_ok / i2c_ok custom-page presets) shows them.
typedef enum {
  SYSDIAG_SUBSYSTEM_USB = 0,  // the USB link to the IO subsystem (`usb` flag)
  SYSDIAG_SUBSYSTEM_RSL,      // the Robot Signal Light (`rsl` flag)
  SYSDIAG_SUBSYSTEM_IO,       // the SmartIO subsystem (`io` flag)
  SYSDIAG_SUBSYSTEM_I2C,      // the I2C peripherals: the display and IMU flags both count
  SYSDIAG_SUBSYSTEM_DISPLAY,  // the onboard display alone (`display` flag)
  SYSDIAG_SUBSYSTEM_IMU,      // the IMU alone (`imu` flag)
  SYSDIAG_SUBSYSTEM_COUNT
} systemcore_diag_subsystem_t;

// True in *out_ok when the subsystem reports no fault in a raw struct:IOFaults value (the bool bytes are
// brownout, io, rsl, usb, display, imu). I2C is ok only while both the display and imu flags are clear.
// Fails if faults_len is too short to hold the flags or subsystem is out of range.
bool systemcore_diag_faults_subsystem_ok(const uint8_t *faults_data, size_t faults_len,
                                         systemcore_diag_subsystem_t subsystem, bool *out_ok);

// True in *out_active when the raw struct:IOFaults value's brownout flag (its first byte) is set. Not one
// of the subsystems above: a brownout is the supply, not a part of the IO daemon's hardware. Fails if
// faults_len is too short to hold the flags.
bool systemcore_diag_faults_brownout(const uint8_t *faults_data, size_t faults_len,
                                     bool *out_active);

// Formats a byte count as "N.N GB" (or "N MB" under 1 GB, "N B" under 1 MB).
void systemcore_diag_format_bytes(int64_t bytes, char *out, size_t out_size);

// --- Hub drift check (the hub is undocumented) --------------

// True if osver exactly matches one of kSystemcoreDiagValidatedOsVersions.
bool systemcore_diag_osver_is_validated(const char *osver);

// Compares what the hub has sent so far with what this module expects, for the core topics only
// (SYSDIAG_CORE_TOPIC_COUNT; an on-demand topic is absent whenever nothing wants it). Bit i
// (1 << slot) of each mask: missing = never announced; retyped = a value came
// with a different wire type than kSystemcoreDiagExpectedWireType; no_value =
// announced with the right type but no usable value yet. Masks may be NULL.
// Returns true when all three are empty. Only meaningful some seconds after
// the hub opened (subscriptions are issued one topic per request).
bool systemcore_diag_compat_check(uint32_t *missing_mask, uint32_t *retyped_mask,
                                  uint32_t *no_value_mask);

// "ok", or e.g. "missing=/sys/cpu retyped=/sys/temp no-value=...": topic
// names, truncated (never overrun) to out_size.
void systemcore_diag_format_compat(uint32_t missing_mask, uint32_t retyped_mask,
                                   uint32_t no_value_mask, char *out, size_t out_size);

// --- LLPhoneHome UDP discovery reply -------------------------------------
// Sending the literal payload "LLPhoneHome" to <systemcore-ip>:5808
// replies with "v2:h:robot:interfaces:eth0=A.B.C.D/mask/bcast;wlan0=...;..."
// (semicolon-separated iface=addr/mask/broadcast records) -- confirmed live
// against a real Systemcore. Not an
// NT4 topic at all; this is the only source found (after checking every
// NT4 channel) for the Systemcore's own interface addresses.

// Extracts iface's own address (the part before the first '/') from a
// phone-home reply into out. Fails if iface isn't present in the reply, or
// out is too small.
bool systemcore_diag_parse_phonehome_address(const char *reply, size_t reply_len, const char *iface,
                                             char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
