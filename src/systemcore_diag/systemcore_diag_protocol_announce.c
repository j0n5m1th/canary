// The Systemcore hub protocol's topic identity: the topic-name and expected-wire-type tables the
// server's announces are matched against, each topic's group, and the scanner for the JSON
// announce/unannounce control messages -- split out of systemcore_diag_protocol.c. Announce
// matching fills in the shared slots' ids (systemcore_diag_protocol_internal.h).

#include "systemcore_diag_protocol.h"
#include "systemcore_diag_protocol_internal.h"

#include <string.h>

#include "alerts/alerts_hub.h"

// One CANivore candidate interface's topic (n is a literal digit: it is stringized).
#define CANIVORE_NAME(n) [SYSDIAG_CANIVORE_FIRST + (n)] = "/diagnostics/can" #n
#define CANIVORE_WIRE_TYPE(n) [SYSDIAG_CANIVORE_FIRST + (n)] = 17

// One motor-controller bank's four topics (n is a literal digit: it is stringized).
#define MC_BANK_NAMES(n)                                                                           \
  [SYSDIAG_MC_BANKS_FIRST + (n) * 4 + SYSDIAG_MC_CURRENT_MA] = "/mc/banks/" #n "/current_ma",      \
                                      [SYSDIAG_MC_BANKS_FIRST + (n) * 4 + SYSDIAG_MC_TEMP] =       \
                                          "/mc/banks/" #n "/temp",                                 \
                                      [SYSDIAG_MC_BANKS_FIRST + (n) * 4 + SYSDIAG_MC_FAST_FAULT] = \
                                          "/mc/banks/" #n "/overcurrent_fast_fault",               \
                                      [SYSDIAG_MC_BANKS_FIRST + (n) * 4 + SYSDIAG_MC_SLOW_FAULT] = \
                                          "/mc/banks/" #n "/overcurrent_slow_fault"
#define MC_BANK_WIRE_TYPES(n)                                         \
  [SYSDIAG_MC_BANKS_FIRST + (n) * 4 +                                 \
      SYSDIAG_MC_CURRENT_MA] = 2,                                     \
      [SYSDIAG_MC_BANKS_FIRST + (n) * 4 + SYSDIAG_MC_TEMP] = 1,       \
      [SYSDIAG_MC_BANKS_FIRST + (n) * 4 + SYSDIAG_MC_FAST_FAULT] = 0, \
      [SYSDIAG_MC_BANKS_FIRST + (n) * 4 + SYSDIAG_MC_SLOW_FAULT] = 0

const char *const kSystemcoreDiagTopicNames[SYSDIAG_TOPIC_COUNT] = {
    [SYSDIAG_TEAMNUM] = "/sys/teamnum",
    [SYSDIAG_BATTERY] = "/sys/battery",
    [SYSDIAG_CANFD_ACTIVE] = "/mc/canfd_active",
    [SYSDIAG_CANBUSUTIL] = "/diagnostics/canbusutil",
    [SYSDIAG_CANBUSHEALTH] = "/diagnostics/canbushealth",
    [SYSDIAG_CANBUSINFO] = "/diagnostics/canbusinfo",
    [SYSDIAG_CPU] = "/sys/cpu",
    [SYSDIAG_TEMP] = "/sys/temp",
    [SYSDIAG_STORAGEAVAIL] = "/sys/storageavail",
    [SYSDIAG_RAMAVAIL] = "/sys/ramAvail",
    [SYSDIAG_EMMC_STATUS] = "/sys/emmc/status",
    [SYSDIAG_FAULTS_DATA] = "/sys/faults/data",
    [SYSDIAG_OSVER] = "/sys/osver",
    [SYSDIAG_HAS_USER_CODE] = "/Netcomm/Status/HasUserCode",
    [SYSDIAG_IO0] = "/io/0/dataget",
    [SYSDIAG_IO1] = "/io/1/dataget",
    [SYSDIAG_IO2] = "/io/2/dataget",
    [SYSDIAG_IO3] = "/io/3/dataget",
    [SYSDIAG_IO4] = "/io/4/dataget",
    [SYSDIAG_IO5] = "/io/5/dataget",
    [SYSDIAG_BROWNOUT] = "/sys/brownout",
    [SYSDIAG_CURRENT3V3] = "/sys/current3v3",
    [SYSDIAG_IOFREQ] = "/sys/iofreq",
    [SYSDIAG_IORXFREQ] = "/sys/iorxfreq",
    [SYSDIAG_FAULTCOUNT_CAN_DOWN] = "/sys/faultcounts/canbus_down",
    [SYSDIAG_FAULTCOUNT_CAN_UNAVAIL] = "/sys/faultcounts/canbus_unavail",
    [SYSDIAG_IMU_DATA] = "/imu/data",
    [SYSDIAG_NET_WLAN0] = "/diagnostics/wlan0",
    [SYSDIAG_NET_ETH0] = "/diagnostics/eth0",
    [SYSDIAG_CANBUSFPS] = "/diagnostics/canbusfps",
    [SYSDIAG_CODE_READY] = "/Netcomm/Status/HasUserCodeReady",
    [SYSDIAG_WATCHDOG] = "/Netcomm/Control/WatchdogActive",
    [SYSDIAG_LANGUAGE] = "/Netcomm/Reporting/Usage/Language",
    [SYSDIAG_FRAMEWORK] = "/Netcomm/Reporting/Usage/Framework",
    [SYSDIAG_WPILIB_VERSION] = "/Netcomm/Reporting/Usage/WPILibVersion",
    [SYSDIAG_CONSOLE_LINE] = "/Netcomm/Console/ConsoleLine",
    [SYSDIAG_ERROR_INFO] = "/Netcomm/Console/ErrorInfo",
    [SYSDIAG_CRASH_INFO] = "/Netcomm/Console/ProgramCrashInfo",
    CANIVORE_NAME(0),
    CANIVORE_NAME(1),
    CANIVORE_NAME(2),
    CANIVORE_NAME(3),
    CANIVORE_NAME(4),
    CANIVORE_NAME(5),
    CANIVORE_NAME(6),
    CANIVORE_NAME(7),
    MC_BANK_NAMES(0),
    MC_BANK_NAMES(1),
    MC_BANK_NAMES(2),
    MC_BANK_NAMES(3),
    MC_BANK_NAMES(4),
};

// The NT4 wire type each slot's value must arrive as. Only the type code of a
// value record is checked (the announce scanner reads just id and name), which
// is enough to notice a hub that retyped a topic -- see
// systemcore_diag_compat_check().
const uint8_t kSystemcoreDiagExpectedWireType[SYSDIAG_TOPIC_COUNT] = {
    [SYSDIAG_TEAMNUM] = 2,
    [SYSDIAG_BATTERY] = 1,
    [SYSDIAG_CANFD_ACTIVE] = 0,
    [SYSDIAG_CANBUSUTIL] = 17,
    [SYSDIAG_CANBUSHEALTH] = 17,
    [SYSDIAG_CANBUSINFO] = 5,
    [SYSDIAG_CPU] = 1,
    [SYSDIAG_TEMP] = 1,
    [SYSDIAG_STORAGEAVAIL] = 2,
    [SYSDIAG_RAMAVAIL] = 2,
    [SYSDIAG_EMMC_STATUS] = 4,
    [SYSDIAG_FAULTS_DATA] = 5,
    [SYSDIAG_OSVER] = 4,
    [SYSDIAG_HAS_USER_CODE] = 0,
    [SYSDIAG_IO0] = 5,
    [SYSDIAG_IO1] = 5,
    [SYSDIAG_IO2] = 5,
    [SYSDIAG_IO3] = 5,
    [SYSDIAG_IO4] = 5,
    [SYSDIAG_IO5] = 5,
    [SYSDIAG_BROWNOUT] = 2,
    [SYSDIAG_CURRENT3V3] = 1,
    [SYSDIAG_IOFREQ] = 2,
    [SYSDIAG_IORXFREQ] = 2,
    [SYSDIAG_FAULTCOUNT_CAN_DOWN] = 2,
    [SYSDIAG_FAULTCOUNT_CAN_UNAVAIL] = 2,
    [SYSDIAG_IMU_DATA] = 5,
    [SYSDIAG_NET_WLAN0] = 17,
    [SYSDIAG_NET_ETH0] = 17,
    [SYSDIAG_CANBUSFPS] = 17,
    [SYSDIAG_CODE_READY] = 0,
    [SYSDIAG_WATCHDOG] = 0,
    [SYSDIAG_LANGUAGE] = 4,
    [SYSDIAG_FRAMEWORK] = 4,
    [SYSDIAG_WPILIB_VERSION] = 4,
    [SYSDIAG_CONSOLE_LINE] = 4,
    [SYSDIAG_ERROR_INFO] = 5,
    [SYSDIAG_CRASH_INFO] = 5,
    CANIVORE_WIRE_TYPE(0),
    CANIVORE_WIRE_TYPE(1),
    CANIVORE_WIRE_TYPE(2),
    CANIVORE_WIRE_TYPE(3),
    CANIVORE_WIRE_TYPE(4),
    CANIVORE_WIRE_TYPE(5),
    CANIVORE_WIRE_TYPE(6),
    CANIVORE_WIRE_TYPE(7),
    MC_BANK_WIRE_TYPES(0),
    MC_BANK_WIRE_TYPES(1),
    MC_BANK_WIRE_TYPES(2),
    MC_BANK_WIRE_TYPES(3),
    MC_BANK_WIRE_TYPES(4),
};

systemcore_diag_group_t systemcore_diag_topic_group(systemcore_diag_topic_t topic) {
  if ((int)topic < (int)SYSDIAG_CORE_TOPIC_COUNT || (int)topic >= (int)SYSDIAG_TOPIC_COUNT) {
    return SYSDIAG_GROUP_CORE;
  }
  if (topic >= SYSDIAG_MC_BANKS_FIRST) {
    return SYSDIAG_GROUP_MC_BANKS;
  }
  if (topic >= SYSDIAG_CANIVORE_FIRST && topic <= SYSDIAG_CANIVORE_LAST) {
    return SYSDIAG_GROUP_CANIVORE;
  }
  switch (topic) {
    case SYSDIAG_BROWNOUT:
    case SYSDIAG_CURRENT3V3:
      return SYSDIAG_GROUP_POWER;
    case SYSDIAG_IOFREQ:
    case SYSDIAG_IORXFREQ:
      return SYSDIAG_GROUP_IO_LINK;
    case SYSDIAG_FAULTCOUNT_CAN_DOWN:
    case SYSDIAG_FAULTCOUNT_CAN_UNAVAIL:
      return SYSDIAG_GROUP_FAULTS;
    case SYSDIAG_IMU_DATA:
      return SYSDIAG_GROUP_IMU;
    case SYSDIAG_NET_WLAN0:
    case SYSDIAG_NET_ETH0:
      return SYSDIAG_GROUP_NET;
    case SYSDIAG_CANBUSFPS:
      return SYSDIAG_GROUP_CAN_FPS;
    case SYSDIAG_CODE_READY:
    case SYSDIAG_WATCHDOG:
    case SYSDIAG_LANGUAGE:
    case SYSDIAG_FRAMEWORK:
    case SYSDIAG_WPILIB_VERSION:
      return SYSDIAG_GROUP_ROBOT;
    case SYSDIAG_CONSOLE_LINE:
    case SYSDIAG_ERROR_INFO:
    case SYSDIAG_CRASH_INFO:
      return SYSDIAG_GROUP_CONSOLE;
    default:
      return SYSDIAG_GROUP_CORE;
  }
}

// A topic name and a lookup name match exactly, or after stripping one
// leading '/' from whichever side has it -- same leniency
// src/nt4/nt4_topics.c's names_equal() gives real announces, kept here so
// this module isn't stricter about the leading slash than the one it
// mirrors.
static bool names_equal(const char *a, const char *b) {
  if (strcmp(a, b) == 0) {
    return true;
  }
  const char *a_norm = a[0] == '/' ? a + 1 : a;
  const char *b_norm = b[0] == '/' ? b + 1 : b;
  return strcmp(a_norm, b_norm) == 0;
}

void systemcore_diag_protocol_ingest_announce_name(uint32_t id, const char *name) {
  if (name == NULL) {
    return;
  }
  for (size_t i = 0; i < SYSDIAG_TOPIC_COUNT; ++i) {
    if (names_equal(kSystemcoreDiagTopicNames[i], name)) {
      sysdiag_slots[i].id = (int32_t)id;
      return;
    }
  }
  // Not one of the fixed topics: an alert (/Netcomm/Alerts/...) if it matches, else not ours.
  (void)alerts_hub_announce(id, name);
}

// --- Minimal JSON announce scanner ---------------------------------------
// Purpose-built for exactly this connection's control messages: a top-level
// JSON array of {"method":"...","params":{...}} objects. Only "id" (a bare
// non-negative integer) and "name" (a quoted string, possibly containing
// "\/" escapes -- real ntcore serializes "/sys/cpu" as "\/sys\/cpu") are
// extracted from each "announce" object; every other field is ignored.

// Finds the end (index just past the matching '}') of the JSON object
// starting at data[start] (which must be '{'), tracking brace depth and
// skipping over string literals (so a '{' or '}' inside a quoted value,
// e.g. a topic name, is never mistaken for real nesting). Returns len if
// the object is never closed within data[0, len).
static size_t find_object_end(const char *data, size_t len, size_t start) {
  int depth = 0;
  bool in_string = false;
  for (size_t i = start; i < len; ++i) {
    const char c = data[i];
    if (in_string) {
      if (c == '\\') {
        ++i;  // skip the escaped character, whatever it is
      } else if (c == '"') {
        in_string = false;
      }
      continue;
    }
    if (c == '"') {
      in_string = true;
    } else if (c == '{') {
      ++depth;
    } else if (c == '}') {
      --depth;
      if (depth == 0) {
        return i + 1;
      }
    }
  }
  return len;
}

// True if needle (a plain, non-quoted substring like "\"method\":\"announce\"")
// appears anywhere in data[0, len).
static bool span_contains(const char *data, size_t len, const char *needle) {
  const size_t needle_len = strlen(needle);
  if (needle_len == 0 || needle_len > len) {
    return false;
  }
  for (size_t i = 0; i + needle_len <= len; ++i) {
    if (memcmp(data + i, needle, needle_len) == 0) {
      return true;
    }
  }
  return false;
}

// Finds key_quoted (e.g. "\"id\":") in data[0, len) and copies the
// following JSON scalar (bare token up to the next ',', '}', or whitespace
// for a number; a quoted, "\/"-unescaped string for a string) into out.
// Returns false if the key isn't present or the value doesn't fit.
static bool extract_number_field(const char *data, size_t len, const char *key_quoted,
                                 uint32_t *out_value) {
  const size_t key_len = strlen(key_quoted);
  for (size_t i = 0; i + key_len <= len; ++i) {
    if (memcmp(data + i, key_quoted, key_len) != 0) {
      continue;
    }
    size_t pos = i + key_len;
    uint32_t value = 0;
    bool any_digit = false;
    while (pos < len && data[pos] >= '0' && data[pos] <= '9') {
      value = value * 10 + (uint32_t)(data[pos] - '0');
      any_digit = true;
      ++pos;
    }
    if (!any_digit) {
      return false;
    }
    *out_value = value;
    return true;
  }
  return false;
}

static bool extract_string_field(const char *data, size_t len, const char *key_quoted, char *out,
                                 size_t out_size) {
  const size_t key_len = strlen(key_quoted);
  for (size_t i = 0; i + key_len <= len; ++i) {
    if (memcmp(data + i, key_quoted, key_len) != 0) {
      continue;
    }
    size_t pos = i + key_len;
    if (pos >= len || data[pos] != '"') {
      return false;
    }
    ++pos;
    size_t out_pos = 0;
    while (pos < len && data[pos] != '"') {
      char c = data[pos];
      if (c == '\\' && pos + 1 < len) {
        ++pos;
        c = data[pos];  // "\/" -> "/", "\\" -> "\\", etc. -- every escape
                        // NT4 topic names actually use is a single escaped
                        // character, so passing it through verbatim (after
                        // dropping the backslash) covers all of them.
      }
      if (out_pos + 1 >= out_size) {
        return false;
      }
      out[out_pos++] = c;
      ++pos;
    }
    if (pos >= len) {
      return false;  // string never closed
    }
    out[out_pos] = '\0';
    return true;
  }
  return false;
}

void systemcore_diag_protocol_ingest_text_frame(const char *data, size_t len) {
  // Skip to the outer '['.
  size_t i = 0;
  while (i < len && data[i] != '[') {
    ++i;
  }
  if (i >= len) {
    return;
  }
  ++i;

  while (i < len) {
    while (i < len && data[i] != '{') {
      if (data[i] == ']') {
        return;
      }
      ++i;
    }
    if (i >= len) {
      return;
    }
    const size_t obj_start = i;
    const size_t obj_end = find_object_end(data, len, obj_start);
    const char *obj = data + obj_start;
    const size_t obj_len = obj_end - obj_start;

    if (span_contains(obj, obj_len, "\"method\":\"announce\"")) {
      uint32_t id = 0;
      // Sized for the longest alert topic seen (80 characters, /Netcomm/Alerts/Phoenix 6/1/... Warning/active).
      char name[SYSDIAG_TOPIC_NAME_MAX];
      if (extract_number_field(obj, obj_len, "\"id\":", &id) &&
          extract_string_field(obj, obj_len, "\"name\":", name, sizeof(name))) {
        systemcore_diag_protocol_ingest_announce_name(id, name);
      }
    } else if (span_contains(obj, obj_len, "\"method\":\"unannounce\"")) {
      uint32_t id = 0;
      if (extract_number_field(obj, obj_len, "\"id\":", &id)) {
        alerts_hub_unannounce(id);
      }
    }
    i = obj_end;
  }
}
