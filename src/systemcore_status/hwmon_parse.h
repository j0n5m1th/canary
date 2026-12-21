#pragma once

// Pure, host-tested scanners for two responses of the Systemcore's undocumented "hwmon" HTTP service
// (port 4802): GET /api/usb and GET /api/i2c. They are read because the NT4 hub has no per-port USB or per-bus I2C
// data. Both are fed the HTTP response body in whatever pieces TCP delivers it, so no
// body buffer is needed.
//
//   /api/usb  {"devices":[...],"tree":"/:  Bus 003.Port 001: Dev 001, Class=root_hub, ...\n
//                                         |__ Port 001: Dev 002, If 0, Class=Hub, Driver=hub/4p, 480M\n
//                                             |__ Port 003: Dev 003, If 0, Class=Video, ...\n ..."}
//   /api/i2c  {"buses":[{"bus_number":1,"device_count":0,"devices":[]},{"bus_number":10,...}],...}

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HWMON_USB_MAX_PORTS 8
#define HWMON_I2C_MAX_BUSES 4

// --- USB: the first downstream hub's ports and which of them have a device -----------------------------

#define HWMON_LINE_MAX 112  // longer lines are truncated; the fields read are all near the front

typedef struct {
  char line[HWMON_LINE_MAX];
  uint8_t line_len;
  bool escape;            // the previous character was a backslash (a JSON "\\n" is one line break)
  bool in_hub;            // inside the first hub's block of the tree
  bool hub_done;          // that block has ended: later hubs are ignored
  uint8_t hub_indent;     // the hub's own "|__" column
  uint8_t port_count;     // its downstream ports (from "Driver=hub/Np"), 0 until a hub is seen
  uint8_t occupied_mask;  // bit (port - 1): a device is attached to that port
} hwmon_usb_scan_t;

void hwmon_usb_scan_init(hwmon_usb_scan_t *scan);
void hwmon_usb_scan_feed(hwmon_usb_scan_t *scan, const char *data, size_t len);
// True once a hub has been seen; *port_count is its port count (1..HWMON_USB_MAX_PORTS) and bit i of
// *occupied_mask says port i + 1 has a device. Call after the whole response was fed.
bool hwmon_usb_scan_result(hwmon_usb_scan_t *scan, uint8_t *port_count, uint8_t *occupied_mask);

// --- I2C: each bus and how many devices answered on it ---------------------------------------------------

typedef struct {
  char window[16];  // the most recent characters, to match a key split across two pieces
  uint8_t window_len;
  int8_t reading;  // -1: not reading a number; 0: a bus_number; 1: a device_count
  int32_t number;
  bool have_digit;
  uint8_t bus_count;
  int32_t bus_number[HWMON_I2C_MAX_BUSES];
  int32_t device_count[HWMON_I2C_MAX_BUSES];
  bool have_count[HWMON_I2C_MAX_BUSES];
} hwmon_i2c_scan_t;

void hwmon_i2c_scan_init(hwmon_i2c_scan_t *scan);
void hwmon_i2c_scan_feed(hwmon_i2c_scan_t *scan, const char *data, size_t len);
// True once at least one bus with a device count was seen. *count is the number of buses (up to
// HWMON_I2C_MAX_BUSES); device_count[i] is bus i's devices (0 = the bus answers nothing).
bool hwmon_i2c_scan_result(const hwmon_i2c_scan_t *scan, uint8_t *count, uint8_t *device_counts,
                           size_t max_buses);

#ifdef __cplusplus
}
#endif
