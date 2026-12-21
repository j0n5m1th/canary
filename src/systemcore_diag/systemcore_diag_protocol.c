// The Systemcore hub protocol decoder's state and read side: the one definition of the state the
// three protocol translation units share (declared in systemcore_diag_protocol_internal.h), the
// reset and invalidation, the by-name getters, the formatting helpers and the hub drift check.
// The topic tables and announce scan are systemcore_diag_protocol_announce.c; the binary
// value-frame decode is systemcore_diag_protocol_values.c.

#include "systemcore_diag_protocol.h"
#include "systemcore_diag_protocol_internal.h"

#include <stdio.h>
#include <string.h>
#include <float.h>

slot_t sysdiag_slots[SYSDIAG_TOPIC_COUNT];
char sysdiag_emmc_status[SYSDIAG_EMMC_STATUS_MAX];
char sysdiag_osver[SYSDIAG_OSVER_MAX];
uint8_t sysdiag_faults_data[SYSDIAG_FAULTS_DATA_MAX];
size_t sysdiag_faults_data_len;
double sysdiag_canbusutil[SYSTEMCORE_DIAG_CAN_BUS_COUNT * SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS];
size_t sysdiag_canbusutil_count;
double sysdiag_canbushealth[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
size_t sysdiag_canbushealth_count;
bool sysdiag_canbus_is_fd[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
bool sysdiag_canbus_is_fd_known[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
uint32_t sysdiag_type_mismatch_mask;
int32_t sysdiag_io_val[SYSTEMCORE_DIAG_IO_CHANNEL_COUNT];
int32_t sysdiag_io_rate[SYSTEMCORE_DIAG_IO_CHANNEL_COUNT];
char sysdiag_language[SYSDIAG_LANGUAGE_MAX];
char sysdiag_framework[SYSDIAG_FRAMEWORK_MAX];
char sysdiag_wpilib[SYSDIAG_WPILIB_MAX];
char sysdiag_console_line[SYSDIAG_CONSOLE_LINE_MAX];
systemcore_diag_console_info_t sysdiag_error_info;
systemcore_diag_console_info_t sysdiag_crash_info;
systemcore_diag_net_t sysdiag_net[SYSDIAG_IFACE_COUNT];
float sysdiag_can_fps[SYSTEMCORE_DIAG_CAN_BUS_COUNT];
size_t sysdiag_can_fps_count;
systemcore_diag_imu_t sysdiag_imu;
systemcore_diag_canivore_t sysdiag_canivore[SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT];
canivore_prev_t sysdiag_canivore_prev[SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT];

static void clear_on_demand_value(systemcore_diag_topic_t topic);

void systemcore_diag_protocol_reset(void) {
  sysdiag_type_mismatch_mask = 0;
  memset(sysdiag_slots, 0, sizeof(sysdiag_slots));
  for (size_t i = 0; i < SYSDIAG_TOPIC_COUNT; ++i) {
    sysdiag_slots[i].id = -1;
  }
  sysdiag_emmc_status[0] = '\0';
  sysdiag_osver[0] = '\0';
  sysdiag_faults_data_len = 0;
  memset(sysdiag_io_val, 0, sizeof(sysdiag_io_val));
  memset(sysdiag_io_rate, 0, sizeof(sysdiag_io_rate));
  for (size_t i = SYSDIAG_CORE_TOPIC_COUNT; i < SYSDIAG_TOPIC_COUNT; ++i) {
    clear_on_demand_value((systemcore_diag_topic_t)i);
  }
  memset(sysdiag_canbusutil, 0, sizeof(sysdiag_canbusutil));
  sysdiag_canbusutil_count = 0;
  memset(sysdiag_canbushealth, 0, sizeof(sysdiag_canbushealth));
  sysdiag_canbushealth_count = 0;
  memset(sysdiag_canbus_is_fd, 0, sizeof(sysdiag_canbus_is_fd));
  memset(sysdiag_canbus_is_fd_known, 0, sizeof(sysdiag_canbus_is_fd_known));
}

static void clear_on_demand_value(systemcore_diag_topic_t topic) {
  sysdiag_slots[topic].valid = false;
  switch (topic) {
    case SYSDIAG_LANGUAGE:
      sysdiag_language[0] = '\0';
      break;
    case SYSDIAG_FRAMEWORK:
      sysdiag_framework[0] = '\0';
      break;
    case SYSDIAG_WPILIB_VERSION:
      sysdiag_wpilib[0] = '\0';
      break;
    case SYSDIAG_CONSOLE_LINE:
      sysdiag_console_line[0] = '\0';
      break;
    case SYSDIAG_ERROR_INFO:
      memset(&sysdiag_error_info, 0, sizeof(sysdiag_error_info));
      break;
    case SYSDIAG_CRASH_INFO:
      memset(&sysdiag_crash_info, 0, sizeof(sysdiag_crash_info));
      break;
    case SYSDIAG_NET_WLAN0:
      memset(&sysdiag_net[SYSDIAG_IFACE_WLAN0], 0, sizeof(sysdiag_net[0]));
      break;
    case SYSDIAG_NET_ETH0:
      memset(&sysdiag_net[SYSDIAG_IFACE_ETH0], 0, sizeof(sysdiag_net[0]));
      break;
    case SYSDIAG_CANBUSFPS:
      memset(sysdiag_can_fps, 0, sizeof(sysdiag_can_fps));
      sysdiag_can_fps_count = 0;
      break;
    case SYSDIAG_IMU_DATA:
      memset(&sysdiag_imu, 0, sizeof(sysdiag_imu));
      break;
    default:
      if (topic >= SYSDIAG_CANIVORE_FIRST && topic <= SYSDIAG_CANIVORE_LAST) {
        const size_t n = (size_t)(topic - SYSDIAG_CANIVORE_FIRST);
        memset(&sysdiag_canivore[n], 0, sizeof(sysdiag_canivore[n]));
        memset(&sysdiag_canivore_prev[n], 0, sizeof(sysdiag_canivore_prev[n]));
      }
      break;
  }
}

void systemcore_diag_invalidate_group(systemcore_diag_group_t group) {
  for (size_t i = SYSDIAG_CORE_TOPIC_COUNT; i < SYSDIAG_TOPIC_COUNT; ++i) {
    if (systemcore_diag_topic_group((systemcore_diag_topic_t)i) == group) {
      clear_on_demand_value((systemcore_diag_topic_t)i);
    }
  }
}

// --- Getters ---------------------------------------------------------------

bool systemcore_diag_get_double(systemcore_diag_topic_t topic, double *out) {
  if (topic >= SYSDIAG_TOPIC_COUNT || out == NULL)
    return false;
  const slot_t *s = &sysdiag_slots[topic];
  if (!s->valid || s->wire_type != WIRE_DOUBLE)
    return false;
  *out = s->value.d;
  return true;
}

bool systemcore_diag_get_int(systemcore_diag_topic_t topic, int64_t *out) {
  if (topic >= SYSDIAG_TOPIC_COUNT || out == NULL)
    return false;
  const slot_t *s = &sysdiag_slots[topic];
  if (!s->valid || s->wire_type != WIRE_INT)
    return false;
  *out = s->value.i;
  return true;
}

bool systemcore_diag_get_bool(systemcore_diag_topic_t topic, bool *out) {
  if (topic >= SYSDIAG_TOPIC_COUNT || out == NULL)
    return false;
  const slot_t *s = &sysdiag_slots[topic];
  if (!s->valid || s->wire_type != WIRE_BOOLEAN)
    return false;
  *out = s->value.b;
  return true;
}

bool systemcore_diag_get_string(systemcore_diag_topic_t topic, char *out, size_t out_size) {
  if (out == NULL || out_size == 0)
    return false;
  char *src;
  size_t src_size;
  if (topic >= SYSDIAG_TOPIC_COUNT || !sysdiag_string_storage(topic, &src, &src_size)) {
    return false;
  }
  if (!sysdiag_slots[topic].valid)
    return false;
  const size_t length = strlen(src);
  if (length >= out_size)
    return false;
  memcpy(out, src, length + 1);
  return true;
}

bool systemcore_diag_get_raw(systemcore_diag_topic_t topic, uint8_t *out, size_t out_size,
                             size_t *out_len) {
  if (out == NULL || out_len == NULL)
    return false;
  if (topic != SYSDIAG_FAULTS_DATA || !sysdiag_slots[topic].valid)
    return false;
  if (sysdiag_faults_data_len > out_size)
    return false;
  memcpy(out, sysdiag_faults_data, sysdiag_faults_data_len);
  *out_len = sysdiag_faults_data_len;
  return true;
}

bool systemcore_diag_get_double_array(systemcore_diag_topic_t topic, double *out, size_t max_count,
                                      size_t *out_count) {
  if (out == NULL || out_count == NULL)
    return false;
  const double *src;
  size_t stored_count;
  if (topic == SYSDIAG_CANBUSUTIL) {
    src = sysdiag_canbusutil;
    stored_count = sysdiag_canbusutil_count;
  } else if (topic == SYSDIAG_CANBUSHEALTH) {
    src = sysdiag_canbushealth;
    stored_count = sysdiag_canbushealth_count;
  } else {
    return false;
  }
  if (!sysdiag_slots[topic].valid)
    return false;
  const size_t n = stored_count < max_count ? stored_count : max_count;
  memcpy(out, src, n * sizeof(double));
  *out_count = n;
  return true;
}

bool systemcore_diag_get_io_channel(size_t channel, int32_t *out_val, int32_t *out_rate) {
  if (out_val == NULL || out_rate == NULL || channel >= SYSTEMCORE_DIAG_IO_CHANNEL_COUNT ||
      !sysdiag_slots[SYSDIAG_IO0 + channel].valid) {
    return false;
  }
  *out_val = sysdiag_io_val[channel];
  *out_rate = sysdiag_io_rate[channel];
  return true;
}

uint8_t systemcore_diag_io_channel_state(int32_t val, int32_t rate) {
  return (val != 0 || rate != 0) ? CHANNEL_ACTIVE : CHANNEL_IDLE;
}

systemcore_diag_topic_t systemcore_diag_net_topic(size_t iface) {
  return iface == SYSDIAG_IFACE_WLAN0 ? SYSDIAG_NET_WLAN0 : SYSDIAG_NET_ETH0;
}

bool systemcore_diag_get_net(size_t iface, systemcore_diag_net_t *out) {
  if (out == NULL || iface >= SYSDIAG_IFACE_COUNT)
    return false;
  if (!sysdiag_slots[systemcore_diag_net_topic(iface)].valid)
    return false;
  *out = sysdiag_net[iface];
  return true;
}

bool systemcore_diag_get_can_fps(float *out, size_t max_count, size_t *out_count) {
  if (out == NULL || out_count == NULL || !sysdiag_slots[SYSDIAG_CANBUSFPS].valid)
    return false;
  const size_t n = sysdiag_can_fps_count < max_count ? sysdiag_can_fps_count : max_count;
  memcpy(out, sysdiag_can_fps, n * sizeof(float));
  *out_count = n;
  return true;
}

bool systemcore_diag_get_canivore(size_t iface, systemcore_diag_canivore_t *out) {
  if (out == NULL || iface >= SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT ||
      !sysdiag_slots[SYSDIAG_CANIVORE_FIRST + iface].valid)
    return false;
  *out = sysdiag_canivore[iface];
  return true;
}

int systemcore_diag_canivore_iface_from_name(const char *name) {
  if (name == NULL || strncmp(name, "can", 3) != 0 || name[3] < '0' || name[3] > '9')
    return -1;
  int n = 0;
  for (const char *c = name + 3; *c != '\0'; ++c) {
    if (*c < '0' || *c > '9' || n > 1000)
      return -1;
    n = n * 10 + (*c - '0');
  }
  return n;
}

int systemcore_diag_canivore_pick(const char *name) {
  const int named = systemcore_diag_canivore_iface_from_name(name);
  if (named >= 0 && named < SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT &&
      sysdiag_slots[SYSDIAG_CANIVORE_FIRST + named].valid)
    return named;
  for (int n = 0; n < SYSTEMCORE_DIAG_CANIVORE_IFACE_COUNT; ++n) {
    if (sysdiag_slots[SYSDIAG_CANIVORE_FIRST + n].valid)
      return n;
  }
  return -1;
}

bool systemcore_diag_get_imu(systemcore_diag_imu_t *out) {
  if (out == NULL || !sysdiag_slots[SYSDIAG_IMU_DATA].valid)
    return false;
  *out = sysdiag_imu;
  return true;
}

bool systemcore_diag_get_console_info(systemcore_diag_topic_t topic,
                                      systemcore_diag_console_info_t *out) {
  if (out == NULL || (topic != SYSDIAG_ERROR_INFO && topic != SYSDIAG_CRASH_INFO) ||
      !sysdiag_slots[topic].valid)
    return false;
  *out = topic == SYSDIAG_ERROR_INFO ? sysdiag_error_info : sysdiag_crash_info;
  return true;
}

bool systemcore_diag_is_announced(systemcore_diag_topic_t topic) {
  return topic < SYSDIAG_TOPIC_COUNT && sysdiag_slots[topic].id >= 0;
}

bool systemcore_diag_get_canbus_is_fd(size_t bus_index, bool *out_is_fd) {
  if (out_is_fd == NULL || bus_index >= SYSTEMCORE_DIAG_CAN_BUS_COUNT ||
      !sysdiag_canbus_is_fd_known[bus_index]) {
    return false;
  }
  *out_is_fd = sysdiag_canbus_is_fd[bus_index];
  return true;
}

// --- Formatting -------------------------------------------------------

bool systemcore_diag_canbusinfo_is_fd(const uint8_t *canbusinfo, size_t canbusinfo_len,
                                      size_t bus_index, bool *out_is_fd) {
  if (canbusinfo == NULL || out_is_fd == NULL)
    return false;
  const size_t offset = bus_index * SYSTEMCORE_DIAG_CAN_BUS_INFO_ENTRY_SIZE;
  // fd is the 5th field, after 4 doubles (32 bytes): offset + 32.
  const size_t fd_offset = offset + 32;
  if (fd_offset >= canbusinfo_len)
    return false;
  *out_is_fd = canbusinfo[fd_offset] != 0;
  return true;
}

static bool finite_double(double value) {
  return value == value && value <= DBL_MAX && value >= -DBL_MAX;
}

bool systemcore_diag_build_can_status(const double *canbusutil, size_t canbusutil_count,
                                      const double *canbushealth, size_t canbushealth_count,
                                      uint32_t is_fd_known_mask, uint32_t is_fd_mask,
                                      can_status_t *out) {
  if (out == NULL)
    return false;
  memset(out, 0, sizeof(*out));

  bool has_data = false;
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    can_bus_status_t *bus = &out->buses[i];
    if ((is_fd_known_mask >> i) & 1u) {
      bus->can_fd_known = true;
      bus->can_fd = ((is_fd_mask >> i) & 1u) != 0;
      has_data = true;
    }

    if (canbushealth == NULL || i >= canbushealth_count || !finite_double(canbushealth[i])) {
      continue;
    }

    bus->health = canbushealth[i] == 0.0 ? CAN_BUS_HEALTHY : CAN_BUS_UNHEALTHY;
    has_data = true;
    const size_t utilization_index = i * SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS;
    if (bus->health != CAN_BUS_HEALTHY || !bus->can_fd_known || canbusutil == NULL ||
        utilization_index + SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS > canbusutil_count) {
      continue;
    }

    const double first_component = canbusutil[utilization_index];
    const double second_component = canbusutil[utilization_index + 1];
    if (!finite_double(first_component) || !finite_double(second_component))
      continue;
    // On a classic CAN 2.0 bus the hub's second component is exactly
    // first / 100 (143 of 143 live samples):
    // not a second traffic share, so adding it overstated the load by 1%. An
    // FD bus keeps the sum (arbitration phase + data phase); that layout has
    // not been observed live, as no FD bus was available.
    double utilization = bus->can_fd ? first_component + second_component : first_component;
    if (!finite_double(utilization))
      continue;
    if (utilization < 0.0)
      utilization = 0.0;
    if (utilization > 100.0)
      utilization = 100.0;
    bus->utilization_hundredths_percent = (uint16_t)(utilization * 100.0 + 0.5);
    bus->utilization_known = true;
  }
  return has_data;
}

bool systemcore_diag_format_can_health(const double *canbushealth, size_t count, char *out,
                                       size_t out_size) {
  if (canbushealth == NULL || count == 0 || out == NULL || out_size == 0)
    return false;
  size_t written = 0;
  for (size_t i = 0; i < count; ++i) {
    const int n = snprintf(out + written, out_size - written, "%sS%zu:%s", i == 0 ? "" : " ", i,
                           canbushealth[i] == 0.0 ? "OK" : "FAULT");
    if (n < 0 || (size_t)n >= out_size - written)
      return false;
    written += (size_t)n;
  }
  return true;
}

// The one declaration of struct:IOFaults' leading bool bytes, in declaration
// order: the three fault readers below index the wire data and name the bytes
// exclusively through this enum. A new fault byte is added here once.
enum { kFaultBrownout = 0, kFaultIo, kFaultRsl, kFaultUsb, kFaultDisplay, kFaultImu, kFaultCount };
// Each name is keyed to its offset by a designated initializer, so the table
// cannot silently drift out of the enum's order.
static const char *const kFaultNames[kFaultCount] = {
    [kFaultBrownout] = "Brownout", [kFaultIo] = "IO",           [kFaultRsl] = "RSL",
    [kFaultUsb] = "USB",           [kFaultDisplay] = "Display", [kFaultImu] = "IMU",
};

bool systemcore_diag_format_faults(const uint8_t *faults_data, size_t faults_data_len, char *out,
                                   size_t out_size) {
  if (faults_data == NULL || faults_data_len < kFaultCount || out == NULL || out_size == 0)
    return false;
  size_t written = 0;
  bool any = false;
  for (size_t i = 0; i < kFaultCount; ++i) {
    if (faults_data[i] == 0)
      continue;
    const int n =
        snprintf(out + written, out_size - written, "%s%s", any ? ", " : "", kFaultNames[i]);
    if (n < 0 || (size_t)n >= out_size - written)
      return false;
    written += (size_t)n;
    any = true;
  }
  if (!any) {
    if (out_size < 5)
      return false;
    memcpy(out, "none", 5);
  }
  return true;
}

bool systemcore_diag_faults_subsystem_ok(const uint8_t *faults_data, size_t faults_len,
                                         systemcore_diag_subsystem_t subsystem, bool *out_ok) {
  if (faults_data == NULL || out_ok == NULL || faults_len < kFaultCount) {
    return false;
  }
  bool fault;
  switch (subsystem) {
    case SYSDIAG_SUBSYSTEM_USB:
      fault = faults_data[kFaultUsb] != 0;
      break;
    case SYSDIAG_SUBSYSTEM_RSL:
      fault = faults_data[kFaultRsl] != 0;
      break;
    case SYSDIAG_SUBSYSTEM_IO:
      fault = faults_data[kFaultIo] != 0;
      break;
    case SYSDIAG_SUBSYSTEM_I2C:
      fault = faults_data[kFaultDisplay] != 0 || faults_data[kFaultImu] != 0;
      break;
    case SYSDIAG_SUBSYSTEM_DISPLAY:
      fault = faults_data[kFaultDisplay] != 0;
      break;
    case SYSDIAG_SUBSYSTEM_IMU:
      fault = faults_data[kFaultImu] != 0;
      break;
    case SYSDIAG_SUBSYSTEM_COUNT:
    default:
      return false;
  }
  *out_ok = !fault;
  return true;
}

bool systemcore_diag_faults_brownout(const uint8_t *faults_data, size_t faults_len,
                                     bool *out_active) {
  if (faults_data == NULL || out_active == NULL || faults_len < kFaultCount) {
    return false;
  }
  *out_active = faults_data[kFaultBrownout] != 0;
  return true;
}

void systemcore_diag_format_bytes(int64_t bytes, char *out, size_t out_size) {
  if (out == NULL || out_size == 0)
    return;
  if (bytes < 0)
    bytes = 0;
  const double gb = (double)bytes / (1024.0 * 1024.0 * 1024.0);
  if (gb >= 1.0) {
    snprintf(out, out_size, "%.1f GB", gb);
    return;
  }
  const double mb = (double)bytes / (1024.0 * 1024.0);
  if (mb >= 1.0) {
    snprintf(out, out_size, "%.0f MB", mb);
    return;
  }
  snprintf(out, out_size, "%lld B", (long long)bytes);
}

bool systemcore_diag_parse_phonehome_address(const char *reply, size_t reply_len, const char *iface,
                                             char *out, size_t out_size) {
  if (reply == NULL || iface == NULL || out == NULL || out_size == 0)
    return false;
  // Records start right after the "interfaces:" marker; scanning from
  // there (rather than from byte 0) means a record boundary is simply
  // "the byte right after this scan's start, or right after a ';'" -- no
  // need to special-case the prefix's own punctuation.
  static const char kMarker[] = "interfaces:";
  const size_t marker_len = sizeof(kMarker) - 1;
  size_t scan_start = 0;
  bool found_marker = false;
  for (size_t i = 0; i + marker_len <= reply_len; ++i) {
    if (memcmp(reply + i, kMarker, marker_len) == 0) {
      scan_start = i + marker_len;
      found_marker = true;
      break;
    }
  }
  if (!found_marker)
    return false;

  const size_t iface_len = strlen(iface);
  for (size_t i = scan_start; i + iface_len < reply_len; ++i) {
    if (reply[i + iface_len] != '=')
      continue;
    if (memcmp(reply + i, iface, iface_len) != 0)
      continue;
    // Must be at a record boundary -- right at scan_start, or right after
    // a ';' -- so "wlan0=" never matches inside some other, longer name.
    if (i != scan_start && reply[i - 1] != ';')
      continue;
    size_t pos = i + iface_len + 1;
    size_t written = 0;
    while (pos < reply_len && reply[pos] != '/' && reply[pos] != ';') {
      if (written + 1 >= out_size)
        return false;
      out[written++] = reply[pos++];
    }
    if (written == 0)
      return false;
    out[written] = '\0';
    return true;
  }
  return false;
}

// --- Hub drift check ---------------------------------------------------------

// OS images this decode was checked against on real hardware. Add a string here only after
// checking the new image the same way.
const char *const kSystemcoreDiagValidatedOsVersions[] = {
    "limelightosr-2027.0.0-alpha14",
};
const size_t kSystemcoreDiagValidatedOsVersionCount =
    sizeof(kSystemcoreDiagValidatedOsVersions) / sizeof(kSystemcoreDiagValidatedOsVersions[0]);

bool systemcore_diag_osver_is_validated(const char *osver) {
  if (osver == NULL)
    return false;
  for (size_t i = 0; i < kSystemcoreDiagValidatedOsVersionCount; ++i) {
    if (strcmp(osver, kSystemcoreDiagValidatedOsVersions[i]) == 0)
      return true;
  }
  return false;
}

bool systemcore_diag_compat_check(uint32_t *missing_mask, uint32_t *retyped_mask,
                                  uint32_t *no_value_mask) {
  uint32_t missing = 0, retyped = 0, no_value = 0;
  for (size_t i = 0; i < SYSDIAG_CORE_TOPIC_COUNT; ++i) {
    const uint32_t bit = (uint32_t)(1u << i);
    if (sysdiag_slots[i].id < 0) {
      missing |= bit;
    } else if (sysdiag_type_mismatch_mask & bit) {
      retyped |= bit;
    } else if (!sysdiag_slots[i].valid) {
      no_value |= bit;
    }
  }
  if (missing_mask != NULL)
    *missing_mask = missing;
  if (retyped_mask != NULL)
    *retyped_mask = retyped;
  if (no_value_mask != NULL)
    *no_value_mask = no_value;
  return (missing | retyped | no_value) == 0;
}

static size_t append_topic_list(char *out, size_t out_size, size_t written, const char *label,
                                uint32_t mask) {
  if (mask == 0)
    return written;
  int n = snprintf(out + written, out_size - written, "%s%s=", written == 0 ? "" : " ", label);
  if (n < 0 || (size_t)n >= out_size - written)
    return out_size - 1;
  written += (size_t)n;
  bool first = true;
  for (size_t i = 0; i < SYSDIAG_CORE_TOPIC_COUNT; ++i) {
    if (!((mask >> i) & 1u))
      continue;
    n = snprintf(out + written, out_size - written, "%s%s", first ? "" : ",",
                 kSystemcoreDiagTopicNames[i]);
    if (n < 0 || (size_t)n >= out_size - written)
      return out_size - 1;  // truncated
    written += (size_t)n;
    first = false;
  }
  return written;
}

void systemcore_diag_format_compat(uint32_t missing_mask, uint32_t retyped_mask,
                                   uint32_t no_value_mask, char *out, size_t out_size) {
  if (out == NULL || out_size == 0)
    return;
  out[0] = '\0';
  size_t written = 0;
  written = append_topic_list(out, out_size, written, "missing", missing_mask);
  written = append_topic_list(out, out_size, written, "retyped", retyped_mask);
  written = append_topic_list(out, out_size, written, "no-value", no_value_mask);
  if (written == 0)
    snprintf(out, out_size, "ok");
}
