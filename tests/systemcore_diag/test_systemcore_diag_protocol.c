#include <string.h>

#include "unity.h"

#include "alerts/alerts_hub.h"
#include "alerts/alerts_table.h"
#include "systemcore_diag_protocol.h"

void setUp(void) {
  systemcore_diag_protocol_reset();
  alerts_hub_reset();
  alerts_table_reset();
}
void tearDown(void) {}

// --- announce + binary frame round trip -----------------------------------

static void test_announce_then_double_value_round_trips(void) {
  systemcore_diag_protocol_ingest_text_frame(
      "[{\"method\":\"announce\",\"params\":{\"id\":42,\"name\":\"\\/sys\\/cpu\","
      "\"properties\":{},\"type\":\"double\"}}]",
      1000);

  // [42, 12345 (timestamp), 1 (double), 7.5]
  const uint8_t frame[] = {
      0x94, 0xCD, 0x00, 0x2A,                                // fixarray(4), id=42 (uint16)
      0xCD, 0x30, 0x39,                                      // timestamp=12345 (uint16)
      0x01,                                                  // type=1 (double)
      0xCB, 0x40, 0x1E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // 7.5
  };
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));

  double value;
  TEST_ASSERT_TRUE(systemcore_diag_get_double(SYSDIAG_CPU, &value));
  TEST_ASSERT_EQUAL_DOUBLE(7.5, value);
}

static void test_unannounced_id_is_ignored(void) {
  // No announce processed -- id 99 matches nothing.
  const uint8_t frame[] = {
      0x94, 0x63, 0x00, 0x01, 0xC3,  // [99, 0, 1(?), true] -- garbage type/value, doesn't matter
  };
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  double value;
  TEST_ASSERT_FALSE(systemcore_diag_get_double(SYSDIAG_CPU, &value));
}

static void test_int_value(void) {
  systemcore_diag_protocol_ingest_announce_name(5, "/sys/teamnum");
  const uint8_t frame[] = {
      0x94, 0x05, 0x00, 0x02,  // [5, 0, type=2(int)]
      0xCD, 0x04, 0xD2,        // value = 1234 (uint16)
  };
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  int64_t value;
  TEST_ASSERT_TRUE(systemcore_diag_get_int(SYSDIAG_TEAMNUM, &value));
  TEST_ASSERT_EQUAL_INT64(1234, value);
}

static void test_bool_value(void) {
  systemcore_diag_protocol_ingest_announce_name(7, "/mc/canfd_active");
  const uint8_t frame[] = {0x94, 0x07, 0x00, 0x00, 0xC3};  // [7, 0, bool, true]
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  bool value;
  TEST_ASSERT_TRUE(systemcore_diag_get_bool(SYSDIAG_CANFD_ACTIVE, &value));
  TEST_ASSERT_TRUE(value);
}

// BEHAVIOR: SYSDIAG-006
static void test_has_user_code_value(void) {
  systemcore_diag_protocol_reset();
  systemcore_diag_protocol_ingest_announce_name(11, "/Netcomm/Status/HasUserCode");
  bool value = true;
  TEST_ASSERT_FALSE(systemcore_diag_get_bool(SYSDIAG_HAS_USER_CODE, &value));  // no value yet
  const uint8_t frame[] = {0x94, 0x0B, 0x00, 0x00, 0xC3};  // [11, 0, bool, true]
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  TEST_ASSERT_TRUE(systemcore_diag_get_bool(SYSDIAG_HAS_USER_CODE, &value));
  TEST_ASSERT_TRUE(value);
  const uint8_t off[] = {0x94, 0x0B, 0x00, 0x00, 0xC2};  // robot code stopped
  systemcore_diag_protocol_ingest_binary_frame(off, sizeof(off));
  TEST_ASSERT_TRUE(systemcore_diag_get_bool(SYSDIAG_HAS_USER_CODE, &value));
  TEST_ASSERT_FALSE(value);
}

static void test_string_value(void) {
  systemcore_diag_protocol_ingest_announce_name(9, "/sys/emmc/status");
  // [9, 0, type=4(string), "good"]
  const uint8_t frame[] = {0x94, 0x09, 0x00, 0x04, 0xA4, 'g', 'o', 'o', 'd'};
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  char out[32];
  TEST_ASSERT_TRUE(systemcore_diag_get_string(SYSDIAG_EMMC_STATUS, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("good", out);
}

static void test_raw_value(void) {
  systemcore_diag_protocol_ingest_announce_name(11, "/sys/faults/data");
  uint8_t payload[30] = {0};
  payload[2] = 1;  // "rsl" fault active
  uint8_t frame[4 + 2 + 30];
  size_t pos = 0;
  frame[pos++] = 0x94;
  frame[pos++] = 0x0B;  // id=11
  frame[pos++] = 0x00;  // timestamp=0
  frame[pos++] = 0x05;  // type=5(raw)
  frame[pos++] = 0xC4;  // bin8
  frame[pos++] = 30;
  memcpy(frame + pos, payload, sizeof(payload));
  pos += sizeof(payload);

  systemcore_diag_protocol_ingest_binary_frame(frame, pos);
  uint8_t out[64];
  size_t out_len;
  TEST_ASSERT_TRUE(systemcore_diag_get_raw(SYSDIAG_FAULTS_DATA, out, sizeof(out), &out_len));
  TEST_ASSERT_EQUAL_size_t(30, out_len);
  TEST_ASSERT_EQUAL_UINT8(1, out[2]);
}

static void test_canbusutil_double_array_value(void) {
  systemcore_diag_protocol_ingest_announce_name(21, "/diagnostics/canbusutil");
  uint8_t frame[4 + 1 + 1 + 9 * 10];
  size_t pos = 0;
  frame[pos++] = 0x94;
  frame[pos++] = 0x15;
  frame[pos++] = 0x00;
  frame[pos++] = 17;
  frame[pos++] = 0x9A;  // fixarray(10)
  const double values[10] = {0.0, 0.0, 0.0, 0.0, 3.0437415, 0.09879675, 0.0, 0.0, 0.0, 0.0};
  for (size_t i = 0; i < 10; ++i) {
    frame[pos++] = 0xCB;
    uint64_t bits;
    memcpy(&bits, &values[i], sizeof(bits));
    for (int b = 7; b >= 0; --b) {
      frame[pos++] = (uint8_t)(bits >> (8 * b));
    }
  }
  systemcore_diag_protocol_ingest_binary_frame(frame, pos);

  double out[10];
  size_t count;
  TEST_ASSERT_TRUE(systemcore_diag_get_double_array(SYSDIAG_CANBUSUTIL, out, 10, &count));
  TEST_ASSERT_EQUAL_size_t(10, count);
  TEST_ASSERT_EQUAL_DOUBLE(3.0437415, out[4]);
  TEST_ASSERT_EQUAL_DOUBLE(0.09879675, out[5]);
}

// --- announce scanner edge cases -------------------------------------------

static void test_announce_scanner_ignores_non_announce_methods(void) {
  systemcore_diag_protocol_ingest_text_frame("[{\"method\":\"unannounce\",\"params\":{\"id\":42}}]",
                                             1000);
  // No crash, and nothing should resolve since no "announce" was seen.
  systemcore_diag_protocol_ingest_announce_name(42,
                                                "/sys/cpu");  // sanity: direct call still works
  double value;
  TEST_ASSERT_FALSE(systemcore_diag_get_double(SYSDIAG_CPU, &value));
}

static void test_announce_scanner_handles_multiple_objects_batched(void) {
  systemcore_diag_protocol_ingest_text_frame(
      "[{\"method\":\"announce\",\"params\":{\"id\":1,\"name\":\"\\/sys\\/"
      "teamnum\",\"type\":\"int\"}},"
      "{\"method\":\"announce\",\"params\":{\"id\":2,\"name\":\"\\/sys\\/"
      "osver\",\"type\":\"string\"}}]",
      1000);
  const uint8_t frame1[] = {0x94, 0x01, 0x00, 0x02, 0xCD, 0x04, 0xD2};  // teamnum=1234
  systemcore_diag_protocol_ingest_binary_frame(frame1, sizeof(frame1));
  int64_t team;
  TEST_ASSERT_TRUE(systemcore_diag_get_int(SYSDIAG_TEAMNUM, &team));
  TEST_ASSERT_EQUAL_INT64(1234, team);
}

// --- CAN utilization / health / faults ------------------------------------

// BEHAVIOR: SYSDIAG-002
static void test_can_status_healthy_zero_and_canfd_utilization(void) {
  const double utilization[CAN_STATUS_BUS_COUNT * SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS] = {
      0.0, 0.0, 0.0, 0.0, 3.0437415, 0.09879675, 0.0, 0.0, 0.0, 0.0};
  const double health[CAN_STATUS_BUS_COUNT] = {0.0, 0.0, 0.0, 0.0, 0.0};
  const uint32_t is_fd_known = 0x1F, is_fd = 1u << 2;
  can_status_t status;

  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(
      utilization, CAN_STATUS_BUS_COUNT * SYSTEMCORE_DIAG_CAN_UTIL_VALUES_PER_BUS, health,
      CAN_STATUS_BUS_COUNT, is_fd_known, is_fd, &status));
  TEST_ASSERT_EQUAL_UINT8(CAN_BUS_HEALTHY, status.buses[0].health);
  TEST_ASSERT_TRUE(status.buses[0].utilization_known);
  TEST_ASSERT_EQUAL_UINT16(0, status.buses[0].utilization_hundredths_percent);
  TEST_ASSERT_TRUE(status.buses[0].can_fd_known);
  TEST_ASSERT_FALSE(status.buses[0].can_fd);
  TEST_ASSERT_TRUE(status.buses[2].utilization_known);
  TEST_ASSERT_EQUAL_UINT16(314, status.buses[2].utilization_hundredths_percent);
  TEST_ASSERT_TRUE(status.buses[2].can_fd_known);
  TEST_ASSERT_TRUE(status.buses[2].can_fd);
}

static void test_can_status_fault_and_missing_values_remain_distinct(void) {
  const double health[2] = {0.0, 1.0};
  can_status_t status;

  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(NULL, 0, health, 2, 0, 0, &status));
  TEST_ASSERT_EQUAL_UINT8(CAN_BUS_HEALTHY, status.buses[0].health);
  TEST_ASSERT_FALSE(status.buses[0].can_fd_known);
  TEST_ASSERT_FALSE(status.buses[0].utilization_known);
  TEST_ASSERT_EQUAL_UINT8(CAN_BUS_UNHEALTHY, status.buses[1].health);
  TEST_ASSERT_FALSE(status.buses[1].utilization_known);
  TEST_ASSERT_EQUAL_UINT8(CAN_BUS_HEALTH_UNKNOWN, status.buses[2].health);
  TEST_ASSERT_FALSE(status.buses[2].can_fd_known);
  TEST_ASSERT_FALSE(status.buses[2].utilization_known);

  TEST_ASSERT_FALSE(systemcore_diag_build_can_status(NULL, 0, NULL, 0, 0, 0, &status));
  TEST_ASSERT_EQUAL_UINT8(CAN_BUS_HEALTH_UNKNOWN, status.buses[0].health);

  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(NULL, 0, health, 1, 0, 0, &status));
  TEST_ASSERT_EQUAL_UINT8(CAN_BUS_HEALTHY, status.buses[0].health);
  TEST_ASSERT_FALSE(status.buses[0].can_fd_known);
  TEST_ASSERT_FALSE(status.buses[0].utilization_known);
}

static void test_can_status_sums_components_and_requires_complete_pair(void) {
  const double utilization[5] = {60.0, 50.0, 0.0, 0.0, 3.0};
  const double health[CAN_STATUS_BUS_COUNT] = {0.0, 0.0, 0.0, 0.0, 0.0};
  const uint32_t is_fd_known = 0x1F, is_fd = 1u << 0;
  can_status_t status;

  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(utilization, 5, health, CAN_STATUS_BUS_COUNT,
                                                    is_fd_known, is_fd, &status));
  TEST_ASSERT_TRUE(status.buses[0].utilization_known);
  TEST_ASSERT_EQUAL_UINT16(10000, status.buses[0].utilization_hundredths_percent);
  TEST_ASSERT_FALSE(status.buses[2].utilization_known);
}

// BEHAVIOR: SYSDIAG-005
// Live: on a classic 1 Mbit bus the hub's second canbusutil
// component is exactly first / 100, so only an FD bus adds the two.
static void test_can_status_classic_bus_uses_first_component_only(void) {
  const double utilization[10] = {0.0, 0.0, 0.0, 0.0, 5.5177307, 0.055177307, 0.0, 0.0, 10.0, 5.0};
  const double health[CAN_STATUS_BUS_COUNT] = {0.0, 0.0, 0.0, 0.0, 0.0};
  can_status_t status;

  // Bus 2 classic, bus 4 FD.
  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(utilization, 10, health, CAN_STATUS_BUS_COUNT,
                                                    0x1Fu, 1u << 4, &status));
  TEST_ASSERT_EQUAL_UINT16(552, status.buses[2].utilization_hundredths_percent);
  TEST_ASSERT_EQUAL_UINT16(1500, status.buses[4].utilization_hundredths_percent);
}

static void test_can_status_rounds_utilization_to_hundredths(void) {
  const double utilization[10] = {0.0, 0.0, 0.0, 0.0, 3.046, 0.0, 0.0, 0.0, 0.0, 0.0};
  const double health[CAN_STATUS_BUS_COUNT] = {0.0, 0.0, 0.0, 0.0, 0.0};
  const uint32_t is_fd_known = 0x1F, is_fd = 1u << 2;
  can_status_t status;

  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(utilization, 10, health, CAN_STATUS_BUS_COUNT,
                                                    is_fd_known, is_fd, &status));
  TEST_ASSERT_TRUE(status.buses[2].utilization_known);
  TEST_ASSERT_EQUAL_UINT16(305, status.buses[2].utilization_hundredths_percent);
}

// BEHAVIOR: SYSDIAG-004
static void test_can_status_unknown_fd_flag_does_not_blank_later_buses(void) {
  const double utilization[10] = {1.0, 1.0, 2.0, 2.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
  const double health[CAN_STATUS_BUS_COUNT] = {0.0, 0.0, 0.0, 0.0, 0.0};
  can_status_t status;

  // Bus 0 unknown, bus 1 known (fd), bus 2 known (classic).
  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(utilization, 10, health, CAN_STATUS_BUS_COUNT,
                                                    0x6u, 0x2u, &status));
  TEST_ASSERT_FALSE(status.buses[0].can_fd_known);
  TEST_ASSERT_FALSE(status.buses[0].utilization_known);
  TEST_ASSERT_TRUE(status.buses[1].can_fd_known);
  TEST_ASSERT_TRUE(status.buses[1].can_fd);
  TEST_ASSERT_TRUE(status.buses[1].utilization_known);
  TEST_ASSERT_EQUAL_UINT16(400, status.buses[1].utilization_hundredths_percent);
  TEST_ASSERT_TRUE(status.buses[2].can_fd_known);
  TEST_ASSERT_FALSE(status.buses[2].can_fd);
  TEST_ASSERT_FALSE(status.buses[3].can_fd_known);

  // All unknown: no modes, no utilization, health still reported.
  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(utilization, 10, health, CAN_STATUS_BUS_COUNT,
                                                    0, 0x1Fu, &status));
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    TEST_ASSERT_FALSE(status.buses[i].can_fd_known);
    TEST_ASSERT_FALSE(status.buses[i].utilization_known);
    TEST_ASSERT_EQUAL_UINT8(CAN_BUS_HEALTHY, status.buses[i].health);
  }

  // All known: every bus shows mode and utilization.
  TEST_ASSERT_TRUE(systemcore_diag_build_can_status(utilization, 10, health, CAN_STATUS_BUS_COUNT,
                                                    0x1Fu, 0x01u, &status));
  for (size_t i = 0; i < CAN_STATUS_BUS_COUNT; ++i) {
    TEST_ASSERT_TRUE(status.buses[i].can_fd_known);
  }
  TEST_ASSERT_TRUE(status.buses[0].can_fd);
  TEST_ASSERT_FALSE(status.buses[1].can_fd);
  TEST_ASSERT_TRUE(status.buses[0].utilization_known);
  TEST_ASSERT_EQUAL_UINT16(200, status.buses[0].utilization_hundredths_percent);
  TEST_ASSERT_TRUE(status.buses[1].utilization_known);
}

static void test_canbusinfo_fd_flags_decode_from_wire(void) {
  systemcore_diag_protocol_ingest_announce_name(20, "/diagnostics/canbusinfo");
  uint8_t canbusinfo[SYSTEMCORE_DIAG_CAN_BUS_INFO_ENTRY_SIZE * SYSTEMCORE_DIAG_CAN_BUS_COUNT] = {0};
  canbusinfo[2 * SYSTEMCORE_DIAG_CAN_BUS_INFO_ENTRY_SIZE + 32] = 1;  // fd=true for bus 2

  uint8_t frame[7 + sizeof(canbusinfo)];  // array + id + ts + type + bin16 tag + 2 length bytes
  size_t pos = 0;
  frame[pos++] = 0x94;
  frame[pos++] = 20;
  frame[pos++] = 0x00;
  frame[pos++] =
      0x05;  // type=5(raw) -- unused by the dispatch for this slot, but present on the wire
  frame[pos++] = 0xC5;  // bin16 (175 bytes needs the 2-byte-length form)
  frame[pos++] = (uint8_t)(sizeof(canbusinfo) >> 8);
  frame[pos++] = (uint8_t)(sizeof(canbusinfo) & 0xFF);
  memcpy(frame + pos, canbusinfo, sizeof(canbusinfo));
  pos += sizeof(canbusinfo);

  systemcore_diag_protocol_ingest_binary_frame(frame, pos);

  bool is_fd;
  TEST_ASSERT_TRUE(systemcore_diag_get_canbus_is_fd(2, &is_fd));
  TEST_ASSERT_TRUE(is_fd);
  TEST_ASSERT_TRUE(systemcore_diag_get_canbus_is_fd(0, &is_fd));
  TEST_ASSERT_FALSE(is_fd);
  TEST_ASSERT_FALSE(systemcore_diag_get_canbus_is_fd(CAN_STATUS_BUS_COUNT, &is_fd));

  // A later truncated value must not make buses with missing entries look
  // like known CAN 2.0 buses or retain their previous flags.
  const uint8_t partial[6 + 33] = {0x94, 20, 0x00, 0x05, 0xC4, 0x21};
  systemcore_diag_protocol_ingest_binary_frame(partial, sizeof(partial));
  TEST_ASSERT_TRUE(systemcore_diag_get_canbus_is_fd(0, &is_fd));
  TEST_ASSERT_FALSE(is_fd);
  TEST_ASSERT_FALSE(systemcore_diag_get_canbus_is_fd(1, &is_fd));
  TEST_ASSERT_FALSE(systemcore_diag_get_canbus_is_fd(2, &is_fd));
}

static void test_can_health_ok_and_fault(void) {
  const double health[SYSTEMCORE_DIAG_CAN_BUS_COUNT] = {0.0, 0.0, 1.0, 0.0, 0.0};
  char out[128];
  TEST_ASSERT_TRUE(
      systemcore_diag_format_can_health(health, SYSTEMCORE_DIAG_CAN_BUS_COUNT, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("S0:OK S1:OK S2:FAULT S3:OK S4:OK", out);
}

static void test_faults_none(void) {
  uint8_t data[30] = {0};
  char out[64];
  TEST_ASSERT_TRUE(systemcore_diag_format_faults(data, sizeof(data), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("none", out);
}

static void test_faults_lists_active_ones(void) {
  uint8_t data[30] = {0};
  data[0] = 1;  // brownout
  data[3] = 1;  // usb
  char out[64];
  TEST_ASSERT_TRUE(systemcore_diag_format_faults(data, sizeof(data), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("Brownout, USB", out);
}

static void test_subsystem_ok_reads_each_flag(void) {
  // IOFaults bool bytes: brownout, io, rsl, usb, display, imu.
  uint8_t data[30] = {0};
  bool ok;
  for (int s = 0; s < SYSDIAG_SUBSYSTEM_COUNT; ++s) {
    TEST_ASSERT_TRUE(systemcore_diag_faults_subsystem_ok(data, sizeof(data),
                                                         (systemcore_diag_subsystem_t)s, &ok));
    TEST_ASSERT_TRUE(ok);
  }
  data[0] = 1;  // brownout: none of the six subsystems
  for (int s = 0; s < SYSDIAG_SUBSYSTEM_COUNT; ++s) {
    TEST_ASSERT_TRUE(systemcore_diag_faults_subsystem_ok(data, sizeof(data),
                                                         (systemcore_diag_subsystem_t)s, &ok));
    TEST_ASSERT_TRUE(ok);
  }
  data[0] = 0;
  data[3] = 1;  // usb
  TEST_ASSERT_TRUE(systemcore_diag_faults_subsystem_ok(data, 6, SYSDIAG_SUBSYSTEM_USB, &ok));
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_TRUE(systemcore_diag_faults_subsystem_ok(data, 6, SYSDIAG_SUBSYSTEM_RSL, &ok));
  TEST_ASSERT_TRUE(ok);
  data[3] = 0;
  data[2] = 1;  // rsl
  TEST_ASSERT_TRUE(systemcore_diag_faults_subsystem_ok(data, 6, SYSDIAG_SUBSYSTEM_RSL, &ok));
  TEST_ASSERT_FALSE(ok);
  data[2] = 0;
  data[1] = 1;  // io
  TEST_ASSERT_TRUE(systemcore_diag_faults_subsystem_ok(data, 6, SYSDIAG_SUBSYSTEM_IO, &ok));
  TEST_ASSERT_FALSE(ok);
  data[1] = 0;
}

static void test_subsystem_ok_i2c_covers_display_and_imu(void) {
  uint8_t data[30] = {0};
  bool ok;
  data[4] = 1;  // display only
  TEST_ASSERT_TRUE(
      systemcore_diag_faults_subsystem_ok(data, sizeof(data), SYSDIAG_SUBSYSTEM_I2C, &ok));
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_TRUE(
      systemcore_diag_faults_subsystem_ok(data, sizeof(data), SYSDIAG_SUBSYSTEM_DISPLAY, &ok));
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_TRUE(
      systemcore_diag_faults_subsystem_ok(data, sizeof(data), SYSDIAG_SUBSYSTEM_IMU, &ok));
  TEST_ASSERT_TRUE(ok);
  data[4] = 0;
  data[5] = 1;  // imu only
  TEST_ASSERT_TRUE(
      systemcore_diag_faults_subsystem_ok(data, sizeof(data), SYSDIAG_SUBSYSTEM_I2C, &ok));
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_TRUE(
      systemcore_diag_faults_subsystem_ok(data, sizeof(data), SYSDIAG_SUBSYSTEM_IMU, &ok));
  TEST_ASSERT_FALSE(ok);
  TEST_ASSERT_TRUE(
      systemcore_diag_faults_subsystem_ok(data, sizeof(data), SYSDIAG_SUBSYSTEM_DISPLAY, &ok));
  TEST_ASSERT_TRUE(ok);
}

static void test_subsystem_ok_rejects_short_or_bad_input(void) {
  uint8_t data[30] = {0};
  bool ok = true;
  TEST_ASSERT_FALSE(systemcore_diag_faults_subsystem_ok(data, 5, SYSDIAG_SUBSYSTEM_USB, &ok));
  TEST_ASSERT_FALSE(systemcore_diag_faults_subsystem_ok(NULL, 30, SYSDIAG_SUBSYSTEM_USB, &ok));
  TEST_ASSERT_FALSE(systemcore_diag_faults_subsystem_ok(data, 30, SYSDIAG_SUBSYSTEM_USB, NULL));
  TEST_ASSERT_FALSE(systemcore_diag_faults_subsystem_ok(data, 30, SYSDIAG_SUBSYSTEM_COUNT, &ok));
}

static void test_io_channels_decode_val_and_rate_from_the_raw_struct(void) {
  systemcore_diag_protocol_ingest_announce_name(60, "/io/0/dataget");
  systemcore_diag_protocol_ingest_announce_name(61, "/io/3/dataget");
  int32_t val = 99, rate = 99;
  TEST_ASSERT_FALSE(systemcore_diag_get_io_channel(0, &val, &rate));  // announced, no value yet
  // [60, 0, 5 (raw), bin8(12 bytes: val=1, rate=-2, period=20000)]
  const uint8_t frame[] = {0x94, 0x3C, 0x00, 0x05, 0xC4, 0x0C, 0x01, 0x00, 0x00,
                           0x00, 0xFE, 0xFF, 0xFF, 0xFF, 0x20, 0x4E, 0x00, 0x00};
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  TEST_ASSERT_TRUE(systemcore_diag_get_io_channel(0, &val, &rate));
  TEST_ASSERT_EQUAL_INT32(1, val);
  TEST_ASSERT_EQUAL_INT32(-2, rate);
  TEST_ASSERT_FALSE(systemcore_diag_get_io_channel(3, &val, &rate));  // another channel is separate
  TEST_ASSERT_FALSE(systemcore_diag_get_io_channel(6, &val, &rate));  // out of range
}

static void test_io_channel_state_is_active_on_a_value_or_a_rate(void) {
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_IDLE, systemcore_diag_io_channel_state(0, 0));
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_ACTIVE, systemcore_diag_io_channel_state(1, 0));
  TEST_ASSERT_EQUAL_UINT8(CHANNEL_ACTIVE, systemcore_diag_io_channel_state(0, -5));
}

static void test_format_bytes(void) {
  char out[32];
  systemcore_diag_format_bytes(5149790208LL, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("4.8 GB", out);
  systemcore_diag_format_bytes(5 * 1024 * 1024LL, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("5 MB", out);
  systemcore_diag_format_bytes(500, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("500 B", out);
}

// --- hub drift check ----------------------------------------------------------

static void announce_all_expected_topics(void) {
  for (size_t i = 0; i < SYSDIAG_TOPIC_COUNT; ++i) {
    systemcore_diag_protocol_ingest_announce_name((uint32_t)(100 + i),
                                                  kSystemcoreDiagTopicNames[i]);
  }
}

// BEHAVIOR: SYSDIAG-005
static void test_compat_reports_missing_topic(void) {
  systemcore_diag_protocol_reset();
  for (size_t i = 0; i < SYSDIAG_TOPIC_COUNT; ++i) {
    if (i == SYSDIAG_CPU)
      continue;  // the hub "renamed" /sys/cpu
    systemcore_diag_protocol_ingest_announce_name((uint32_t)(100 + i),
                                                  kSystemcoreDiagTopicNames[i]);
  }
  systemcore_diag_protocol_ingest_announce_name(999, "/sys/cpuutil");
  uint32_t missing, retyped, no_value;
  TEST_ASSERT_FALSE(systemcore_diag_compat_check(&missing, &retyped, &no_value));
  TEST_ASSERT_EQUAL_UINT32(1u << SYSDIAG_CPU, missing);
  TEST_ASSERT_EQUAL_UINT16(0, retyped);
  char text[96];
  systemcore_diag_format_compat(missing, 0, 0, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("missing=/sys/cpu", text);
}

// BEHAVIOR: SYSDIAG-005
static void test_compat_reports_retyped_topic_and_no_value(void) {
  systemcore_diag_protocol_reset();
  announce_all_expected_topics();
  // /sys/teamnum (expected int) now arrives as a double; /sys/battery sends nothing.
  uint8_t frame[1 + 1 + 1 + 1 + 9] = {0x94, 100 + SYSDIAG_TEAMNUM, 0x00, 0x01, 0xCB};
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  uint32_t missing, retyped, no_value;
  TEST_ASSERT_FALSE(systemcore_diag_compat_check(&missing, &retyped, &no_value));
  TEST_ASSERT_EQUAL_UINT16(0, missing);
  TEST_ASSERT_EQUAL_UINT32(1u << SYSDIAG_TEAMNUM, retyped);
  TEST_ASSERT_TRUE((no_value & (1u << SYSDIAG_BATTERY)) != 0);
  TEST_ASSERT_TRUE((no_value & (1u << SYSDIAG_TEAMNUM)) == 0);
  char text[256];
  systemcore_diag_format_compat(missing, retyped, no_value, text, sizeof(text));
  TEST_ASSERT_NOT_NULL(strstr(text, "retyped=/sys/teamnum"));
  TEST_ASSERT_NOT_NULL(strstr(text, "no-value=/sys/battery"));
  // A tiny buffer truncates safely.
  char tiny[10];
  systemcore_diag_format_compat(missing, retyped, no_value, tiny, sizeof(tiny));
  TEST_ASSERT_TRUE(strlen(tiny) < sizeof(tiny));
}

// BEHAVIOR: SYSDIAG-005
static void test_compat_ok_when_everything_matches(void) {
  systemcore_diag_protocol_reset();
  uint32_t missing = 1, retyped = 1, no_value = 1;
  TEST_ASSERT_FALSE(
      systemcore_diag_compat_check(&missing, &retyped, &no_value));  // nothing announced yet
  TEST_ASSERT_EQUAL_UINT32((1u << SYSDIAG_CORE_TOPIC_COUNT) - 1u, missing);  // core topics only
  announce_all_expected_topics();
  // Every expected topic's expected type tag arrives with a real value.
  const uint8_t team[] = {0x94, 100 + SYSDIAG_TEAMNUM, 0x00, 0x02, 0x01};
  const uint8_t volts[] = {0x94, 100 + SYSDIAG_BATTERY, 0x00, 0x01, 0xCB, 0, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t canfd[] = {0x94, 100 + SYSDIAG_CANFD_ACTIVE, 0x00, 0x00, 0xC2};
  const uint8_t cpu[] = {0x94, 100 + SYSDIAG_CPU, 0x00, 0x01, 0xCB, 0, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t temp[] = {0x94, 100 + SYSDIAG_TEMP, 0x00, 0x01, 0xCB, 0, 0, 0, 0, 0, 0, 0, 0};
  const uint8_t storage[] = {0x94, 100 + SYSDIAG_STORAGEAVAIL, 0x00, 0x02, 0x01};
  const uint8_t ram[] = {0x94, 100 + SYSDIAG_RAMAVAIL, 0x00, 0x02, 0x01};
  const uint8_t emmc[] = {0x94, 100 + SYSDIAG_EMMC_STATUS, 0x00, 0x04, 0xA4, 'g', 'o', 'o', 'd'};
  const uint8_t osver[] = {0x94, 100 + SYSDIAG_OSVER, 0x00, 0x04, 0xA1, 'x'};
  const uint8_t util[] = {0x94, 100 + SYSDIAG_CANBUSUTIL, 0x00, 17, 0x90};
  const uint8_t health[] = {0x94, 100 + SYSDIAG_CANBUSHEALTH, 0x00, 17, 0x90};
  const uint8_t info[] = {0x94, 100 + SYSDIAG_CANBUSINFO, 0x00, 0x05, 0xC4, 0x00};
  const uint8_t faults[] = {0x94, 100 + SYSDIAG_FAULTS_DATA, 0x00, 0x05, 0xC4, 0x00};
  const uint8_t code[] = {0x94, 100 + SYSDIAG_HAS_USER_CODE, 0x00, 0x00, 0xC3};
  const uint8_t *frames[] = {team, volts, canfd, cpu,    temp, storage, ram,
                             emmc, osver, util,  health, info, faults,  code};
  const size_t sizes[] = {sizeof(team),   sizeof(volts),   sizeof(canfd),  sizeof(cpu),
                          sizeof(temp),   sizeof(storage), sizeof(ram),    sizeof(emmc),
                          sizeof(osver),  sizeof(util),    sizeof(health), sizeof(info),
                          sizeof(faults), sizeof(code)};
  for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); ++i) {
    systemcore_diag_protocol_ingest_binary_frame(frames[i], sizes[i]);
  }
  for (size_t ch = 0; ch < SYSTEMCORE_DIAG_IO_CHANNEL_COUNT; ++ch) {
    const uint8_t io[] = {
        0x94, (uint8_t)(100 + SYSDIAG_IO0 + ch), 0x00, 0x05, 0xC4, 0x08, 0, 0, 0, 0, 0, 0, 0, 0};
    systemcore_diag_protocol_ingest_binary_frame(io, sizeof(io));
  }
  TEST_ASSERT_TRUE(systemcore_diag_compat_check(&missing, &retyped, &no_value));
  TEST_ASSERT_EQUAL_UINT16(0, missing | retyped | no_value);
  char text[16];
  systemcore_diag_format_compat(0, 0, 0, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("ok", text);
}

// BEHAVIOR: SYSDIAG-005
static void test_osver_validated_list(void) {
  TEST_ASSERT_TRUE(systemcore_diag_osver_is_validated("limelightosr-2027.0.0-alpha14"));
  TEST_ASSERT_FALSE(systemcore_diag_osver_is_validated("limelightosr-2027.0.0-alpha15"));
  TEST_ASSERT_FALSE(systemcore_diag_osver_is_validated(""));
  TEST_ASSERT_FALSE(systemcore_diag_osver_is_validated(NULL));
  TEST_ASSERT_TRUE(kSystemcoreDiagValidatedOsVersionCount >= 1);
}

// --- on-demand topics (the Systemcore readout widgets) ----------------------------------------------------

#include <math.h>

// Slot-numbered ids (slot + 1) keep every id a one-byte positive fixint, however many slots there are.
static void announce_topic(systemcore_diag_topic_t topic) {
  systemcore_diag_protocol_ingest_announce_name((uint32_t)topic + 1,
                                                kSystemcoreDiagTopicNames[topic]);
}

// [id, 0, type, ...payload] as one record; returns its length.
static size_t record(uint8_t *out, systemcore_diag_topic_t topic, uint8_t type,
                     const uint8_t *payload, size_t payload_len) {
  out[0] = 0x94;
  out[1] = (uint8_t)(topic + 1);
  out[2] = 0x00;
  out[3] = type;
  memcpy(out + 4, payload, payload_len);
  return 4 + payload_len;
}

static void put_le_double(uint8_t *dst, double v) {
  uint64_t bits;
  memcpy(&bits, &v, sizeof(bits));
  for (int k = 0; k < 8; ++k)
    dst[k] = (uint8_t)(bits >> (8 * k));
}

static size_t be_double(uint8_t *dst, double v) {
  uint64_t bits;
  memcpy(&bits, &v, sizeof(bits));
  dst[0] = 0xCB;
  for (int k = 0; k < 8; ++k)
    dst[1 + k] = (uint8_t)(bits >> (8 * (7 - k)));
  return 9;
}

static void send_record(systemcore_diag_topic_t topic, uint8_t type, const uint8_t *payload,
                        size_t payload_len) {
  uint8_t frame[320];
  const size_t n = record(frame, topic, type, payload, payload_len);
  systemcore_diag_protocol_ingest_binary_frame(frame, n);
}

static void test_every_on_demand_topic_has_a_group_a_unique_name_and_a_type(void) {
  for (size_t i = 0; i < SYSDIAG_CORE_TOPIC_COUNT; ++i) {
    TEST_ASSERT_EQUAL_INT(SYSDIAG_GROUP_CORE,
                          systemcore_diag_topic_group((systemcore_diag_topic_t)i));
  }
  for (size_t i = SYSDIAG_CORE_TOPIC_COUNT; i < SYSDIAG_TOPIC_COUNT; ++i) {
    TEST_ASSERT_NOT_EQUAL_INT(SYSDIAG_GROUP_CORE,
                              systemcore_diag_topic_group((systemcore_diag_topic_t)i));
  }
  for (size_t i = 0; i < SYSDIAG_TOPIC_COUNT; ++i) {
    TEST_ASSERT_NOT_NULL(
        kSystemcoreDiagTopicNames[i]);  // a designated-initializer gap would be NULL
    for (size_t j = i + 1; j < SYSDIAG_TOPIC_COUNT; ++j) {
      TEST_ASSERT_NOT_EQUAL_INT(0,
                                strcmp(kSystemcoreDiagTopicNames[i], kSystemcoreDiagTopicNames[j]));
    }
  }
  // The topics a group names, spot-checked, and the motor-controller bank slot arithmetic.
  TEST_ASSERT_EQUAL_INT(SYSDIAG_GROUP_IMU, systemcore_diag_topic_group(SYSDIAG_IMU_DATA));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_GROUP_NET, systemcore_diag_topic_group(SYSDIAG_NET_ETH0));
  TEST_ASSERT_EQUAL_STRING("/mc/banks/3/temp",
                           kSystemcoreDiagTopicNames[SYSDIAG_MC_BANK_SLOT(3, SYSDIAG_MC_TEMP)]);
  TEST_ASSERT_EQUAL_STRING(
      "/mc/banks/4/overcurrent_slow_fault",
      kSystemcoreDiagTopicNames[SYSDIAG_MC_BANK_SLOT(4, SYSDIAG_MC_SLOW_FAULT)]);
  TEST_ASSERT_EQUAL_INT(SYSDIAG_MC_BANKS_LAST, SYSDIAG_MC_BANK_SLOT(4, SYSDIAG_MC_SLOW_FAULT));
}

static void test_on_demand_scalars_decode(void) {
  announce_topic(SYSDIAG_BROWNOUT);
  announce_topic(SYSDIAG_CURRENT3V3);
  announce_topic(SYSDIAG_IOFREQ);
  announce_topic(SYSDIAG_WATCHDOG);
  const uint8_t zero[] = {0x00};
  send_record(SYSDIAG_BROWNOUT, 2, zero, sizeof(zero));
  uint8_t d[9];
  be_double(d, 0.25);
  send_record(SYSDIAG_CURRENT3V3, 1, d, sizeof(d));
  const uint8_t hz[] = {0xCD, 0x03, 0xE6};  // 998
  send_record(SYSDIAG_IOFREQ, 2, hz, sizeof(hz));
  const uint8_t yes[] = {0xC3};
  send_record(SYSDIAG_WATCHDOG, 0, yes, sizeof(yes));

  int64_t i;
  double v;
  bool b;
  TEST_ASSERT_TRUE(systemcore_diag_get_int(SYSDIAG_BROWNOUT, &i));
  TEST_ASSERT_EQUAL_INT64(0, i);
  TEST_ASSERT_TRUE(systemcore_diag_get_double(SYSDIAG_CURRENT3V3, &v));
  TEST_ASSERT_EQUAL_DOUBLE(0.25, v);
  TEST_ASSERT_TRUE(systemcore_diag_get_int(SYSDIAG_IOFREQ, &i));
  TEST_ASSERT_EQUAL_INT64(998, i);
  TEST_ASSERT_TRUE(systemcore_diag_get_bool(SYSDIAG_WATCHDOG, &b));
  TEST_ASSERT_TRUE(b);
}

static void test_a_retyped_on_demand_topic_is_dropped_not_misread(void) {
  announce_topic(SYSDIAG_IOFREQ);
  uint8_t d[9];
  be_double(d, 998.0);
  send_record(SYSDIAG_IOFREQ, 1, d,
              sizeof(d));  // the hub now sends a double where an int was expected
  int64_t i;
  double v;
  TEST_ASSERT_FALSE(systemcore_diag_get_int(SYSDIAG_IOFREQ, &i));
  TEST_ASSERT_FALSE(systemcore_diag_get_double(SYSDIAG_IOFREQ, &v));
}

static void test_a_retyped_on_demand_record_does_not_desync_the_next_one(void) {
  announce_topic(SYSDIAG_IOFREQ);
  announce_topic(SYSDIAG_IORXFREQ);
  uint8_t frame[64];
  uint8_t d[9];
  be_double(d, 998.0);
  size_t n = record(frame, SYSDIAG_IOFREQ, 1, d, sizeof(d));  // retyped: dropped
  const uint8_t rx[] = {0xCD, 0x01, 0xF1};                    // 497
  n += record(frame + n, SYSDIAG_IORXFREQ, 2, rx, sizeof(rx));
  systemcore_diag_protocol_ingest_binary_frame(frame, n);
  int64_t i;
  TEST_ASSERT_FALSE(systemcore_diag_get_int(SYSDIAG_IOFREQ, &i));
  TEST_ASSERT_TRUE(systemcore_diag_get_int(SYSDIAG_IORXFREQ, &i));
  TEST_ASSERT_EQUAL_INT64(497, i);
}

static void test_imu_data_decodes_attitude_and_motion(void) {
  announce_topic(SYSDIAG_IMU_DATA);
  uint8_t payload[2 + 224];
  payload[0] = 0xC4;
  payload[1] = 224;
  uint8_t *bin = payload + 2;
  memset(bin, 0, 224);
  for (int k = 0; k < 28; ++k)
    put_le_double(bin + 8 * k, 100.0 + k);  // every field distinct
  put_le_double(bin + 8 * 0, 0.01);         // accel x
  put_le_double(bin + 8 * 2, 0.997);        // accel z
  put_le_double(bin + 8 * 4, 0.14);         // gyro y
  put_le_double(bin + 8 * 10, -0.675);      // pitchFlat
  put_le_double(bin + 8 * 13, 0.549);       // rollFlat
  put_le_double(bin + 8 * 19, -1.105);      // yawFlatWrappedTrimmed
  systemcore_diag_imu_t imu;
  TEST_ASSERT_FALSE(systemcore_diag_get_imu(&imu));
  send_record(SYSDIAG_IMU_DATA, 5, payload, sizeof(payload));
  TEST_ASSERT_TRUE(systemcore_diag_get_imu(&imu));
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.01f, imu.accel[0]);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 101.0f, imu.accel[1]);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.997f, imu.accel[2]);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.14f, imu.gyro[1]);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, -0.675f, imu.pitch);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 0.549f, imu.roll);
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, -1.105f, imu.yaw);
}

static void test_a_short_imu_value_is_ignored(void) {
  announce_topic(SYSDIAG_IMU_DATA);
  uint8_t payload[2 + 80] = {0xC4, 80};
  send_record(SYSDIAG_IMU_DATA, 5, payload, sizeof(payload));
  systemcore_diag_imu_t imu;
  TEST_ASSERT_FALSE(systemcore_diag_get_imu(&imu));
}

static void test_network_interface_keeps_totals_and_rates(void) {
  announce_topic(SYSDIAG_NET_ETH0);
  announce_topic(SYSDIAG_NET_WLAN0);
  uint8_t payload[1 + 10 * 9];
  payload[0] = 0x9A;  // fixarray(10)
  const double values[10] = {3142622.0, 592318.0, 10832.0, 6152.0, 0, 0, 0, 0, 77.5, 14.0};
  for (int k = 0; k < 10; ++k)
    be_double(payload + 1 + 9 * k, values[k]);
  send_record(SYSDIAG_NET_ETH0, 17, payload, sizeof(payload));
  systemcore_diag_net_t net;
  TEST_ASSERT_TRUE(systemcore_diag_get_net(SYSDIAG_IFACE_ETH0, &net));
  TEST_ASSERT_EQUAL_DOUBLE(3142622.0, net.rx_bytes);
  TEST_ASSERT_EQUAL_DOUBLE(592318.0, net.tx_bytes);
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 77.5f, net.rx_kbps);
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 14.0f, net.tx_kbps);
  TEST_ASSERT_FALSE(
      systemcore_diag_get_net(SYSDIAG_IFACE_WLAN0, &net));  // the other one is separate
  TEST_ASSERT_FALSE(systemcore_diag_get_net(SYSDIAG_IFACE_COUNT, &net));
}

static void test_a_too_short_network_array_is_ignored(void) {
  announce_topic(SYSDIAG_NET_WLAN0);
  uint8_t payload[1 + 4 * 9];
  payload[0] = 0x94;
  for (int k = 0; k < 4; ++k)
    be_double(payload + 1 + 9 * k, 1.0);
  send_record(SYSDIAG_NET_WLAN0, 17, payload, sizeof(payload));
  systemcore_diag_net_t net;
  TEST_ASSERT_FALSE(systemcore_diag_get_net(SYSDIAG_IFACE_WLAN0, &net));
}

static void test_can_frame_rates_decode(void) {
  announce_topic(SYSDIAG_CANBUSFPS);
  uint8_t payload[1 + 5 * 9];
  payload[0] = 0x95;
  const double fps[5] = {0, 0, 356.5, 0, 12};
  for (int k = 0; k < 5; ++k)
    be_double(payload + 1 + 9 * k, fps[k]);
  send_record(SYSDIAG_CANBUSFPS, 17, payload, sizeof(payload));
  float out[8];
  size_t count;
  TEST_ASSERT_TRUE(systemcore_diag_get_can_fps(out, 8, &count));
  TEST_ASSERT_EQUAL_size_t(5, count);
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 356.5f, out[2]);
  TEST_ASSERT_FLOAT_WITHIN(1e-3f, 12.0f, out[4]);
  TEST_ASSERT_TRUE(systemcore_diag_get_can_fps(out, 2, &count));  // a small buffer is respected
  TEST_ASSERT_EQUAL_size_t(2, count);
}

// A /diagnostics/can<n> update: [rx bytes, tx bytes, rx packets, tx packets, 4 error counters, rx kbps, tx kbps].
static void send_canivore(int iface, double rx_bytes, double tx_bytes, double rx_packets,
                          double tx_packets, double errors, double rx_kbps, double tx_kbps) {
  uint8_t payload[1 + 10 * 9];
  payload[0] = 0x9A;  // fixarray(10)
  const double values[10] = {rx_bytes, tx_bytes, rx_packets, tx_packets, errors,
                             0,        0,        0,          rx_kbps,    tx_kbps};
  for (int k = 0; k < 10; ++k)
    be_double(payload + 1 + 9 * k, values[k]);
  send_record(SYSDIAG_CANIVORE_SLOT(iface), 17, payload, sizeof(payload));
}

// The two updates are real: /diagnostics/can5 on a Systemcore, 0.5 s apart, while the CANivore's own display
// said 2 % utilization.
// BEHAVIOR: SYSDIAG-009
static void test_canivore_update_pair_gives_frame_rate_and_utilization_estimate(void) {
  announce_topic(SYSDIAG_CANIVORE_SLOT(5));
  systemcore_diag_canivore_t c;
  TEST_ASSERT_FALSE(systemcore_diag_get_canivore(5, &c));
  send_canivore(5, 2412254, 315888, 58952, 39838, 0, 57.024, 7.616);
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  TEST_ASSERT_FALSE_MESSAGE(c.util_known, "a rate needs a previous counter");
  send_canivore(5, 2415802, 316364, 59040, 39898, 0, 56.768, 7.616);
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  TEST_ASSERT_TRUE(c.util_known);
  TEST_ASSERT_UINT16_WITHIN(2, 296, c.fps);  // 148 frames in the 0.5 s the byte rate implies
  TEST_ASSERT_UINT16_WITHIN(40, 210, c.util_hundredths_percent);  // ~2.1 %
  TEST_ASSERT_EQUAL_UINT32(0, c.error_seq);
  TEST_ASSERT_FALSE(systemcore_diag_get_canivore(4, &c));  // another interface is separate
}

// BEHAVIOR: SYSDIAG-009
static void test_canivore_idle_update_reads_zero_not_unknown(void) {
  announce_topic(SYSDIAG_CANIVORE_SLOT(5));
  send_canivore(5, 1000, 500, 10, 5, 0, 1.0, 1.0);
  send_canivore(5, 1000, 500, 10, 5, 0, 0.0, 0.0);
  systemcore_diag_canivore_t c;
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  TEST_ASSERT_TRUE(c.util_known);
  TEST_ASSERT_EQUAL_UINT16(0, c.util_hundredths_percent);
  TEST_ASSERT_EQUAL_UINT16(0, c.fps);
}

// BEHAVIOR: SYSDIAG-009
static void test_canivore_error_or_drop_counters_rising_bumps_the_sequence(void) {
  announce_topic(SYSDIAG_CANIVORE_SLOT(5));
  send_canivore(5, 1000, 500, 10, 5, 0, 1.0, 1.0);
  send_canivore(5, 2000, 600, 20, 8, 0, 8.0, 1.0);
  systemcore_diag_canivore_t c;
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  TEST_ASSERT_EQUAL_UINT32(0, c.error_seq);
  send_canivore(5, 3000, 700, 30, 9, 3, 8.0, 1.0);
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  TEST_ASSERT_EQUAL_UINT32(1, c.error_seq);
  send_canivore(5, 4000, 800, 40, 10, 3, 8.0, 1.0);  // unchanged errors: no new event
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  TEST_ASSERT_EQUAL_UINT32(1, c.error_seq);
}

// BEHAVIOR: SYSDIAG-009
static void test_canivore_counters_wrapping_at_32_bits_still_give_deltas(void) {
  announce_topic(SYSDIAG_CANIVORE_SLOT(5));
  send_canivore(5, 4294967000.0, 0, 100, 0, 0, 10.0, 0.0);
  send_canivore(5, 4294967296.0 + 4000.0, 0, 200, 0, 0, 10.0, 0.0);  // +4296 bytes across the wrap
  systemcore_diag_canivore_t c;
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  TEST_ASSERT_TRUE(c.util_known);
  TEST_ASSERT_TRUE(c.fps > 0);
}

// BEHAVIOR: SYSDIAG-009
static void test_canivore_pick_matches_an_interface_name_else_the_lowest_one_heard(void) {
  TEST_ASSERT_EQUAL_INT(-1, systemcore_diag_canivore_pick("canfd"));  // nothing heard yet
  announce_topic(SYSDIAG_CANIVORE_SLOT(6));
  announce_topic(SYSDIAG_CANIVORE_SLOT(5));
  send_canivore(6, 1, 1, 1, 1, 0, 0, 0);
  TEST_ASSERT_EQUAL_INT(6, systemcore_diag_canivore_pick("canfd"));
  send_canivore(5, 1, 1, 1, 1, 0, 0, 0);
  TEST_ASSERT_EQUAL_INT(5,
                        systemcore_diag_canivore_pick("canfd"));  // a CANbus name cannot be matched
  TEST_ASSERT_EQUAL_INT(6, systemcore_diag_canivore_pick("can6"));
  TEST_ASSERT_EQUAL_INT(5, systemcore_diag_canivore_pick("can7"));  // not heard: falls back
  TEST_ASSERT_EQUAL_INT(5, systemcore_diag_canivore_pick(NULL));
}

// BEHAVIOR: SYSDIAG-009
static void test_canivore_iface_name_parsing(void) {
  TEST_ASSERT_EQUAL_INT(5, systemcore_diag_canivore_iface_from_name("can5"));
  TEST_ASSERT_EQUAL_INT(12, systemcore_diag_canivore_iface_from_name("can12"));
  TEST_ASSERT_EQUAL_INT(-1, systemcore_diag_canivore_iface_from_name("can_s2"));
  TEST_ASSERT_EQUAL_INT(-1, systemcore_diag_canivore_iface_from_name("can"));
  TEST_ASSERT_EQUAL_INT(-1, systemcore_diag_canivore_iface_from_name("canfd"));
  TEST_ASSERT_EQUAL_INT(-1, systemcore_diag_canivore_iface_from_name("can5x"));
  TEST_ASSERT_EQUAL_INT(-1, systemcore_diag_canivore_iface_from_name(NULL));
}

// BEHAVIOR: SYSDIAG-009
static void test_letting_the_canivore_group_go_forgets_it(void) {
  announce_topic(SYSDIAG_CANIVORE_SLOT(5));
  send_canivore(5, 1000, 500, 10, 5, 0, 1.0, 1.0);
  systemcore_diag_canivore_t c;
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  systemcore_diag_invalidate_group(SYSDIAG_GROUP_CANIVORE);
  TEST_ASSERT_FALSE(systemcore_diag_get_canivore(5, &c));
  send_canivore(5, 9000, 900, 90, 9, 0, 1.0,
                1.0);  // the first update after resubscribing has no baseline
  TEST_ASSERT_TRUE(systemcore_diag_get_canivore(5, &c));
  TEST_ASSERT_FALSE(c.util_known);
}

static void test_robot_strings_and_the_console_line_decode(void) {
  announce_topic(SYSDIAG_LANGUAGE);
  announce_topic(SYSDIAG_WPILIB_VERSION);
  announce_topic(SYSDIAG_CONSOLE_LINE);
  const uint8_t language[] = {0xA4, 'J', 'a', 'v', 'a'};
  send_record(SYSDIAG_LANGUAGE, 4, language, sizeof(language));
  const uint8_t version[] = {0xB0, '2', '0', '2', '7', '.', '0', '.', '0',
                             '-',  'a', 'l', 'p', 'h', 'a', '-', '7'};
  send_record(SYSDIAG_WPILIB_VERSION, 4, version, sizeof(version));
  // A line longer than the console buffer is truncated, never overrun.
  uint8_t line[2 + 200] = {0xD9, 200};
  memset(line + 2, 'x', 200);
  send_record(SYSDIAG_CONSOLE_LINE, 4, line, sizeof(line));

  char out[128];
  TEST_ASSERT_TRUE(systemcore_diag_get_string(SYSDIAG_LANGUAGE, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("Java", out);
  TEST_ASSERT_TRUE(systemcore_diag_get_string(SYSDIAG_WPILIB_VERSION, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("2027.0.0-alpha-7", out);
  TEST_ASSERT_TRUE(systemcore_diag_get_string(SYSDIAG_CONSOLE_LINE, out, sizeof(out)));
  TEST_ASSERT_EQUAL_size_t(79, strlen(out));
  TEST_ASSERT_FALSE(systemcore_diag_get_string(SYSDIAG_FRAMEWORK, out, sizeof(out)));
}

// The ErrorInfo a real Systemcore hub sent: no IsError, no ErrorCode, a Details
// string, empty Location and CallStack.
static const uint8_t kCapturedErrorInfo[] = {
    0x1a, 0x54, 0x5b, 0x70, 0x68, 0x6f, 0x65, 0x6e, 0x69, 0x78, 0x2d, 0x64, 0x69, 0x61, 0x67,
    0x6e, 0x6f, 0x73, 0x74, 0x69, 0x63, 0x73, 0x5d, 0x20, 0x53, 0x65, 0x72, 0x76, 0x65, 0x72,
    0x20, 0x32, 0x30, 0x32, 0x36, 0x2e, 0x37, 0x30, 0x2e, 0x30, 0x20, 0x28, 0x53, 0x65, 0x70,
    0x20, 0x31, 0x38, 0x20, 0x32, 0x30, 0x32, 0x36, 0x2c, 0x20, 0x30, 0x30, 0x3a, 0x31, 0x35,
    0x3a, 0x35, 0x38, 0x29, 0x20, 0x72, 0x75, 0x6e, 0x6e, 0x69, 0x6e, 0x67, 0x20, 0x6f, 0x6e,
    0x20, 0x70, 0x6f, 0x72, 0x74, 0x3a, 0x20, 0x31, 0x32, 0x35, 0x30, 0x22, 0x00, 0x2a, 0x00};

static void test_console_proto_decodes_the_captured_message(void) {
  systemcore_diag_console_info_t info;
  TEST_ASSERT_TRUE(systemcore_diag_decode_console_proto(kCapturedErrorInfo,
                                                        sizeof(kCapturedErrorInfo), true, &info));
  TEST_ASSERT_FALSE(info.is_error);
  TEST_ASSERT_EQUAL_INT32(0, info.code);
  // The 84-character Details is cut to the buffer (79 characters), never overrun.
  TEST_ASSERT_EQUAL_size_t(SYSTEMCORE_DIAG_CONSOLE_TEXT_MAX - 1, strlen(info.text));
  TEST_ASSERT_EQUAL_INT(
      0, strncmp(
             "[phoenix-diagnostics] Server 2026.70.0 (Sep 18 2026, 00:15:58) running on port: 1250",
             info.text, SYSTEMCORE_DIAG_CONSOLE_TEXT_MAX - 1));
}

static void test_console_proto_reads_the_flag_and_a_zigzag_code(void) {
  // IsError = true, ErrorCode = sint32 -1 (zigzag 1), Details = "boom", an unknown fixed32 field, CallStack.
  const uint8_t msg[] = {0x08, 0x01, 0x10, 0x01, 0x1a, 0x04, 'b',  'o',  'o',
                         'm',  0x3d, 1,    2,    3,    4,    0x2a, 0x01, 'x'};
  systemcore_diag_console_info_t info;
  TEST_ASSERT_TRUE(systemcore_diag_decode_console_proto(msg, sizeof(msg), true, &info));
  TEST_ASSERT_TRUE(info.is_error);
  TEST_ASSERT_EQUAL_INT32(-1, info.code);
  TEST_ASSERT_EQUAL_STRING("boom", info.text);
  // The crash message has no flag or code: those field numbers are ignored there.
  TEST_ASSERT_TRUE(systemcore_diag_decode_console_proto(msg, sizeof(msg), false, &info));
  TEST_ASSERT_FALSE(info.is_error);
  TEST_ASSERT_EQUAL_INT32(0, info.code);
}

static void test_console_proto_rejects_a_truncated_message(void) {
  const uint8_t cut_length[] = {0x1a, 0x50, 'a', 'b'};  // claims 80 bytes, has 2
  systemcore_diag_console_info_t info;
  TEST_ASSERT_FALSE(
      systemcore_diag_decode_console_proto(cut_length, sizeof(cut_length), true, &info));
  const uint8_t cut_varint[] = {0x08, 0x80};  // a varint that never ends
  TEST_ASSERT_FALSE(
      systemcore_diag_decode_console_proto(cut_varint, sizeof(cut_varint), true, &info));
  const uint8_t bad_wire[] = {0x0b};  // wire type 3 (a group): unsupported
  TEST_ASSERT_FALSE(systemcore_diag_decode_console_proto(bad_wire, sizeof(bad_wire), true, &info));
  // A long Details is truncated to the buffer, not overrun.
  uint8_t big[3 + 200] = {0x1a, 0xC8, 0x01};
  memset(big + 3, 'y', 200);
  TEST_ASSERT_TRUE(systemcore_diag_decode_console_proto(big, sizeof(big), true, &info));
  TEST_ASSERT_EQUAL_size_t(SYSTEMCORE_DIAG_CONSOLE_TEXT_MAX - 1, strlen(info.text));
}

static void test_console_info_arrives_over_the_wire(void) {
  announce_topic(SYSDIAG_ERROR_INFO);
  announce_topic(SYSDIAG_CRASH_INFO);
  uint8_t payload[2 + sizeof(kCapturedErrorInfo)];
  payload[0] = 0xC4;
  payload[1] = (uint8_t)sizeof(kCapturedErrorInfo);
  memcpy(payload + 2, kCapturedErrorInfo, sizeof(kCapturedErrorInfo));
  send_record(SYSDIAG_ERROR_INFO, 5, payload, sizeof(payload));
  systemcore_diag_console_info_t info;
  TEST_ASSERT_TRUE(systemcore_diag_get_console_info(SYSDIAG_ERROR_INFO, &info));
  TEST_ASSERT_NOT_NULL(strstr(info.text, "phoenix-diagnostics"));
  TEST_ASSERT_FALSE(systemcore_diag_get_console_info(SYSDIAG_CRASH_INFO, &info));  // nothing yet
  TEST_ASSERT_FALSE(systemcore_diag_get_console_info(SYSDIAG_CPU, &info));  // not a console topic
}

static void test_motor_controller_bank_values_use_the_plain_getters(void) {
  announce_topic(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_CURRENT_MA));
  announce_topic(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_TEMP));
  announce_topic(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_FAST_FAULT));
  const uint8_t ma[] = {0xCD, 0x04, 0xD2};  // 1234
  send_record(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_CURRENT_MA), 2, ma, sizeof(ma));
  uint8_t t[9];
  be_double(t, 41.5);
  send_record(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_TEMP), 1, t, sizeof(t));
  const uint8_t fault[] = {0xC3};
  send_record(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_FAST_FAULT), 0, fault, sizeof(fault));
  int64_t i;
  double d;
  bool b;
  TEST_ASSERT_TRUE(systemcore_diag_get_int(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_CURRENT_MA), &i));
  TEST_ASSERT_EQUAL_INT64(1234, i);
  TEST_ASSERT_TRUE(systemcore_diag_get_double(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_TEMP), &d));
  TEST_ASSERT_EQUAL_DOUBLE(41.5, d);
  TEST_ASSERT_TRUE(systemcore_diag_get_bool(SYSDIAG_MC_BANK_SLOT(2, SYSDIAG_MC_FAST_FAULT), &b));
  TEST_ASSERT_TRUE(b);
  TEST_ASSERT_FALSE(systemcore_diag_get_int(SYSDIAG_MC_BANK_SLOT(1, SYSDIAG_MC_CURRENT_MA), &i));
}

// BEHAVIOR: SYSDIAG-008
static void test_invalidating_a_group_forgets_its_values_and_only_its_values(void) {
  announce_topic(SYSDIAG_BROWNOUT);
  announce_topic(SYSDIAG_IOFREQ);
  announce_topic(SYSDIAG_LANGUAGE);
  announce_topic(SYSDIAG_NET_ETH0);
  const uint8_t zero[] = {0x00};
  send_record(SYSDIAG_BROWNOUT, 2, zero, sizeof(zero));
  send_record(SYSDIAG_IOFREQ, 2, zero, sizeof(zero));
  const uint8_t language[] = {0xA4, 'J', 'a', 'v', 'a'};
  send_record(SYSDIAG_LANGUAGE, 4, language, sizeof(language));
  uint8_t payload[1 + 10 * 9];
  payload[0] = 0x9A;
  for (int k = 0; k < 10; ++k)
    be_double(payload + 1 + 9 * k, 1.0);
  send_record(SYSDIAG_NET_ETH0, 17, payload, sizeof(payload));

  systemcore_diag_invalidate_group(SYSDIAG_GROUP_POWER);
  int64_t i;
  TEST_ASSERT_FALSE(systemcore_diag_get_int(SYSDIAG_BROWNOUT, &i));
  TEST_ASSERT_TRUE(systemcore_diag_get_int(SYSDIAG_IOFREQ, &i));  // another group's value stays
  systemcore_diag_invalidate_group(SYSDIAG_GROUP_ROBOT);
  char text[32];
  TEST_ASSERT_FALSE(systemcore_diag_get_string(SYSDIAG_LANGUAGE, text, sizeof(text)));
  systemcore_diag_invalidate_group(SYSDIAG_GROUP_NET);
  systemcore_diag_net_t net;
  TEST_ASSERT_FALSE(systemcore_diag_get_net(SYSDIAG_IFACE_ETH0, &net));
  TEST_ASSERT_TRUE(
      systemcore_diag_is_announced(SYSDIAG_BROWNOUT));  // the id is kept, so a resubscribe works
  // The core group is never invalidated by this.
  announce_topic(SYSDIAG_TEAMNUM);
  const uint8_t team[] = {0xCD, 0x04, 0xD2};
  send_record(SYSDIAG_TEAMNUM, 2, team, sizeof(team));
  systemcore_diag_invalidate_group(SYSDIAG_GROUP_CORE);
  TEST_ASSERT_TRUE(systemcore_diag_get_int(SYSDIAG_TEAMNUM, &i));
}

static void test_the_brownout_flag_is_read_from_the_faults_struct(void) {
  uint8_t data[30] = {0};
  bool active = true;
  TEST_ASSERT_TRUE(systemcore_diag_faults_brownout(data, sizeof(data), &active));
  TEST_ASSERT_FALSE(active);
  data[0] = 1;
  TEST_ASSERT_TRUE(systemcore_diag_faults_brownout(data, sizeof(data), &active));
  TEST_ASSERT_TRUE(active);
  TEST_ASSERT_TRUE(
      systemcore_diag_faults_brownout(data, 6, &active));  // the flags alone are enough
  TEST_ASSERT_FALSE(systemcore_diag_faults_brownout(data, 5, &active));  // too short
  TEST_ASSERT_FALSE(systemcore_diag_faults_brownout(NULL, 30, &active));
  TEST_ASSERT_FALSE(systemcore_diag_faults_brownout(data, 30, NULL));
  // A brownout is not any subsystem's fault.
  bool ok = false;
  TEST_ASSERT_TRUE(
      systemcore_diag_faults_subsystem_ok(data, sizeof(data), SYSDIAG_SUBSYSTEM_IO, &ok));
  TEST_ASSERT_TRUE(ok);
}

// --- LLPhoneHome reply parsing ----------------------------------------------

static void test_phonehome_parses_eth0_and_wlan0(void) {
  const char *reply =
      "v2:h:robot:interfaces:eth0=10.12.34.2/255.255.255.0/10.12.34.255;"
      "wlan0=172.30.0.1/255.255.255.0/172.30.0.255;usb2=192.168.7.2/255.255.255.0/192.168.7.255;";
  char out[32];
  TEST_ASSERT_TRUE(
      systemcore_diag_parse_phonehome_address(reply, strlen(reply), "eth0", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("10.12.34.2", out);
  TEST_ASSERT_TRUE(
      systemcore_diag_parse_phonehome_address(reply, strlen(reply), "wlan0", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("172.30.0.1", out);
}

static void test_phonehome_missing_interface_fails(void) {
  const char *reply = "v2:h:robot:interfaces:eth0=10.12.34.2/255.255.255.0/10.12.34.255;";
  char out[32];
  TEST_ASSERT_FALSE(
      systemcore_diag_parse_phonehome_address(reply, strlen(reply), "wlan0", out, sizeof(out)));
}

static void test_phonehome_does_not_match_substring_of_another_name(void) {
  // "wlan0" must not match inside a hypothetical "notwlan0=..." record.
  const char *reply = "v2:h:robot:interfaces:notwlan0=9.9.9.9/255.255.255.0/9.9.9.255;";
  char out[32];
  TEST_ASSERT_FALSE(
      systemcore_diag_parse_phonehome_address(reply, strlen(reply), "wlan0", out, sizeof(out)));
}

// --- the Systemcore's alerts, read from the hub's /Netcomm/Alerts/ topics ---------------------------
// Shapes and names as the live hub sent them (alpha14), after one prefix subscription.

#define PIGEON_ID "Pigeon 2 0 (\\\"can_s2\\\") FirmVersCheck"  // as a JSON string: quotes escaped

static void announce_alert_topics(void) {
  systemcore_diag_protocol_ingest_text_frame(
      "[{\"method\":\"announce\",\"params\":{\"id\":623,\"name\":\"\\/Netcomm\\/Alerts\\/Phoenix "
      "6\\/0\\/" PIGEON_ID
      "\\/text\",\"properties\":{},\"type\":\"string\"}},"
      "{\"method\":\"announce\",\"params\":{\"id\":626,\"name\":\"\\/Netcomm\\/Alerts\\/Phoenix "
      "6\\/0\\/" PIGEON_ID
      "\\/active\",\"properties\":{},\"type\":\"int\"}},"
      "{\"method\":\"announce\",\"params\":{\"id\":42,\"name\":\"\\/sys\\/cpu\","
      "\"properties\":{},\"type\":\"double\"}}]",
      1000);
}

// BEHAVIOR: ALERT-005
static void test_alert_topics_announced_by_the_hub_fill_the_alerts_table(void) {
  announce_alert_topics();
  TEST_ASSERT_TRUE(alerts_hub_has_id(623));
  TEST_ASSERT_TRUE(alerts_hub_has_id(626));
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());

  // [623, 0, string, "hi"], [626, 0, int, 189287808], [42, 0, double, 7.5]: the alert records sit in
  // front of a core topic's, which must still decode (the record sizes are consumed correctly).
  const uint8_t frame[] = {
      0x94, 0xCD, 0x02, 0x6F, 0x00, 0x04, 0xA2, 'h',  'i',               // text "hi"
      0x94, 0xCD, 0x02, 0x72, 0x00, 0x02, 0xCE, 0x0B, 0x48, 0x4D, 0x80,  // active 189287808
      0x94, 0x2A, 0x00, 0x01, 0xCB, 0x40, 0x1E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,  // 7.5
  };
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));

  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("Phoenix 6", entry.group);
  TEST_ASSERT_EQUAL_STRING("Pigeon 2 0 (\"can_s2\") FirmVersCheck", entry.id);
  TEST_ASSERT_EQUAL_INT(0, entry.level);
  TEST_ASSERT_EQUAL_STRING("hi", entry.text);
  TEST_ASSERT_TRUE(entry.active);
  TEST_ASSERT_EQUAL_UINT64(189287808u, entry.active_since);
}

// BEHAVIOR: ALERT-005
static void test_the_longest_alert_topic_name_is_announced_whole(void) {
  // 80 characters: past 64, a limit that would silently lose the topic.
  systemcore_diag_protocol_ingest_text_frame(
      "[{\"method\":\"announce\",\"params\":{\"id\":9,\"name\":\"\\/Netcomm\\/Alerts\\/Phoenix "
      "6\\/1\\/"
      "Pigeon 2 0 (\\\"can_s2\\\") Apply Configs Warning\\/active\",\"properties\":{},"
      "\"type\":\"int\"}}]",
      1000);
  TEST_ASSERT_TRUE(alerts_hub_has_id(9));
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_EQUAL_STRING("Pigeon 2 0 (\"can_s2\") Apply Configs Warning", entry.id);
  TEST_ASSERT_EQUAL_INT(1, entry.level);
}

// BEHAVIOR: ALERT-005
static void test_an_unannounce_removes_the_alert(void) {
  announce_alert_topics();
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_count());
  systemcore_diag_protocol_ingest_text_frame(
      "[{\"method\":\"unannounce\",\"params\":{\"name\":\"\\/Netcomm\\/Alerts\\/Phoenix "
      "6\\/0\\/" PIGEON_ID "\\/active\",\"id\":626}}]",
      1000);
  TEST_ASSERT_EQUAL_size_t(0, alerts_table_count());
  TEST_ASSERT_FALSE(alerts_hub_has_id(626));
}

// BEHAVIOR: ALERT-005
static void test_a_retyped_alert_record_is_skipped_without_losing_the_next_one(void) {
  announce_alert_topics();
  // The active topic arrives as a string (the hub retyped it): dropped, and the double after it decodes.
  const uint8_t frame[] = {
      0x94, 0xCD, 0x02, 0x72, 0x00, 0x04, 0xA3, 'a',  'b',  'c',  0x94, 0x2A,
      0x00, 0x01, 0xCB, 0x40, 0x1E, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  };
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  alerts_entry_t entry;
  TEST_ASSERT_TRUE(alerts_table_get_at(0, &entry));
  TEST_ASSERT_FALSE(entry.active);
  TEST_ASSERT_EQUAL_STRING("", entry.text);
  double cpu;
  TEST_ASSERT_TRUE(systemcore_diag_get_double(SYSDIAG_CPU, &cpu));
  TEST_ASSERT_EQUAL_DOUBLE(7.5, cpu);
}

// BEHAVIOR: ALERT-005
static void test_a_topic_that_is_neither_core_nor_an_alert_is_still_skipped_in_sync(void) {
  announce_alert_topics();
  // [900, 0, string, "xyz"] is nobody's: skipped; the alert's int after it still lands.
  const uint8_t frame[] = {
      0x94, 0xCD, 0x03, 0x84, 0x00, 0x04, 0xA3, 'x',  'y',
      'z',  0x94, 0xCD, 0x02, 0x72, 0x00, 0x02, 0x05,  // active = 5
  };
  systemcore_diag_protocol_ingest_binary_frame(frame, sizeof(frame));
  TEST_ASSERT_EQUAL_size_t(1, alerts_table_active_count());
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_announce_then_double_value_round_trips);
  RUN_TEST(test_unannounced_id_is_ignored);
  RUN_TEST(test_int_value);
  RUN_TEST(test_bool_value);
  RUN_TEST(test_has_user_code_value);
  RUN_TEST(test_string_value);
  RUN_TEST(test_raw_value);
  RUN_TEST(test_canbusutil_double_array_value);
  RUN_TEST(test_announce_scanner_ignores_non_announce_methods);
  RUN_TEST(test_announce_scanner_handles_multiple_objects_batched);
  RUN_TEST(test_can_status_healthy_zero_and_canfd_utilization);
  RUN_TEST(test_can_status_fault_and_missing_values_remain_distinct);
  RUN_TEST(test_can_status_sums_components_and_requires_complete_pair);
  RUN_TEST(test_can_status_classic_bus_uses_first_component_only);
  RUN_TEST(test_can_status_rounds_utilization_to_hundredths);
  RUN_TEST(test_can_status_unknown_fd_flag_does_not_blank_later_buses);
  RUN_TEST(test_canbusinfo_fd_flags_decode_from_wire);
  RUN_TEST(test_can_health_ok_and_fault);
  RUN_TEST(test_faults_none);
  RUN_TEST(test_faults_lists_active_ones);
  RUN_TEST(test_subsystem_ok_reads_each_flag);
  RUN_TEST(test_subsystem_ok_i2c_covers_display_and_imu);
  RUN_TEST(test_subsystem_ok_rejects_short_or_bad_input);
  RUN_TEST(test_io_channels_decode_val_and_rate_from_the_raw_struct);
  RUN_TEST(test_io_channel_state_is_active_on_a_value_or_a_rate);
  RUN_TEST(test_format_bytes);
  RUN_TEST(test_compat_reports_missing_topic);
  RUN_TEST(test_compat_reports_retyped_topic_and_no_value);
  RUN_TEST(test_compat_ok_when_everything_matches);
  RUN_TEST(test_osver_validated_list);
  RUN_TEST(test_every_on_demand_topic_has_a_group_a_unique_name_and_a_type);
  RUN_TEST(test_on_demand_scalars_decode);
  RUN_TEST(test_a_retyped_on_demand_topic_is_dropped_not_misread);
  RUN_TEST(test_a_retyped_on_demand_record_does_not_desync_the_next_one);
  RUN_TEST(test_imu_data_decodes_attitude_and_motion);
  RUN_TEST(test_a_short_imu_value_is_ignored);
  RUN_TEST(test_network_interface_keeps_totals_and_rates);
  RUN_TEST(test_a_too_short_network_array_is_ignored);
  RUN_TEST(test_can_frame_rates_decode);
  RUN_TEST(test_robot_strings_and_the_console_line_decode);
  RUN_TEST(test_console_proto_decodes_the_captured_message);
  RUN_TEST(test_console_proto_reads_the_flag_and_a_zigzag_code);
  RUN_TEST(test_console_proto_rejects_a_truncated_message);
  RUN_TEST(test_console_info_arrives_over_the_wire);
  RUN_TEST(test_motor_controller_bank_values_use_the_plain_getters);
  RUN_TEST(test_invalidating_a_group_forgets_its_values_and_only_its_values);
  RUN_TEST(test_the_brownout_flag_is_read_from_the_faults_struct);
  RUN_TEST(test_phonehome_parses_eth0_and_wlan0);
  RUN_TEST(test_phonehome_missing_interface_fails);
  RUN_TEST(test_phonehome_does_not_match_substring_of_another_name);
  RUN_TEST(test_canivore_update_pair_gives_frame_rate_and_utilization_estimate);
  RUN_TEST(test_canivore_idle_update_reads_zero_not_unknown);
  RUN_TEST(test_canivore_error_or_drop_counters_rising_bumps_the_sequence);
  RUN_TEST(test_canivore_counters_wrapping_at_32_bits_still_give_deltas);
  RUN_TEST(test_canivore_pick_matches_an_interface_name_else_the_lowest_one_heard);
  RUN_TEST(test_canivore_iface_name_parsing);
  RUN_TEST(test_letting_the_canivore_group_go_forgets_it);
  RUN_TEST(test_alert_topics_announced_by_the_hub_fill_the_alerts_table);
  RUN_TEST(test_the_longest_alert_topic_name_is_announced_whole);
  RUN_TEST(test_an_unannounce_removes_the_alert);
  RUN_TEST(test_a_retyped_alert_record_is_skipped_without_losing_the_next_one);
  RUN_TEST(test_a_topic_that_is_neither_core_nor_an_alert_is_still_skipped_in_sync);
  return UNITY_END();
}
