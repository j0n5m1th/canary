#include <string.h>

#include "unity.h"

#include "hwmon_parse.h"

void setUp(void) {}
void tearDown(void) {}

// The body of a real /api/usb response from a Systemcore (limelightosr-2027.0.0-alpha14): a camera on port 3 of the
// four-port hub, the RT subsystem on the other root port.
static const char kUsbResponse[] =
    "{\"devices\":[{\"bus\":\"001\",\"description\":\"Linux Foundation 2.0 root "
    "hub\",\"device\":\"001\"}],"
    "\"hubs_raw\":\"\",\"tree\":\"/:  Bus 001.Port 001: Dev 001, Class=root_hub, "
    "Driver=xhci-hcd/2p, 480M\\n"
    "    |__ Port 001: Dev 003, If 0, Class=Communications, Driver=cdc_acm, 12M\\n"
    "    |__ Port 001: Dev 003, If 2, Class=Vendor Specific Class, Driver=usbfs, 12M\\n"
    "/:  Bus 002.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/1p, 5000M\\n"
    "/:  Bus 003.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/2p, 480M\\n"
    "    |__ Port 001: Dev 002, If 0, Class=Hub, Driver=hub/4p, 480M\\n"
    "        |__ Port 003: Dev 003, If 0, Class=Video, Driver=uvcvideo, 480M\\n"
    "        |__ Port 003: Dev 003, If 1, Class=Video, Driver=uvcvideo, 480M\\n"
    "/:  Bus 004.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/1p, 5000M\\n\"}";

static void feed_in_pieces_usb(hwmon_usb_scan_t *scan, const char *text, size_t piece) {
  const size_t len = strlen(text);
  for (size_t i = 0; i < len; i += piece) {
    const size_t n = len - i < piece ? len - i : piece;
    hwmon_usb_scan_feed(scan, text + i, n);
  }
}

static void test_usb_finds_the_hub_ports_and_the_occupied_one(void) {
  hwmon_usb_scan_t scan;
  hwmon_usb_scan_init(&scan);
  hwmon_usb_scan_feed(&scan, kUsbResponse, strlen(kUsbResponse));
  uint8_t ports = 0, mask = 0;
  TEST_ASSERT_TRUE(hwmon_usb_scan_result(&scan, &ports, &mask));
  TEST_ASSERT_EQUAL_UINT8(4, ports);
  TEST_ASSERT_EQUAL_HEX8(0x04, mask);  // port 3 only: two interfaces of one device count once
}

static void test_usb_result_does_not_depend_on_how_tcp_splits_the_response(void) {
  const size_t pieces[] = {1, 2, 3, 7, 50, 1000};
  for (size_t k = 0; k < sizeof(pieces) / sizeof(pieces[0]); ++k) {
    hwmon_usb_scan_t scan;
    hwmon_usb_scan_init(&scan);
    feed_in_pieces_usb(&scan, kUsbResponse, pieces[k]);
    uint8_t ports = 0, mask = 0;
    TEST_ASSERT_TRUE(hwmon_usb_scan_result(&scan, &ports, &mask));
    TEST_ASSERT_EQUAL_UINT8(4, ports);
    TEST_ASSERT_EQUAL_HEX8(0x04, mask);
  }
}

static void test_usb_a_hub_with_no_devices_has_all_ports_empty(void) {
  const char text[] =
      "{\"tree\":\"/:  Bus 003.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/2p, 480M\\n"
      "    |__ Port 001: Dev 002, If 0, Class=Hub, Driver=hub/4p, 480M\\n"
      "/:  Bus 004.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/1p, 5000M\\n\"}";
  hwmon_usb_scan_t scan;
  hwmon_usb_scan_init(&scan);
  hwmon_usb_scan_feed(&scan, text, strlen(text));
  uint8_t ports = 0, mask = 0xFF;
  TEST_ASSERT_TRUE(hwmon_usb_scan_result(&scan, &ports, &mask));
  TEST_ASSERT_EQUAL_UINT8(4, ports);
  TEST_ASSERT_EQUAL_HEX8(0x00, mask);
}

static void test_usb_several_ports_and_a_device_behind_the_hub_only_counts_its_own_level(void) {
  const char text[] =
      "{\"tree\":\"/:  Bus 003.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/2p, 480M\\n"
      "    |__ Port 001: Dev 002, If 0, Class=Hub, Driver=hub/4p, 480M\\n"
      "        |__ Port 001: Dev 004, If 0, Class=Human Interface Device, Driver=usbhid, 12M\\n"
      "        |__ Port 004: Dev 005, If 0, Class=Hub, Driver=hub/2p, 480M\\n"
      "            |__ Port 002: Dev 006, If 0, Class=Video, Driver=uvcvideo, 480M\\n\"}";
  hwmon_usb_scan_t scan;
  hwmon_usb_scan_init(&scan);
  hwmon_usb_scan_feed(&scan, text, strlen(text));
  uint8_t ports = 0, mask = 0;
  TEST_ASSERT_TRUE(hwmon_usb_scan_result(&scan, &ports, &mask));
  TEST_ASSERT_EQUAL_UINT8(4, ports);
  TEST_ASSERT_EQUAL_HEX8(
      0x09, mask);  // ports 1 and 4; the nested hub's own port 2 is not the first hub's
}

static void test_usb_no_hub_is_no_result(void) {
  const char text[] =
      "{\"tree\":\"/:  Bus 001.Port 001: Dev 001, Class=root_hub, Driver=xhci-hcd/2p, 480M\\n\"}";
  hwmon_usb_scan_t scan;
  hwmon_usb_scan_init(&scan);
  hwmon_usb_scan_feed(&scan, text, strlen(text));
  uint8_t ports, mask;
  TEST_ASSERT_FALSE(hwmon_usb_scan_result(&scan, &ports, &mask));
  hwmon_usb_scan_init(&scan);
  hwmon_usb_scan_feed(&scan, "", 0);
  TEST_ASSERT_FALSE(hwmon_usb_scan_result(&scan, &ports, &mask));
}

static void test_usb_a_very_long_line_is_truncated_not_overrun(void) {
  hwmon_usb_scan_t scan;
  hwmon_usb_scan_init(&scan);
  char junk[600];
  memset(junk, 'x', sizeof(junk));
  hwmon_usb_scan_feed(&scan, junk, sizeof(junk));
  hwmon_usb_scan_feed(&scan, "\\n", 2);
  uint8_t ports, mask;
  TEST_ASSERT_FALSE(hwmon_usb_scan_result(&scan, &ports, &mask));
}

// The body of a real /api/i2c response.
static const char kI2cResponse[] =
    "{\"buses\":[{\"bus_number\":1,\"device_count\":0,\"devices\":[]},{\"bus_number\":10,\"device_"
    "count\":0,"
    "\"devices\":[]}],\"detection_method\":\"write_zero_bytes\"}";

static void test_i2c_reads_each_bus_and_its_device_count(void) {
  hwmon_i2c_scan_t scan;
  hwmon_i2c_scan_init(&scan);
  hwmon_i2c_scan_feed(&scan, kI2cResponse, strlen(kI2cResponse));
  uint8_t count = 0, devices[HWMON_I2C_MAX_BUSES] = {9, 9, 9, 9};
  TEST_ASSERT_TRUE(hwmon_i2c_scan_result(&scan, &count, devices, HWMON_I2C_MAX_BUSES));
  TEST_ASSERT_EQUAL_UINT8(2, count);
  TEST_ASSERT_EQUAL_UINT8(0, devices[0]);
  TEST_ASSERT_EQUAL_UINT8(0, devices[1]);
}

static void test_i2c_counts_devices_found_and_survives_any_split(void) {
  const char text[] =
      "{\"buses\":[{\"bus_number\":1,\"device_count\":2,\"devices\":[\"0x68\",\"0x3c\"]},"
      "{\"bus_number\":10,\"device_count\":0,\"devices\":[]}]}";
  const size_t pieces[] = {1, 2, 5, 11, 1000};
  for (size_t k = 0; k < sizeof(pieces) / sizeof(pieces[0]); ++k) {
    hwmon_i2c_scan_t scan;
    hwmon_i2c_scan_init(&scan);
    const size_t len = strlen(text);
    for (size_t i = 0; i < len; i += pieces[k]) {
      const size_t n = len - i < pieces[k] ? len - i : pieces[k];
      hwmon_i2c_scan_feed(&scan, text + i, n);
    }
    uint8_t count = 0, devices[HWMON_I2C_MAX_BUSES] = {0};
    TEST_ASSERT_TRUE(hwmon_i2c_scan_result(&scan, &count, devices, HWMON_I2C_MAX_BUSES));
    TEST_ASSERT_EQUAL_UINT8(2, count);
    TEST_ASSERT_EQUAL_UINT8(2, devices[0]);
    TEST_ASSERT_EQUAL_UINT8(0, devices[1]);
  }
}

static void test_i2c_garbage_is_no_result(void) {
  hwmon_i2c_scan_t scan;
  hwmon_i2c_scan_init(&scan);
  hwmon_i2c_scan_feed(&scan, "<html>404</html>", 16);
  uint8_t count, devices[HWMON_I2C_MAX_BUSES];
  TEST_ASSERT_FALSE(hwmon_i2c_scan_result(&scan, &count, devices, HWMON_I2C_MAX_BUSES));
  // A bus number with no count after it is not a reading.
  hwmon_i2c_scan_init(&scan);
  hwmon_i2c_scan_feed(&scan, "{\"buses\":[{\"bus_number\":1,", 25);
  TEST_ASSERT_FALSE(hwmon_i2c_scan_result(&scan, &count, devices, HWMON_I2C_MAX_BUSES));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_usb_finds_the_hub_ports_and_the_occupied_one);
  RUN_TEST(test_usb_result_does_not_depend_on_how_tcp_splits_the_response);
  RUN_TEST(test_usb_a_hub_with_no_devices_has_all_ports_empty);
  RUN_TEST(test_usb_several_ports_and_a_device_behind_the_hub_only_counts_its_own_level);
  RUN_TEST(test_usb_no_hub_is_no_result);
  RUN_TEST(test_usb_a_very_long_line_is_truncated_not_overrun);
  RUN_TEST(test_i2c_reads_each_bus_and_its_device_count);
  RUN_TEST(test_i2c_counts_devices_found_and_survives_any_split);
  RUN_TEST(test_i2c_garbage_is_no_result);
  return UNITY_END();
}
