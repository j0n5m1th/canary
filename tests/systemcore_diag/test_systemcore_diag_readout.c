#include <string.h>

#include "unity.h"

#include "systemcore_diag_readout.h"

void setUp(void) {}
void tearDown(void) {}

// --- the IO link ------------------------------------------------------------------------------------------

static void test_a_live_io_link_is_ok_at_the_measured_rates(void) {
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_OK, systemcore_diag_io_link_state(998, 497));  // measured
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_OK, systemcore_diag_io_link_state(1000, 500));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_OK, systemcore_diag_io_link_state(1003, 501));
}

static void test_a_slowing_io_link_is_degraded_and_a_dropped_one_is_dead(void) {
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEGRADED, systemcore_diag_io_link_state(850, 497));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEGRADED, systemcore_diag_io_link_state(998, 300));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEAD, systemcore_diag_io_link_state(998, 0));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEAD, systemcore_diag_io_link_state(0, 497));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEAD, systemcore_diag_io_link_state(0, 0));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEAD, systemcore_diag_io_link_state(-5, 497));
}

static void test_the_io_link_thresholds_are_exact(void) {
  // 90% of nominal is still ok, one under it is degraded; 10% is degraded, one under it is dead.
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_OK, systemcore_diag_io_link_state(900, 450));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEGRADED, systemcore_diag_io_link_state(899, 450));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEGRADED, systemcore_diag_io_link_state(900, 449));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEGRADED, systemcore_diag_io_link_state(100, 50));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEAD, systemcore_diag_io_link_state(99, 50));
  TEST_ASSERT_EQUAL_INT(SYSDIAG_IO_LINK_DEAD, systemcore_diag_io_link_state(100, 49));
}

static void test_io_rate_and_rail_text(void) {
  char out[32];
  systemcore_diag_format_io_rate(998, 497, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("998 / 497 Hz", out);
  systemcore_diag_format_rail_3v3(0.0, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("0.00 A", out);
  systemcore_diag_format_rail_3v3(0.456, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("0.46 A", out);
  char tiny[4];
  systemcore_diag_format_io_rate(998, 497, tiny, sizeof(tiny));  // truncates, never overruns
  TEST_ASSERT_TRUE(strlen(tiny) < sizeof(tiny));
}

// --- fault counters ---------------------------------------------------------------------------------------

// A struct:IOFaults: the six flags, then six little-endian int32 counts.
static void faults(uint8_t *data, const uint8_t flags[6], const int32_t counts[6]) {
  memset(data, 0, 30);
  memcpy(data, flags, 6);
  for (int i = 0; i < 6; ++i) {
    const uint32_t c = (uint32_t)counts[i];
    data[6 + 4 * i + 0] = (uint8_t)c;
    data[6 + 4 * i + 1] = (uint8_t)(c >> 8);
    data[6 + 4 * i + 2] = (uint8_t)(c >> 16);
    data[6 + 4 * i + 3] = (uint8_t)(c >> 24);
  }
}

static void test_fault_counts_list_each_counter_with_its_level(void) {
  uint8_t data[30];
  const uint8_t flags[6] = {0, 0, 0, 0, 1, 0};        // the display fault is active now
  const int32_t counts[6] = {0, 2, 0, 0, 123456, 0};  // the IO fault happened earlier
  faults(data, flags, counts);
  const int64_t down = 0, unavail = 3;
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_fault_counts(data, sizeof(data), &down, &unavail, &out));
  TEST_ASSERT_EQUAL_UINT8(8, out.count);
  TEST_ASSERT_EQUAL_STRING("Brownout", out.row[0].label);
  TEST_ASSERT_EQUAL_STRING("0", out.row[0].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_NORMAL, out.row[0].level);
  TEST_ASSERT_EQUAL_STRING("IO", out.row[1].label);
  TEST_ASSERT_EQUAL_STRING("2", out.row[1].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_WARN, out.row[1].level);  // a count, no fault now
  TEST_ASSERT_EQUAL_STRING("Display", out.row[4].label);
  TEST_ASSERT_EQUAL_STRING("123456", out.row[4].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_FAULT, out.row[4].level);  // active now: red
  TEST_ASSERT_EQUAL_STRING("CAN down", out.row[6].label);
  TEST_ASSERT_EQUAL_UINT8(READOUT_NORMAL, out.row[6].level);
  TEST_ASSERT_EQUAL_STRING("CAN n/a", out.row[7].label);
  TEST_ASSERT_EQUAL_STRING("3", out.row[7].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_WARN, out.row[7].level);
}

static void test_fault_counts_without_the_can_counters_list_only_the_six(void) {
  uint8_t data[30];
  const uint8_t flags[6] = {0};
  const int32_t counts[6] = {0};
  faults(data, flags, counts);
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_fault_counts(data, sizeof(data), NULL, NULL, &out));
  TEST_ASSERT_EQUAL_UINT8(6, out.count);
  const int64_t unavail = 1;
  TEST_ASSERT_TRUE(systemcore_diag_readout_fault_counts(data, sizeof(data), NULL, &unavail, &out));
  TEST_ASSERT_EQUAL_UINT8(7, out.count);
  TEST_ASSERT_EQUAL_STRING("CAN n/a", out.row[6].label);
}

static void test_fault_counts_handle_a_negative_count_and_reject_a_short_struct(void) {
  uint8_t data[30];
  const uint8_t flags[6] = {0};
  const int32_t counts[6] = {-1, 0, 0, 0, 0, 0};
  faults(data, flags, counts);
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_fault_counts(data, sizeof(data), NULL, NULL, &out));
  TEST_ASSERT_EQUAL_STRING("-1", out.row[0].value);
  TEST_ASSERT_FALSE(systemcore_diag_readout_fault_counts(data, 29, NULL, NULL, &out));
  TEST_ASSERT_EQUAL_UINT8(0, out.count);
  TEST_ASSERT_FALSE(systemcore_diag_readout_fault_counts(NULL, 30, NULL, NULL, &out));
  TEST_ASSERT_FALSE(systemcore_diag_readout_fault_counts(data, sizeof(data), NULL, NULL, NULL));
}

// --- IMU --------------------------------------------------------------------------------------------------

static void test_imu_attitude_and_motion_rows(void) {
  systemcore_diag_imu_t imu = {
      {0.007f, -0.015f, 0.997f}, {-0.14f, 0.14f, 0.14f}, -0.675f, 0.549f, -1.105f};
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_imu_attitude(&imu, &out));
  TEST_ASSERT_EQUAL_UINT8(3, out.count);
  TEST_ASSERT_EQUAL_STRING("Pitch", out.row[0].label);
  TEST_ASSERT_EQUAL_STRING("-0.7 deg", out.row[0].value);
  TEST_ASSERT_EQUAL_STRING("0.5 deg", out.row[1].value);
  TEST_ASSERT_EQUAL_STRING("-1.1 deg", out.row[2].value);

  TEST_ASSERT_TRUE(systemcore_diag_readout_imu_motion(&imu, &out));
  TEST_ASSERT_EQUAL_UINT8(6, out.count);
  TEST_ASSERT_EQUAL_STRING("Accel X", out.row[0].label);
  TEST_ASSERT_EQUAL_STRING("0.01 g", out.row[0].value);
  TEST_ASSERT_EQUAL_STRING("1.00 g", out.row[2].value);
  TEST_ASSERT_EQUAL_STRING("Gyro X", out.row[3].label);
  TEST_ASSERT_EQUAL_STRING("-0.1 dps", out.row[3].value);
  TEST_ASSERT_FALSE(systemcore_diag_readout_imu_attitude(NULL, &out));
}

static void test_imu_values_fit_their_row_at_the_extremes(void) {
  systemcore_diag_imu_t imu = {
      {-16.0f, 16.0f, -16.0f}, {-2000.0f, 2000.0f, -2000.0f}, -179.99f, 179.99f, -359.99f};
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_imu_attitude(&imu, &out));
  TEST_ASSERT_EQUAL_STRING("-360.0 deg", out.row[2].value);  // still the whole text
  TEST_ASSERT_TRUE(systemcore_diag_readout_imu_motion(&imu, &out));
  TEST_ASSERT_EQUAL_STRING("-2000.0 dps", out.row[3].value);
  for (int i = 0; i < out.count; ++i) {
    TEST_ASSERT_TRUE(strlen(out.row[i].value) < READOUT_VALUE_MAX - 1);
  }
}

// --- network ----------------------------------------------------------------------------------------------

static void test_network_rates_switch_to_megabits_and_totals_use_byte_units(void) {
  systemcore_diag_net_t net = {3142622.0, 592318.0, 77.5f, 14.0f};
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_net(&net, &out));
  TEST_ASSERT_EQUAL_UINT8(4, out.count);
  TEST_ASSERT_EQUAL_STRING("RX", out.row[0].label);
  TEST_ASSERT_EQUAL_STRING("78 kbps", out.row[0].value);
  TEST_ASSERT_EQUAL_STRING("14 kbps", out.row[1].value);
  TEST_ASSERT_EQUAL_STRING("RX tot", out.row[2].label);
  TEST_ASSERT_EQUAL_STRING("3 MB", out.row[2].value);
  TEST_ASSERT_EQUAL_STRING("592318 B", out.row[3].value);  // the byte formatter has no KB step
  net.rx_kbps = 1271.0f;
  net.rx_bytes = 5149790208.0;
  TEST_ASSERT_TRUE(systemcore_diag_readout_net(&net, &out));
  TEST_ASSERT_EQUAL_STRING("1.27 Mbps", out.row[0].value);
  TEST_ASSERT_EQUAL_STRING("4.8 GB", out.row[2].value);
  TEST_ASSERT_FALSE(systemcore_diag_readout_net(NULL, &out));
}

// --- CAN frame rate ---------------------------------------------------------------------------------------

static void test_can_frame_rates_are_one_row_per_bus_and_idle_buses_are_gray(void) {
  const float fps[5] = {0.0f, 0.0f, 356.87f, 0.0f, 0.4f};
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_can_fps(fps, 5, &out));
  TEST_ASSERT_EQUAL_UINT8(5, out.count);
  TEST_ASSERT_EQUAL_STRING("S2", out.row[2].label);
  TEST_ASSERT_EQUAL_STRING("357 fps", out.row[2].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_GOOD, out.row[2].level);
  TEST_ASSERT_EQUAL_UINT8(READOUT_PENDING, out.row[0].level);
  TEST_ASSERT_EQUAL_UINT8(READOUT_PENDING,
                          out.row[4].level);  // a fraction of a frame a second is idle
  TEST_ASSERT_FALSE(systemcore_diag_readout_can_fps(fps, 0, &out));
  TEST_ASSERT_FALSE(systemcore_diag_readout_can_fps(NULL, 5, &out));
}

// --- robot state ------------------------------------------------------------------------------------------

static void test_robot_info_reports_code_state_and_what_it_is_written_in(void) {
  systemcore_diag_robot_info_t info = {
      true, true, true, true, true, false, "Java", "TimedRobot", "2027.0.0-alpha-7"};
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_robot_info(&info, &out));
  TEST_ASSERT_EQUAL_UINT8(5, out.count);
  TEST_ASSERT_EQUAL_STRING("Running", out.row[0].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_GOOD, out.row[0].level);
  TEST_ASSERT_EQUAL_STRING("Inactive", out.row[1].value);
  TEST_ASSERT_EQUAL_STRING("Language", out.row[2].label);
  TEST_ASSERT_EQUAL_STRING("Java", out.row[2].value);
  TEST_ASSERT_EQUAL_STRING("2027.0.0-alpha-7",
                           out.row[4].value);  // 16 characters: the longest that fits

  info.watchdog = true;
  TEST_ASSERT_TRUE(systemcore_diag_readout_robot_info(&info, &out));
  TEST_ASSERT_EQUAL_STRING("Active", out.row[1].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_GOOD, out.row[1].level);
}

static void test_robot_info_distinguishes_no_code_starting_and_unknown(void) {
  systemcore_diag_robot_info_t info = {true, false, true, false, true, false, NULL, NULL, NULL};
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_robot_info(&info, &out));
  TEST_ASSERT_EQUAL_STRING("None", out.row[0].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_WARN, out.row[0].level);
  TEST_ASSERT_EQUAL_STRING("--", out.row[2].value);  // never published
  TEST_ASSERT_EQUAL_UINT8(READOUT_PENDING, out.row[2].level);

  info.code = true;  // code is present but not ready yet
  info.ready = false;
  TEST_ASSERT_TRUE(systemcore_diag_readout_robot_info(&info, &out));
  TEST_ASSERT_EQUAL_STRING("Starting", out.row[0].value);

  systemcore_diag_robot_info_t nothing = {false, false, false, false, false, false, "", NULL, NULL};
  TEST_ASSERT_FALSE(systemcore_diag_readout_robot_info(&nothing, &out));  // nothing heard yet
  TEST_ASSERT_EQUAL_STRING("--", out.row[0].value);
}

// --- motor-controller banks -------------------------------------------------------------------------------

static void test_banks_show_current_and_temperature_and_flag_an_overcurrent(void) {
  systemcore_diag_mc_bank_t banks[5];
  memset(banks, 0, sizeof(banks));
  banks[0].has_current = banks[0].has_temp = true;
  banks[0].current_ma = 1250;
  banks[0].temp_c = 41.4;
  banks[1].has_current = banks[1].has_temp = banks[1].has_fast = true;
  banks[1].current_ma = 9800;
  banks[1].temp_c = 63.0;
  banks[1].fast_fault = true;
  banks[2].has_temp = true;  // only a temperature has arrived
  banks[2].temp_c = 30.0;
  banks[3].has_slow = true;  // only a flag, clear
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_mc_banks(banks, 5, &out));
  TEST_ASSERT_EQUAL_UINT8(5, out.count);
  TEST_ASSERT_EQUAL_STRING("Bank 0", out.row[0].label);
  TEST_ASSERT_EQUAL_STRING("1.25 A 41 C", out.row[0].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_NORMAL, out.row[0].level);
  TEST_ASSERT_EQUAL_STRING("OVER 9.80 A", out.row[1].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_FAULT, out.row[1].level);
  TEST_ASSERT_EQUAL_STRING("30 C", out.row[2].value);
  TEST_ASSERT_EQUAL_STRING("", out.row[3].value);
  TEST_ASSERT_EQUAL_STRING("--", out.row[4].value);  // never heard from
  TEST_ASSERT_EQUAL_UINT8(READOUT_PENDING, out.row[4].level);
}

static void test_a_slow_overcurrent_flag_alone_is_a_fault(void) {
  systemcore_diag_mc_bank_t banks[1];
  memset(banks, 0, sizeof(banks));
  banks[0].has_slow = banks[0].has_current = true;
  banks[0].slow_fault = true;
  banks[0].current_ma = 40000;
  readout_t out;
  TEST_ASSERT_TRUE(systemcore_diag_readout_mc_banks(banks, 1, &out));
  TEST_ASSERT_EQUAL_STRING("OVER 40.00 A", out.row[0].value);
  TEST_ASSERT_EQUAL_UINT8(READOUT_FAULT, out.row[0].level);
}

static void test_banks_with_nothing_reported_are_not_a_reading(void) {
  systemcore_diag_mc_bank_t banks[5];
  memset(banks, 0, sizeof(banks));
  readout_t out;
  TEST_ASSERT_FALSE(
      systemcore_diag_readout_mc_banks(banks, 5, &out));  // the bench with no controllers
  TEST_ASSERT_FALSE(systemcore_diag_readout_mc_banks(NULL, 5, &out));
}

// --- robot console ----------------------------------------------------------------------------------------

static void test_console_error_and_crash_text(void) {
  systemcore_diag_console_info_t info;
  memset(&info, 0, sizeof(info));
  char out[96];
  systemcore_diag_format_error_text(&info, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("", out);  // nothing to say
  strcpy(info.text, "Loop overrun");
  systemcore_diag_format_error_text(&info, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("W: Loop overrun", out);
  info.is_error = true;
  systemcore_diag_format_error_text(&info, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("E: Loop overrun", out);
  systemcore_diag_format_crash_text(&info, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("CRASH: Loop overrun", out);
  char tiny[8];
  systemcore_diag_format_error_text(&info, tiny, sizeof(tiny));  // truncates, never overruns
  TEST_ASSERT_TRUE(strlen(tiny) < sizeof(tiny));
  systemcore_diag_format_crash_text(NULL, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("", out);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_a_live_io_link_is_ok_at_the_measured_rates);
  RUN_TEST(test_a_slowing_io_link_is_degraded_and_a_dropped_one_is_dead);
  RUN_TEST(test_the_io_link_thresholds_are_exact);
  RUN_TEST(test_io_rate_and_rail_text);
  RUN_TEST(test_fault_counts_list_each_counter_with_its_level);
  RUN_TEST(test_fault_counts_without_the_can_counters_list_only_the_six);
  RUN_TEST(test_fault_counts_handle_a_negative_count_and_reject_a_short_struct);
  RUN_TEST(test_imu_attitude_and_motion_rows);
  RUN_TEST(test_imu_values_fit_their_row_at_the_extremes);
  RUN_TEST(test_network_rates_switch_to_megabits_and_totals_use_byte_units);
  RUN_TEST(test_can_frame_rates_are_one_row_per_bus_and_idle_buses_are_gray);
  RUN_TEST(test_robot_info_reports_code_state_and_what_it_is_written_in);
  RUN_TEST(test_robot_info_distinguishes_no_code_starting_and_unknown);
  RUN_TEST(test_banks_show_current_and_temperature_and_flag_an_overcurrent);
  RUN_TEST(test_a_slow_overcurrent_flag_alone_is_a_fault);
  RUN_TEST(test_banks_with_nothing_reported_are_not_a_reading);
  RUN_TEST(test_console_error_and_crash_text);
  return UNITY_END();
}
