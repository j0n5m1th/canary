#include "hwmon_parse.h"

#include <stdlib.h>
#include <string.h>

// --- USB -------------------------------------------------------------------------------------------

void hwmon_usb_scan_init(hwmon_usb_scan_t *scan) {
  memset(scan, 0, sizeof(*scan));
}

static int number_after(const char *text, const char *key) {
  const char *at = strstr(text, key);
  if (at == NULL) {
    return -1;
  }
  at += strlen(key);
  if (*at < '0' || *at > '9') {
    return -1;
  }
  return atoi(at);
}

// One line of `lsusb -t`. A device line is "<indent>|__ Port NNN: Dev ..., Class=..., Driver=..., speed":
// the column of "|__" says how deep it is, so a hub's own ports are the lines four columns further in.
static void process_line(hwmon_usb_scan_t *scan) {
  scan->line[scan->line_len] = '\0';
  const char *branch = strstr(scan->line, "|__");
  if (branch == NULL) {
    // A bus header ("/:  Bus ...") closes any hub block still open.
    if (scan->in_hub) {
      scan->in_hub = false;
      scan->hub_done = true;
    }
    return;
  }
  const uint8_t indent = (uint8_t)(branch - scan->line);
  if (scan->in_hub) {
    if (indent <= scan->hub_indent) {
      scan->in_hub = false;
      scan->hub_done = true;
      return;
    }
    if (indent == scan->hub_indent + 4) {
      const int port = number_after(branch, "Port ");
      if (port >= 1 && port <= HWMON_USB_MAX_PORTS) {
        scan->occupied_mask = (uint8_t)(scan->occupied_mask | (1u << (port - 1)));
      }
    }
    return;
  }
  if (scan->hub_done || strstr(branch, "Class=Hub") == NULL) {
    return;
  }
  const int ports = number_after(branch, "Driver=hub/");
  if (ports >= 1 && ports <= HWMON_USB_MAX_PORTS) {
    scan->in_hub = true;
    scan->hub_indent = indent;
    scan->port_count = (uint8_t)ports;
  }
}

void hwmon_usb_scan_feed(hwmon_usb_scan_t *scan, const char *data, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    char c = data[i];
    if (scan->escape) {
      scan->escape = false;
      if (c == 'n') {
        process_line(scan);
        scan->line_len = 0;
        continue;
      }
      // Any other escape (\" \/ \\): the character itself.
    } else if (c == '\\') {
      scan->escape = true;
      continue;
    } else if (c == '\n') {
      process_line(scan);
      scan->line_len = 0;
      continue;
    } else if (c == '\r') {
      continue;
    }
    if (scan->line_len < HWMON_LINE_MAX - 1) {
      scan->line[scan->line_len++] = c;
    }
  }
}

bool hwmon_usb_scan_result(hwmon_usb_scan_t *scan, uint8_t *port_count, uint8_t *occupied_mask) {
  if (scan->line_len > 0) {
    process_line(scan);
    scan->line_len = 0;
  }
  if (scan->port_count == 0 || port_count == NULL || occupied_mask == NULL) {
    return false;
  }
  *port_count = scan->port_count;
  *occupied_mask = scan->occupied_mask;
  return true;
}

// --- I2C -------------------------------------------------------------------------------------------

static const char kBusKey[] = "\"bus_number\":";
static const char kCountKey[] = "\"device_count\":";

void hwmon_i2c_scan_init(hwmon_i2c_scan_t *scan) {
  memset(scan, 0, sizeof(*scan));
  scan->reading = -1;
}

static bool window_ends_with(const hwmon_i2c_scan_t *scan, const char *key, size_t key_len) {
  return scan->window_len >= key_len &&
         memcmp(scan->window + scan->window_len - key_len, key, key_len) == 0;
}

static void finish_number(hwmon_i2c_scan_t *scan) {
  if (scan->reading == 0) {
    if (scan->bus_count < HWMON_I2C_MAX_BUSES) {
      scan->bus_number[scan->bus_count] = scan->number;
      scan->bus_count++;
    }
  } else if (scan->reading == 1) {
    // The count belongs to the bus whose number was read last.
    if (scan->bus_count > 0 && scan->bus_count <= HWMON_I2C_MAX_BUSES) {
      scan->device_count[scan->bus_count - 1] = scan->number;
      scan->have_count[scan->bus_count - 1] = true;
    }
  }
  scan->reading = -1;
}

void hwmon_i2c_scan_feed(hwmon_i2c_scan_t *scan, const char *data, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    const char c = data[i];
    if (scan->reading >= 0) {
      if (c >= '0' && c <= '9') {
        if (scan->number < 100000) {
          scan->number = scan->number * 10 + (c - '0');
        }
        scan->have_digit = true;
      } else if (scan->have_digit) {
        finish_number(scan);
      } else {
        scan->reading = -1;
      }
    }
    if (scan->window_len == sizeof(scan->window)) {
      memmove(scan->window, scan->window + 1, sizeof(scan->window) - 1);
      scan->window_len--;
    }
    scan->window[scan->window_len++] = c;
    if (scan->reading < 0) {
      if (window_ends_with(scan, kBusKey, sizeof(kBusKey) - 1)) {
        scan->reading = 0;
      } else if (window_ends_with(scan, kCountKey, sizeof(kCountKey) - 1)) {
        scan->reading = 1;
      }
      if (scan->reading >= 0) {
        scan->number = 0;
        scan->have_digit = false;
        scan->window_len = 0;  // a key never overlaps the next one
      }
    }
  }
}

bool hwmon_i2c_scan_result(const hwmon_i2c_scan_t *scan, uint8_t *count, uint8_t *device_counts,
                           size_t max_buses) {
  uint8_t n = 0;
  for (uint8_t i = 0; i < scan->bus_count && i < HWMON_I2C_MAX_BUSES; ++i) {
    if (!scan->have_count[i]) {
      continue;
    }
    if (device_counts != NULL && n < max_buses) {
      const int32_t v = scan->device_count[i];
      device_counts[n] = (uint8_t)(v > 255 ? 255 : (v < 0 ? 0 : v));
    }
    ++n;
  }
  if (n == 0 || count == NULL) {
    return false;
  }
  *count = n < max_buses ? n : (uint8_t)max_buses;
  return true;
}
